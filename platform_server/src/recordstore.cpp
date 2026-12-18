#include "platform/recordstore.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>

#include "platform/gateway.h"
#include "platform/session.h"

namespace platform {

namespace {
// 帧文件内布局：每帧 4 字节小端长度前缀 + 帧字节；顺序即回放顺序。
void appendU32LE(QByteArray& buf, quint32 v)
{
    buf.append(static_cast<char>(v & 0xFF));
    buf.append(static_cast<char>((v >> 8) & 0xFF));
    buf.append(static_cast<char>((v >> 16) & 0xFF));
    buf.append(static_cast<char>((v >> 24) & 0xFF));
}

quint32 readU32LE(const QByteArray& buf, int offset)
{
    return static_cast<quint32>(static_cast<quint8>(buf[offset]))
         | (static_cast<quint32>(static_cast<quint8>(buf[offset + 1])) << 8)
         | (static_cast<quint32>(static_cast<quint8>(buf[offset + 2])) << 16)
         | (static_cast<quint32>(static_cast<quint8>(buf[offset + 3])) << 24);
}
} // namespace

RecordStore::RecordStore(Gateway* gateway, QObject* parent)
    : QObject(parent), m_gateway(gateway) {}

bool RecordStore::init(const QString& dbPath, const QString& frameDir)
{
    close();

    m_connName = QStringLiteral("recordstore_%1").arg(reinterpret_cast<quintptr>(this));
    m_db = QSqlDatabase::addDatabase("QSQLITE", m_connName);
    m_db.setDatabaseName(dbPath);
    if (!m_db.open()) {
        qWarning("[RecordStore] 打开数据库失败: %s", qPrintable(m_db.lastError().text()));
        return false;
    }

    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS records ("
            "recordId INTEGER PRIMARY KEY, "
            "deviceId INTEGER, channel INTEGER, "
            "startTs INTEGER, endTs INTEGER, "
            "filePath TEXT, frameCount INTEGER)"))) {
        qWarning("[RecordStore] 建表失败: %s", qPrintable(q.lastError().text()));
        return false;
    }
    q.exec(QStringLiteral(
        "CREATE INDEX IF NOT EXISTS idx_records_dev_ch "
        "ON records(deviceId, channel, startTs, endTs)"));

    QDir().mkpath(frameDir);
    m_frameDir = frameDir;
    m_inited = true;
    return true;
}

bool RecordStore::saveSegment(const monitor::Record& record, const QVector<QByteArray>& frames)
{
    {
        QMutexLocker lock(&m_mutex);
        if (!m_inited) {
            return false;
        }

        const QString path = framePath(record);
        if (!writeFrames(path, frames)) {
            return false;
        }

        monitor::Record r = record;
        r.filePath = path.toStdString();
        r.frameCount = static_cast<std::uint32_t>(frames.size());
        if (!upsertIndex(r)) {
            return false;
        }
    }

    emit segmentSaved(record);
    return true;
}

QVector<monitor::Record> RecordStore::query(quint32 deviceId, quint8 channel,
                                             qint64 startTs, qint64 endTs) const
{
    QVector<monitor::Record> out;
    QMutexLocker lock(&m_mutex);
    if (!m_inited) {
        return out;
    }

    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "SELECT recordId, deviceId, channel, startTs, endTs, filePath, frameCount "
        "FROM records WHERE deviceId = ? AND channel = ?"));
    q.addBindValue(deviceId);
    q.addBindValue(channel);
    if (!q.exec()) {
        qWarning("[RecordStore] 检索失败: %s", qPrintable(q.lastError().text()));
        return out;
    }

    while (q.next()) {
        monitor::Record r;
        r.recordId   = q.value(0).toUInt();
        r.deviceId   = q.value(1).toUInt();
        r.channel    = static_cast<std::uint8_t>(q.value(2).toUInt());
        r.startTs    = static_cast<std::uint64_t>(q.value(3).toLongLong());
        r.endTs      = static_cast<std::uint64_t>(q.value(4).toLongLong());
        r.filePath   = q.value(5).toString().toStdString();
        r.frameCount = q.value(6).toUInt();

        // 时间段相交：[r.startTs, r.endTs] 与 [startTs, endTs] 重叠；边界 0 表示不限。
        const bool lowerOk = (startTs <= 0) || (static_cast<qint64>(r.endTs) >= startTs);
        const bool upperOk = (endTs <= 0) || (static_cast<qint64>(r.startTs) <= endTs);
        if (lowerOk && upperOk) {
            out.push_back(r);
        }
    }
    return out;
}

QVector<QByteArray> RecordStore::loadFrames(const monitor::Record& record) const
{
    QString path;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_inited) {
            return {};
        }
        path = QString::fromStdString(record.filePath);
    }
    return readFrames(path);
}

void RecordStore::close()
{
    QMutexLocker lock(&m_mutex);
    if (m_db.isOpen()) {
        m_db.close();
    }
    if (!m_connName.isEmpty()) {
        QSqlDatabase::removeDatabase(m_connName);
    }
    m_inited = false;
}

void RecordStore::onSegmentReported(Session* /*session*/, const monitor::Record& record)
{
    QMutexLocker lock(&m_mutex);
    if (!m_inited) {
        return;
    }
    upsertIndex(record);
}

void RecordStore::onPlaybackQueryReceived(Session* /*session*/, quint32 deviceId, quint8 channel,
                                           qint64 startTs, qint64 endTs, quint32 /*seq*/)
{
    // 本批仅触发内部检索；分段逐帧下发 PlaybackSegment(0x0111) 留回放联调批次。
    (void)query(deviceId, channel, startTs, endTs);
}

void RecordStore::onFrameReported(Session* /*session*/, quint32 /*deviceId*/, quint8 /*channel*/,
                                   qint64 /*ts*/, quint32 /*frameSeq*/, const QByteArray& /*jpeg*/)
{
    // 实时帧旁路累积落盘接缝，完整片段边界切分待 Reporter 联调批次。
}

QString RecordStore::framePath(const monitor::Record& record) const
{
    if (!record.filePath.empty()) {
        return QString::fromStdString(record.filePath);
    }
    return QDir(m_frameDir)
        .filePath(QStringLiteral("%1/%2/%3.dat")
                      .arg(record.deviceId)
                      .arg(record.channel)
                      .arg(record.recordId));
}

bool RecordStore::writeFrames(const QString& path, const QVector<QByteArray>& frames) const
{
    QFileInfo info(path);
    QDir().mkpath(info.absolutePath());

    QByteArray blob;
    for (const auto& f : frames) {
        appendU32LE(blob, static_cast<quint32>(f.size()));
        blob.append(f);
    }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qWarning("[RecordStore] 帧文件打开失败: %s", qPrintable(path));
        return false;
    }
    file.write(blob);
    file.close();
    return true;
}

QVector<QByteArray> RecordStore::readFrames(const QString& path) const
{
    QVector<QByteArray> out;
    if (path.isEmpty()) {
        return out;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return out; // 文件缺失 / 不可读：容错返回空，不抛异常
    }
    const QByteArray blob = file.readAll();
    file.close();

    int offset = 0;
    while (offset + 4 <= blob.size()) {
        const quint32 len = readU32LE(blob, offset);
        offset += 4;
        if (offset + static_cast<int>(len) > blob.size()) {
            return {}; // 长度前缀越界：文件损坏，返回空
        }
        out.push_back(blob.mid(offset, static_cast<int>(len)));
        offset += static_cast<int>(len);
    }
    return out;
}

bool RecordStore::upsertIndex(const monitor::Record& record)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO records "
        "(recordId, deviceId, channel, startTs, endTs, filePath, frameCount) "
        "VALUES (?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(record.recordId);
    q.addBindValue(record.deviceId);
    q.addBindValue(record.channel);
    q.addBindValue(static_cast<qint64>(record.startTs));
    q.addBindValue(static_cast<qint64>(record.endTs));
    q.addBindValue(QString::fromStdString(record.filePath));
    q.addBindValue(record.frameCount);
    if (!q.exec()) {
        qWarning("[RecordStore] 写入索引失败: %s", qPrintable(q.lastError().text()));
        return false;
    }
    return true;
}

} // namespace platform
