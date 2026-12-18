#ifndef PLATFORM_RECORDSTORE_H
#define PLATFORM_RECORDSTORE_H

#include <cstdint>

#include <QByteArray>
#include <QMutex>
#include <QObject>
#include <QSqlDatabase>
#include <QString>
#include <QVector>

#include "monitor/MessageTypes.h"

namespace platform {

class Gateway;
class Session;

// 录像存储（设计文档 2.5）：片段帧本体落文件系统，SQLite 只存片段索引（设备 / 通道 /
// 时间段检索），提供回放片段查询与帧加载。与 DeviceRegistry、StreamDispatcher 平级，
// 均为 Gateway 下游消费者，模块间无直接数据往来。本批打通索引落库、时间段检索与帧加载；
// PlaybackSegment 分段逐帧下发、实时帧旁路切分闭环留回放联调批次。W4 单线程事件循环，
// 库访问互斥锁保护。
class RecordStore : public QObject {
    Q_OBJECT
public:
    explicit RecordStore(Gateway* gateway, QObject* parent = nullptr);

    // 打开 / 创建 SQLite 库并建表、创建帧目录；成功返回 true。
    bool init(const QString& dbPath, const QString& frameDir);
    // 帧字节写文件系统，records 表写索引；失败返回 false 并记日志。
    bool saveSegment(const monitor::Record& record, const QVector<QByteArray>& frames);
    // 按设备 + 通道 + 时间段相交检索片段索引；startTs<=0 不限下限，endTs<=0 不限上限。
    QVector<monitor::Record> query(quint32 deviceId, quint8 channel,
                                   qint64 startTs, qint64 endTs) const;
    // 按索引 filePath 从文件系统读回片段帧字节；文件缺失返回空列表。
    QVector<QByteArray> loadFrames(const monitor::Record& record) const;
    // 关闭数据库连接。
    void close();

public slots:
    // 片段索引到达：登记 / 更新 records 索引（帧本体旁路落盘闭环待联调）。
    void onSegmentReported(Session* session, const monitor::Record& record);
    // 回放查询到达：按时间段检索片段索引；本批不下发分段帧。
    void onPlaybackQueryReceived(Session* session, quint32 deviceId, quint8 channel,
                                 qint64 startTs, qint64 endTs, quint32 seq);
    // 实时帧旁路预留接缝：按片段边界累积帧字节待落盘（完整切分待 Reporter 联调）。
    void onFrameReported(Session* session, quint32 deviceId, quint8 channel,
                        qint64 ts, quint32 frameSeq, const QByteArray& jpeg);

signals:
    // 片段落盘并写索引完成。
    void segmentSaved(const monitor::Record& record);

private:
    // 由 record 推导帧文件路径（filePath 为空时按 frameDir/deviceId/channel/recordId.dat 生成）。
    QString framePath(const monitor::Record& record) const;
    // 按长度前缀逐帧写文件；返回是否成功。
    bool writeFrames(const QString& path, const QVector<QByteArray>& frames) const;
    // 按长度前缀逐帧读回；文件缺失 / 损坏返回空列表。
    QVector<QByteArray> readFrames(const QString& path) const;
    // 按 recordId 主键写 / 覆盖索引行。
    bool upsertIndex(const monitor::Record& record);

    Gateway*    m_gateway = nullptr;
    mutable QMutex m_mutex;
    QSqlDatabase m_db;
    QString     m_frameDir;
    QString     m_connName;
    bool        m_inited = false;
};

} // namespace platform

#endif // PLATFORM_RECORDSTORE_H
