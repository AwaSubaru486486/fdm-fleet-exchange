#include "storage.h"

#include <QSqlRecord>

#include <algorithm>
#include <stdexcept>

namespace fdm::common::storage {

static std::runtime_error invalid(const QString &column, const char *expected)
{
    // Identify the damaged field without leaking its contents.
    return std::runtime_error(("Invalid SQLite field " + column + ", expected " + expected).toStdString());
}

void verifyColumns(const QSqlQuery &query, const QStringList &columns)
{
    const QSqlRecord record = query.record();
    if (record.count() != columns.size()) {
        throw std::runtime_error("Unexpected SQLite projection size");
    }
    for (int index = 0; index < record.count(); ++index) {
        if (record.fieldName(index) != columns.at(index)) {
            throw invalid(columns.at(index), "the declared projection order");
        }
    }
}

QVariant SqlRow::required(int index, const QString &column) const
{
    const QVariant value = query_.value(index);
    if (!value.isValid() || value.isNull()) {
        throw invalid(column, "a non-null value");
    }
    return value;
}

std::uint64_t SqlRow::u64(int index, const QString &column) const
{
    const QVariant value = required(index, column);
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

std::int64_t SqlRow::i64(int index, const QString &column) const
{
    const QVariant value = required(index, column);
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

std::int64_t SqlRow::bounded(int index, std::int64_t low, std::int64_t high) const
{
    const std::int64_t number = i64(index);
    if (number < low || number > high) {
        throw invalid(columns_.at(index), "integer within the declared range");
    }
    return number;
}

std::uint32_t SqlRow::u32(int index) const
{
    return static_cast<std::uint32_t>(bounded(index, 0, UINT32_MAX));
}

std::int32_t SqlRow::i32(int index) const
{
    return static_cast<std::int32_t>(bounded(index, INT32_MIN, INT32_MAX));
}

std::uint16_t SqlRow::u16(int index) const
{
    return static_cast<std::uint16_t>(bounded(index, 0, UINT16_MAX));
}

bool SqlRow::boolean(int index) const
{
    return bounded(index, 0, 1) != 0;
}

QByteArray SqlRow::hexBytes(int index, const QString &column, qsizetype expectedBytes) const
{
    const QVariant value = required(index, column);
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

BatchId SqlRow::batchId(int index) const
{
    BatchId id {};
    const QByteArray raw = hexBytes(index, columns_.at(index), id.size());
    std::copy(raw.cbegin(), raw.cend(), id.begin());
    return id;
}

CommandDigest SqlRow::digest(int index) const
{
    CommandDigest digest {};
    const QByteArray raw = hexBytes(index, columns_.at(index), digest.size());
    std::copy(raw.cbegin(), raw.cend(), digest.begin());
    return digest;
}

std::string SqlRow::bytes(int index) const
{
    const QString &column = columns_.at(index);
    const QVariant value = required(index, column);
    if (value.typeId() != QMetaType::QString && value.typeId() != QMetaType::QByteArray) {
        throw invalid(column, "TEXT or opaque bytes");
    }
    return value.toByteArray().toStdString();
}

} // namespace fdm::common::storage
