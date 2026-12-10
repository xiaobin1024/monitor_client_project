#include "monitor/Sequence.h"
#include "monitor/ProtocolConfig.h"

namespace monitor {

std::uint32_t Sequence::next() {
    ++m_seq;
    if (m_seq == SEQ_INVALID) {
        ++m_seq; // 跳过保留值 0
    }
    return m_seq;
}

void Sequence::reset() {
    m_seq = SEQ_INVALID;
}

} // namespace monitor
