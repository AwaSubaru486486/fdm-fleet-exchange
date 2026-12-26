#include "command_digest.h"
#include "codec.h"

#include <QCryptographicHash>

#include <algorithm>

namespace fdm::common {

namespace {

CommandDigest digestOf(const std::vector<std::uint8_t> &input)
{
    QByteArray bytes;
    for (const auto byte : input) {
        bytes.append(static_cast<char>(byte));
    }
    const QByteArray hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    CommandDigest result {};
    std::copy(hash.cbegin(), hash.cend(), result.begin());
    return result;
}

} // namespace

CommandDigest computeCommandParamDigest(const CmdRequestPayload &request)
{
    const auto input = encodeCanonicalCommandDigestInput(request);
    return input.empty() ? CommandDigest{} : digestOf(input);
}

bool verifyCommandParamDigest(const CmdRequestPayload &request)
{
    const auto input = encodeCanonicalCommandDigestInput(request);
    return !input.empty() && digestOf(input) == request.param_digest;
}

} // namespace fdm::common
