#include "crc32.h"

namespace fdm::common {

std::uint32_t crc32(std::span<const std::uint8_t> bytes)
{
    std::uint32_t value = 0xffffffffu;
    for (const std::uint8_t byte : bytes) {
        value ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            const std::uint32_t mask = -(value & 1u);
            value = (value >> 1) ^ (0xedb88320u & mask);
        }
    }
    return value ^ 0xffffffffu;
}

} // namespace fdm::common
