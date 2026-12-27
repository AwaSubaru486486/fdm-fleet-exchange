#include "storage.h"

#include <algorithm>
#include <stdexcept>

namespace fdm::common::storage {

static std::runtime_error invalid(const QString &column, const char *expected)
{
    // Identify the damaged field without leaking its contents.
    return std::runtime_error(("Invalid SQLite field " + column + ", expected " + expected).toStdString());
}

QVariant SqlRow::required(const QString &column) const
{
    const QVariant value = query_.value(column);
    if (!value.isValid() || value.isNull()) {
        throw invalid(column, "a non-null value");
    }
    return value;
}

std::uint64_t SqlRow::u64(const QString &column) const
{
    const QVariant value = required(column);
    if (value.typeId() != QMetaType::QString) {
        throw invalid(column, "decimal TEXT");
    }
    const QString text = value.toString();
    bool ok = false;
    const std::uint64_t number = text.toULongLong(&ok, 10);
    // The canonical form also rules out signs, whitespace and leading zeroes
    // that would break the length-then-digits order used in SQL.
    if (!ok || text != decimal(number)) {
        throw invalid(column, "canonical unsigned 64-bit decimal");
    }
    return number;
}

std::int64_t SqlRow::i64(const QString &column) const
{
    const QVariant value = required(column);
    // SQLite INTEGER affinity can still contain REAL, BLOB or malformed TEXT.
    // In particular, converting a REAL to an integer may round without failing.
    if (value.typeId() != QMetaType::LongLong && value.typeId() != QMetaType::Int) {
        throw invalid(column, "SQLite INTEGER");
    }
    bool ok = false;
    const std::int64_t number = value.toLongLong(&ok);
    if (!ok) {
        throw invalid(column, "signed 64-bit integer");
    }
    return number;
}

std::int64_t SqlRow::bounded(const QString &column, std::int64_t low, std::int64_t high) const
{
    const std::int64_t number = i64(column);
    if (number < low || number > high) {
        throw invalid(column, "integer within the declared range");
    }
    return number;
}

std::uint32_t SqlRow::u32(const QString &column) const
{
    return static_cast<std::uint32_t>(bounded(column, 0, UINT32_MAX));
}

std::int32_t SqlRow::i32(const QString &column) const
{
    return static_cast<std::int32_t>(bounded(column, INT32_MIN, INT32_MAX));
}

std::uint16_t SqlRow::u16(const QString &column) const
{
    return static_cast<std::uint16_t>(bounded(column, 0, UINT16_MAX));
}

bool SqlRow::boolean(const QString &column) const
{
    return bounded(column, 0, 1) != 0;
}

QByteArray SqlRow::hexBytes(const QString &column, qsizetype expectedBytes) const
{
    const QVariant value = required(column);
    if (value.typeId() != QMetaType::QString) {
        throw invalid(column, "hexadecimal TEXT");
    }
    const QByteArray encoded = value.toByteArray();
    if (encoded.size() % 2 != 0 || (expectedBytes >= 0 && encoded.size() != expectedBytes * 2)) {
        throw invalid(column, "the correct number of hex digits");
    }
    // fromHex alone skips non-hex characters and accepts odd-length input.
    for (const char c : encoded) {
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f') && !(c >= 'A' && c <= 'F')) {
            throw invalid(column, "only hex digits");
        }
    }
    return QByteArray::fromHex(encoded);
}

BatchId SqlRow::batchId() const
{
    BatchId id {};
    const QByteArray raw = hexBytes("run_batch_id", id.size());
    std::copy(raw.cbegin(), raw.cend(), id.begin());
    return id;
}

CommandDigest SqlRow::digest() const
{
    CommandDigest digest {};
    const QByteArray raw = hexBytes("param_digest", digest.size());
    std::copy(raw.cbegin(), raw.cend(), digest.begin());
    return digest;
}

std::string SqlRow::bytes(const QString &column) const
{
    const QVariant value = required(column);
    if (value.typeId() != QMetaType::QString && value.typeId() != QMetaType::QByteArray) {
        throw invalid(column, "TEXT or opaque bytes");
    }
    return value.toByteArray().toStdString();
}

} // namespace fdm::common::storage
