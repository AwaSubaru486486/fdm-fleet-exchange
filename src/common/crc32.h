#pragma once

#include <cstdint>
#include <span>

namespace fdm::common {

std::uint32_t crc32(std::span<const std::uint8_t> bytes);

} // namespace fdm::common
