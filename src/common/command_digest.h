#pragma once

#include "models.h"

namespace fdm::common {

// SHA-256 of the canonical parameter input, for idempotency, not authentication.
// Invalid targets/parameters produce an empty (all-zero) digest and never verify.
// Senders compute before encoding. Receivers verify before evaluateRequest().
CommandDigest computeCommandParamDigest(const CmdRequestPayload &request);
bool verifyCommandParamDigest(const CmdRequestPayload &request);

} // namespace fdm::common
