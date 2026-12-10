#ifndef MONITOR_SEQUENCE_H
#define MONITOR_SEQUENCE_H

#include <cstdint>

namespace monitor {

// 单连接内自增序号生成器：用于请求—应答配对、帧时序与去重。
// 序号从 1 起，跳过 0（SEQ_INVALID 保留）；uint32 自然回绕。
class Sequence {
public:
    std::uint32_t next();
    void reset();

private:
    std::uint32_t m_seq = 0;
};

} // namespace monitor

#endif // MONITOR_SEQUENCE_H
