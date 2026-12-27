#pragma once

#include "session.h"

#include <algorithm>

namespace wave {

inline AlarmRule ruleFor(const std::vector<AlarmRule> &rows, std::uint64_t id,
                         std::uint32_t device = 0)
{
    const auto matches = [=](const AlarmRule &r) {
        return r.rule_id == id && r.device_id == device;
    };
    CHECK(std::count_if(rows.begin(), rows.end(), matches) == 1);
    return *std::find_if(rows.begin(), rows.end(), matches);
}

} // namespace wave
