#ifndef MONITOR_CRC16_H
#define MONITOR_CRC16_H

#include <cstddef>
#include <cstdint>

namespace monitor {

// CRC-16/CCITT-FALSE：poly 0x1021，init 0xFFFF，输入 / 输出不反射，xorout 0x0000。
// 覆盖区间：帧头起始到载荷末尾（不含校验字段本身）。
// 三端必须使用同一参数，校验失败的帧丢弃并计入异常计数。
std::uint16_t crc16Ccitt(const std::uint8_t* data, std::size_t len);

} // namespace monitor

#endif // MONITOR_CRC16_H
