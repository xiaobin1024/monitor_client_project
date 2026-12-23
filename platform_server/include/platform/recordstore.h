#ifndef PLATFORM_RECORDSTORE_H
#define PLATFORM_RECORDSTORE_H

#include <cstdint>

#include <QByteArray>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPair>
#include <QSqlDatabase>
#include <QString>
#include <QVector>

#include "monitor/MessageTypes.h"

namespace platform {

class Gateway;
class Session;

// 录像存储（设计文档 2.5）：片段帧本体落文件系统，SQLite 只存片段索引（设备 / 通道 /
// 时间段检索），提供回放片段查询与帧加载。实时帧按设备 / 通道累积缓冲，按时间窗 / 帧数 /
// 字节兜底切段落盘；设备离线与停止时把残余缓冲落成尾段；回放查询检索片段后按 60KB 上限
// 切分片下发 PlaybackSegment(0x0111)，无命中回一条空段。W4 单线程事件循环，库访问互斥锁保护。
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
    // 关闭数据库连接；先 flush 残余缓冲为尾段。
    void close();

    // 切段口径（可配常量，本期取推荐默认值）。
    static constexpr qint64  SEGMENT_WINDOW_MS   = 5000;   // 主切分时间窗
    static constexpr quint32 SEGMENT_MAX_FRAMES  = 120;    // 帧数兜底上限
    static constexpr quint64 SEGMENT_MAX_BYTES = 256 * 1024; // 缓冲字节兜底上限
    static constexpr quint64 PLAYBACK_FRAGMENT_MAX_BYTES = 60 * 1024; // 单条分片字节上限

public slots:
    // 片段索引到达：登记 / 更新 records 索引。
    void onSegmentReported(Session* session, const monitor::Record& record);
    // 回放查询到达：检索片段，分片逐帧下发 PlaybackSegment；无命中回空段。
    void onPlaybackQueryReceived(Session* session, quint32 deviceId, quint8 channel,
                                 qint64 startTs, qint64 endTs, quint32 seq);
    // 实时帧到达：按设备 / 通道累积缓冲，达到切段口径即落盘。
    void onFrameReported(Session* session, quint32 deviceId, quint8 channel,
                        qint64 ts, quint32 frameSeq, const QByteArray& jpeg);
    // 设备离线：把该设备残余缓冲落成尾段。
    void onDeviceOffline(quint32 deviceId, quint8 reason);

signals:
    // 片段落盘并写索引完成。
    void segmentSaved(const monitor::Record& record);

private:
    // 落盘帧条目：时间戳 / 帧序号 / 字节（文件内元数据随帧保留）。
    struct StoredFrame {
        qint64 ts = 0;
        quint32 seq = 0;
        QByteArray jpeg;
    };
    // 缓冲内单帧。
    struct PendingFrame {
        qint64 ts = 0;
        quint32 frameSeq = 0;
        QByteArray jpeg;
    };
    // 单设备 + 单通道的累积缓冲。
    struct PendingBuffer {
        quint32 deviceId = 0;
        quint8  channel = 0;
        QVector<PendingFrame> frames;
        quint64 bytes = 0;
    };

    // 由 record 推导帧文件路径（filePath 为空时按 frameDir/deviceId/channel/recordId.dat 生成）。
    QString framePath(const monitor::Record& record) const;
    // 内部：按 ts(8)+seq(4)+len(4)+jpeg 写 / 读带元数据的帧序列。
    bool writeStoredFrames(const QString& path, const QVector<StoredFrame>& frames) const;
    QVector<StoredFrame> readStoredFrames(const QString& path) const;
    // 包装：公共字节接口（ts/seq 回填 0 / 段内下标）。
    bool writeFrames(const QString& path, const QVector<QByteArray>& frames) const;
    QVector<QByteArray> readFrames(const QString& path) const;
    // 按 recordId 主键写 / 覆盖索引行（调用方持锁）。
    bool upsertIndex(const monitor::Record& record);
    // 在已持锁上下文写文件 + 索引（不重复加锁）。
    bool writeSegmentLocked(const monitor::Record& record, const QVector<StoredFrame>& frames);
    // 分配下一个本地 recordId（调用方持锁）。
    quint32 nextRecordIdLocked();

    // 持锁上下文检索 / 读帧（公共方法加锁后委托）。
    QVector<monitor::Record> queryLocked(quint32 deviceId, quint8 channel,
                                        qint64 startTs, qint64 endTs) const;
    QVector<StoredFrame> loadStoredLocked(const monitor::Record& record) const;

    // 把单个缓冲落成一段；空缓冲不落盘（调用方持锁）。
    void flushBufferLocked(PendingBuffer& buf);
    // 落地指定设备全部通道缓冲；deviceId=0 表示全部（调用方持锁）。
    void flushDeviceLocked(quint32 deviceId);

    // 把片段帧组成分片序列；单帧不跨片，单片不超 PLAYBACK_FRAGMENT_MAX_BYTES。
    QVector<QVector<monitor::PlaybackSegmentFrame>> splitFragmentsLocked(
        const QVector<monitor::PlaybackSegmentFrame>& frames) const;
    // 下发一条片段的全部分片到查询会话。
    void deliverSegmentLocked(Session* session, const monitor::Record& record,
                             quint32 deviceId, quint8 channel, quint32 seq);
    // 下发无录像空段（recordId=0、片内帧数 0）。
    void deliverEmptySegment(Session* session, quint32 deviceId, quint8 channel,
                            qint64 startTs, qint64 endTs, quint32 seq);

    Gateway*    m_gateway = nullptr;
    mutable QMutex m_mutex;
    QSqlDatabase m_db;
    QString     m_frameDir;
    QString     m_connName;
    bool        m_inited = false;
    QHash<QPair<quint32, quint8>, PendingBuffer> m_pending;
};

} // namespace platform

#endif // PLATFORM_RECORDSTORE_H
