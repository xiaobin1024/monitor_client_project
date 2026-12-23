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
#include "monitor/PayloadCodec.h"

namespace platform {

namespace {

// 帧文件内布局：每帧 ts(8) + seq(4) + len(4) 小端长度前缀 + 帧字节；顺序即回放顺序。
void appendU32LE(QByteArray& buf, quint32 v)
{
    buf.append(static_cast<char>(v & 0xFF));
    buf.append(static_cast<char>((v >> 8) & 0xFF));
    buf.append(static_cast<char>((v >> 16) & 0xFF));
    buf.append(static_cast<char>((v >> 24) & 0xFF));
}

void appendU64LE(QByteArray& buf, quint64 v)
{
    for (int i = 0; i < 8; ++i) {
        buf.append(static_cast<char>((v >> (8 * i)) & 0xFF));
    }
}

quint32 readU32LE(const QByteArray& buf, int offset)
{
    return static_cast<quint32>(static_cast<quint8>(buf[offset]))
         | (static_cast<quint32>(static_cast<quint8>(buf[offset + 1])) << 8)
         | (static_cast<quint32>(static_cast<quint8>(buf[offset + 2])) << 16)
         | (static_cast<quint32>(static_cast<quint8>(buf[offset + 3])) << 24);
}

quint64 readU64LE(const QByteArray& buf, int offset)
{
    quint64 v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= static_cast<quint64>(static_cast<quint8>(buf[offset + i])) << (8 * i);
    }
    return v;
}

std::vector<std::uint8_t> toVector(const QByteArray& b)
{
    return std::vector<std::uint8_t>(reinterpret_cast<const std::uint8_t*>(b.constData()),
                                     reinterpret_cast<const std::uint8_t*>(b.constData() + b.size()));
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

        QVector<StoredFrame> stored;
        stored.reserve(frames.size());
        for (int i = 0; i < frames.size(); ++i) {
            stored.push_back(StoredFrame{0, static_cast<quint32>(i), frames[i]});
        }
        if (!writeSegmentLocked(record, stored)) {
            return false;
        }
    }

    emit segmentSaved(record);
    return true;
}

QVector<monitor::Record> RecordStore::query(quint32 deviceId, quint8 channel,
                                             qint64 startTs, qint64 endTs) const
{
    QMutexLocker lock(&m_mutex);
    return queryLocked(deviceId, channel, startTs, endTs);
}

QVector<monitor::Record> RecordStore::queryLocked(quint32 deviceId, quint8 channel,
                                                  qint64 startTs, qint64 endTs) const
{
    QVector<monitor::Record> out;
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
    QMutexLocker lock(&m_mutex);
    const auto stored = loadStoredLocked(record);
    QVector<QByteArray> out;
    out.reserve(stored.size());
    for (const auto& f : stored) {
        out.push_back(f.jpeg);
    }
    return out;
}

QVector<RecordStore::StoredFrame> RecordStore::loadStoredLocked(const monitor::Record& record) const
{
    if (!m_inited) {
        return {};
    }
    const QString path = QString::fromStdString(record.filePath);
    return readStoredFrames(path);
}

void RecordStore::close()
{
    QMutexLocker lock(&m_mutex);
    flushDeviceLocked(0);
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

void RecordStore::onPlaybackQueryReceived(Session* session, quint32 deviceId, quint8 channel,
                                          qint64 startTs, qint64 endTs, quint32 seq)
{
    QMutexLocker lock(&m_mutex);
    if (!m_inited) {
        return;
    }

    const auto records = queryLocked(deviceId, channel, startTs, endTs);
    if (records.isEmpty()) {
        deliverEmptySegment(session, deviceId, channel, startTs, endTs, seq);
        return;
    }

    for (const auto& rec : records) {
        deliverSegmentLocked(session, rec, rec.deviceId, rec.channel, seq);
    }
}

void RecordStore::onFrameReported(Session* /*session*/, quint32 deviceId, quint8 channel,
                                  qint64 ts, quint32 frameSeq, const QByteArray& jpeg)
{
    QMutexLocker lock(&m_mutex);
    if (!m_inited) {
        return;
    }

    const QPair<quint32, quint8> key(deviceId, channel);
    PendingBuffer& buf = m_pending[key];
    buf.deviceId = deviceId;
    buf.channel  = channel;

    // 时间窗：当前帧已超出旧缓冲时间窗，先把旧缓冲落段，当前帧另起新段（切分点只在两帧之间）。
    if (!buf.frames.isEmpty() && (ts - buf.frames.first().ts >= SEGMENT_WINDOW_MS)) {
        flushBufferLocked(buf);
    }

    PendingFrame f;
    f.ts = ts;
    f.frameSeq = frameSeq;
    f.jpeg = jpeg;
    buf.frames.push_back(f);
    buf.bytes += static_cast<quint64>(jpeg.size());

    // 容量兜底：追加后达帧数 / 字节上限即落段。
    const bool byCount = static_cast<quint32>(buf.frames.size()) >= SEGMENT_MAX_FRAMES;
    const bool byBytes = buf.bytes >= SEGMENT_MAX_BYTES;
    if (byCount || byBytes) {
        flushBufferLocked(buf);
        m_pending.remove(key);
    }
}

void RecordStore::onDeviceOffline(quint32 deviceId, quint8 /*reason*/)
{
    QMutexLocker lock(&m_mutex);
    if (!m_inited) {
        return;
    }
    flushDeviceLocked(deviceId);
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

bool RecordStore::writeStoredFrames(const QString& path, const QVector<StoredFrame>& frames) const
{
    QFileInfo info(path);
    QDir().mkpath(info.absolutePath());

    QByteArray blob;
    for (const auto& f : frames) {
        appendU64LE(blob, static_cast<quint64>(f.ts));
        appendU32LE(blob, f.seq);
        appendU32LE(blob, static_cast<quint32>(f.jpeg.size()));
        blob.append(f.jpeg);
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

QVector<RecordStore::StoredFrame> RecordStore::readStoredFrames(const QString& path) const
{
    QVector<StoredFrame> out;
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
    while (offset + 16 <= blob.size()) {
        const quint64 ts  = readU64LE(blob, offset); offset += 8;
        const quint32 seq = readU32LE(blob, offset); offset += 4;
        const quint32 len = readU32LE(blob, offset); offset += 4;
        if (offset + static_cast<int>(len) > blob.size()) {
            return {}; // 长度前缀越界：文件损坏，返回空
        }
        StoredFrame f;
        f.ts = static_cast<qint64>(ts);
        f.seq = seq;
        f.jpeg = blob.mid(offset, static_cast<int>(len));
        out.push_back(f);
        offset += static_cast<int>(len);
    }
    return out;
}

bool RecordStore::writeFrames(const QString& path, const QVector<QByteArray>& frames) const
{
    QVector<StoredFrame> stored;
    stored.reserve(frames.size());
    for (int i = 0; i < frames.size(); ++i) {
        stored.push_back(StoredFrame{0, static_cast<quint32>(i), frames[i]});
    }
    return writeStoredFrames(path, stored);
}

QVector<QByteArray> RecordStore::readFrames(const QString& path) const
{
    const auto stored = readStoredFrames(path);
    QVector<QByteArray> out;
    out.reserve(stored.size());
    for (const auto& f : stored) {
        out.push_back(f.jpeg);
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

bool RecordStore::writeSegmentLocked(const monitor::Record& record, const QVector<StoredFrame>& frames)
{
    const QString path = framePath(record);
    if (!writeStoredFrames(path, frames)) {
        return false;
    }

    monitor::Record r = record;
    r.filePath = path.toStdString();
    r.frameCount = static_cast<std::uint32_t>(frames.size());
    return upsertIndex(r);
}

quint32 RecordStore::nextRecordIdLocked()
{
    QSqlQuery q(m_db);
    q.exec(QStringLiteral("SELECT COALESCE(MAX(recordId), 0) FROM records"));
    quint32 maxId = 0;
    if (q.next()) {
        maxId = q.value(0).toUInt();
    }
    return maxId + 1;
}

void RecordStore::flushBufferLocked(PendingBuffer& buf)
{
    if (!m_inited || buf.frames.isEmpty()) {
        return;
    }

    monitor::Record rec;
    rec.recordId = nextRecordIdLocked();
    rec.deviceId = buf.deviceId;
    rec.channel  = buf.channel;
    rec.startTs  = static_cast<std::uint64_t>(buf.frames.first().ts);
    rec.endTs    = static_cast<std::uint64_t>(buf.frames.last().ts);

    QVector<StoredFrame> stored;
    stored.reserve(buf.frames.size());
    for (const auto& f : buf.frames) {
        stored.push_back(StoredFrame{f.ts, f.frameSeq, f.jpeg});
    }
    writeSegmentLocked(rec, stored);

    buf.frames.clear();
    buf.bytes = 0;
}

void RecordStore::flushDeviceLocked(quint32 deviceId)
{
    if (deviceId == 0) {
        for (auto it = m_pending.begin(); it != m_pending.end(); ++it) {
            flushBufferLocked(it.value());
        }
        m_pending.clear();
        return;
    }

    for (auto it = m_pending.begin(); it != m_pending.end(); ) {
        if (it.value().deviceId == deviceId) {
            flushBufferLocked(it.value());
            it = m_pending.erase(it);
        } else {
            ++it;
        }
    }
}

QVector<QVector<monitor::PlaybackSegmentFrame>> RecordStore::splitFragmentsLocked(
    const QVector<monitor::PlaybackSegmentFrame>& frames) const
{
    QVector<QVector<monitor::PlaybackSegmentFrame>> out;
    QVector<monitor::PlaybackSegmentFrame> current;
    quint64 currentBytes = 0;

    for (const auto& f : frames) {
        // 片内帧条目开销：ts8 + seq4 + len2 + jpeg。
        const quint64 frameBytes = 8 + 4 + 2 + f.jpeg.size();
        if (!current.isEmpty() && currentBytes + frameBytes > PLAYBACK_FRAGMENT_MAX_BYTES) {
            out.push_back(current);
            current.clear();
            currentBytes = 0;
        }
        current.push_back(f);
        currentBytes += frameBytes;
    }
    if (!current.isEmpty()) {
        out.push_back(current);
    }
    return out;
}

void RecordStore::deliverSegmentLocked(Session* session, const monitor::Record& record,
                                       quint32 deviceId, quint8 channel, quint32 seq)
{
    const auto stored = loadStoredLocked(record);

    QVector<monitor::PlaybackSegmentFrame> frames;
    frames.reserve(stored.size());
    for (const auto& f : stored) {
        monitor::PlaybackSegmentFrame pf;
        pf.ts = static_cast<std::uint64_t>(f.ts);
        pf.frameSeq = f.seq;
        pf.jpeg = toVector(f.jpeg);
        frames.push_back(pf);
    }

    const auto fragments = splitFragmentsLocked(frames);
    const auto fragmentCount = static_cast<std::uint16_t>(fragments.size());

    for (std::uint16_t i = 0; i < fragmentCount; ++i) {
        monitor::PlaybackSegmentPayload seg;
        seg.recordId = record.recordId;
        seg.deviceId = deviceId;
        seg.channel  = channel;
        seg.startTs  = record.startTs;
        seg.endTs    = record.endTs;
        seg.fragmentIndex = i;
        seg.fragmentCount = fragmentCount;
        seg.firstFrameSeq = fragments[i].isEmpty() ? 0 : fragments[i].front().frameSeq;
        seg.frames.assign(fragments[i].begin(), fragments[i].end());

        const auto payload = monitor::serializePlaybackSegment(seg);
        if (payload.empty()) {
            continue;
        }
        if (m_gateway) {
            m_gateway->sendToSession(session, monitor::Cmd::PlaybackSegment, deviceId, channel, seq, payload);
        }
    }
}

void RecordStore::deliverEmptySegment(Session* session, quint32 deviceId, quint8 channel,
                                      qint64 startTs, qint64 endTs, quint32 seq)
{
    monitor::PlaybackSegmentPayload seg;
    seg.recordId = 0;
    seg.deviceId = deviceId;
    seg.channel  = channel;
    seg.startTs  = static_cast<std::uint64_t>(startTs > 0 ? startTs : 0);
    seg.endTs    = static_cast<std::uint64_t>(endTs > 0 ? endTs : 0);
    seg.fragmentIndex = 0;
    seg.fragmentCount = 1;
    seg.firstFrameSeq = 0;

    const auto payload = monitor::serializePlaybackSegment(seg);
    if (payload.empty() || !m_gateway) {
        return;
    }
    m_gateway->sendToSession(session, monitor::Cmd::PlaybackSegment, deviceId, channel, seq, payload);
}

} // namespace platform
