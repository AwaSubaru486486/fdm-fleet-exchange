#pragma once

#include "types.h"

#include <QString>
#include <optional>

namespace fdm::client {

inline std::optional<common::BatchId> parseStrictBatchHex(const QString &text)
{
    if (text.size() != 32) {
        return std::nullopt;
    }
    common::BatchId batch {};
    for (int i = 0; i < 32; ++i) {
        const auto c = text.at(i).unicode();
        unsigned digit;
        if (c >= '0' && c <= '9') {
            digit = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            digit = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            digit = c - 'A' + 10;
        } else {
            return std::nullopt;
        }
        auto &byte = batch[i / 2];
        byte = std::uint8_t(byte * 16 + digit);
    }
    if (batch == common::BatchId{}) {
        return std::nullopt;
    }
    return batch;
}

inline std::optional<std::uint64_t> parseStrictU64(const QString &text)
{
    if (text.isEmpty()) {
        return std::nullopt;
    }
    for (const auto c : text) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
    }
    bool ok = false;
    const auto number = text.toULongLong(&ok, 10);
    if (!ok) {
        return std::nullopt;
    }
    return number;
}

inline std::optional<std::uint64_t> parseStrictNonZeroU64(const QString &text)
{
    const auto value = parseStrictU64(text);
    return value && *value ? value : std::nullopt;
}

} // namespace fdm::client
