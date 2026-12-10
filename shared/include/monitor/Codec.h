#ifndef MONITOR_CODEC_H
#define MONITOR_CODEC_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace monitor {

// 大端（网络字节序）字节写入游标。
class Writer {
public:
    void putU8(std::uint8_t v);
    void putU16(std::uint16_t v);
    void putU32(std::uint32_t v);
    void putU64(std::uint64_t v);
    void putString(const std::string& s); // uint16 长度前缀 + UTF-8 字节
    void putBytes(const std::uint8_t* data, std::size_t len);

    const std::vector<std::uint8_t>& bytes() const { return m_buf; }
    std::vector<std::uint8_t> release();
    void clear() { m_buf.clear(); }

private:
    std::vector<std::uint8_t> m_buf;
};

// 大端字节读取游标；越界读取返回 false，不抛出异常。
class Reader {
public:
    Reader(const std::uint8_t* data, std::size_t len);

    bool readU8(std::uint8_t& v);
    bool readU16(std::uint16_t& v);
    bool readU32(std::uint32_t& v);
    bool readU64(std::uint64_t& v);
    bool readString(std::string& s);
    bool readBytes(std::vector<std::uint8_t>& out, std::size_t len);

    std::size_t remaining() const { return m_len - m_pos; }

private:
    const std::uint8_t* m_data;
    std::size_t m_len;
    std::size_t m_pos = 0;
};

} // namespace monitor

#endif // MONITOR_CODEC_H
