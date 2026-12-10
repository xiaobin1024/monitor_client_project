#include "monitor/Codec.h"

#include <algorithm>
#include <limits>

namespace monitor {

// ---------------- Writer ----------------

void Writer::putU8(std::uint8_t v) {
    m_buf.push_back(v);
}

void Writer::putU16(std::uint16_t v) {
    m_buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    m_buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void Writer::putU32(std::uint32_t v) {
    m_buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    m_buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    m_buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    m_buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void Writer::putU64(std::uint64_t v) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        m_buf.push_back(static_cast<std::uint8_t>((v >> shift) & 0xFFu));
    }
}

void Writer::putString(const std::string& s) {
    const auto maxLen = static_cast<std::size_t>(std::numeric_limits<std::uint16_t>::max());
    const std::size_t len = std::min(s.size(), maxLen);
    putU16(static_cast<std::uint16_t>(len));
    if (len > 0) {
        m_buf.insert(m_buf.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(len));
    }
}

void Writer::putBytes(const std::uint8_t* data, std::size_t len) {
    if (len == 0 || data == nullptr) {
        return;
    }
    m_buf.insert(m_buf.end(), data, data + len);
}

std::vector<std::uint8_t> Writer::release() {
    std::vector<std::uint8_t> out;
    out.swap(m_buf);
    return out;
}

// ---------------- Reader ----------------

Reader::Reader(const std::uint8_t* data, std::size_t len)
    : m_data(data), m_len(data == nullptr ? 0 : len) {}

bool Reader::readU8(std::uint8_t& v) {
    if (remaining() < 1) {
        return false;
    }
    v = m_data[m_pos++];
    return true;
}

bool Reader::readU16(std::uint16_t& v) {
    if (remaining() < 2) {
        return false;
    }
    v = static_cast<std::uint16_t>((static_cast<std::uint16_t>(m_data[m_pos]) << 8) |
                                   static_cast<std::uint16_t>(m_data[m_pos + 1]));
    m_pos += 2;
    return true;
}

bool Reader::readU32(std::uint32_t& v) {
    if (remaining() < 4) {
        return false;
    }
    v = (static_cast<std::uint32_t>(m_data[m_pos])     << 24) |
        (static_cast<std::uint32_t>(m_data[m_pos + 1]) << 16) |
        (static_cast<std::uint32_t>(m_data[m_pos + 2]) << 8)  |
        (static_cast<std::uint32_t>(m_data[m_pos + 3]));
    m_pos += 4;
    return true;
}

bool Reader::readU64(std::uint64_t& v) {
    if (remaining() < 8) {
        return false;
    }
    v = 0;
    for (int shift = 56; shift >= 0; shift -= 8) {
        v |= static_cast<std::uint64_t>(m_data[m_pos++]) << shift;
    }
    return true;
}

bool Reader::readString(std::string& s) {
    std::uint16_t len = 0;
    if (!readU16(len)) {
        return false;
    }
    if (remaining() < len) {
        return false;
    }
    s.assign(reinterpret_cast<const char*>(m_data + m_pos), len);
    m_pos += len;
    return true;
}

bool Reader::readBytes(std::vector<std::uint8_t>& out, std::size_t len) {
    if (remaining() < len) {
        return false;
    }
    out.assign(m_data + m_pos, m_data + m_pos + len);
    m_pos += len;
    return true;
}

} // namespace monitor
