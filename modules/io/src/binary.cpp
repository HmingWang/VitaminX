module vx.io;

import std;
import vx.core;
import :binary;

namespace vx::io {

namespace {

bool needs_swap(Endian target) noexcept {
    constexpr bool host_little = (std::endian::native == std::endian::little);
    return (target == Endian::Little) != host_little;
}

template <std::unsigned_integral T>
T apply_endian(T value, Endian target) noexcept {
    if constexpr (sizeof(T) > 1) {
        return needs_swap(target) ? std::byteswap(value) : value;
    } else {
        return value;
    }
}

template <std::unsigned_integral T>
void append_unsigned(std::vector<byte>& buf, T value, Endian target) {
    const T ordered = apply_endian(value, target);
    const usize start = buf.size();
    buf.resize(start + sizeof(T));
    std::memcpy(buf.data() + start, &ordered, sizeof(T));
}

template <std::unsigned_integral T>
Result<T> read_unsigned(std::span<const byte> data, usize& pos, Endian target) {
    if (pos + sizeof(T) > data.size()) {
        return err(ErrorCode::OutOfRange, "ByteReader unexpected end of stream");
    }
    T ordered{};
    std::memcpy(&ordered, data.data() + pos, sizeof(T));
    pos += sizeof(T);
    return apply_endian(ordered, target);
}

} // namespace

// ---------------------------------------------------------------------------
// ByteWriter
// ---------------------------------------------------------------------------

void ByteWriter::write_u8(u8 value) { append_unsigned(buffer_, value, endian_); }
void ByteWriter::write_u16(u16 value) { append_unsigned(buffer_, value, endian_); }
void ByteWriter::write_u32(u32 value) { append_unsigned(buffer_, value, endian_); }
void ByteWriter::write_u64(u64 value) { append_unsigned(buffer_, value, endian_); }

void ByteWriter::write_i8(i8 value) { write_u8(std::bit_cast<u8>(value)); }
void ByteWriter::write_i16(i16 value) { write_u16(std::bit_cast<u16>(value)); }
void ByteWriter::write_i32(i32 value) { write_u32(std::bit_cast<u32>(value)); }
void ByteWriter::write_i64(i64 value) { write_u64(std::bit_cast<u64>(value)); }

void ByteWriter::write_f32(f32 value) { write_u32(std::bit_cast<u32>(value)); }
void ByteWriter::write_f64(f64 value) { write_u64(std::bit_cast<u64>(value)); }
void ByteWriter::write_bool(bool value) { write_u8(value ? u8{1} : u8{0}); }

void ByteWriter::write_bytes(std::span<const byte> data) {
    if (data.empty()) {
        return;
    }
    const usize start = buffer_.size();
    buffer_.resize(start + data.size());
    std::memcpy(buffer_.data() + start, data.data(), data.size());
}

void ByteWriter::write_string(std::string_view text) {
    ensure(text.size() <= std::numeric_limits<u32>::max(), "ByteWriter::write_string exceeds u32 length");
    write_u32(static_cast<u32>(text.size()));
    if (!text.empty()) {
        write_bytes(std::as_bytes(std::span<const char>{text.data(), text.size()}));
    }
}

// ---------------------------------------------------------------------------
// ByteReader
// ---------------------------------------------------------------------------

Result<u8> ByteReader::read_u8() { return read_unsigned<u8>(data_, pos_, endian_); }
Result<u16> ByteReader::read_u16() { return read_unsigned<u16>(data_, pos_, endian_); }
Result<u32> ByteReader::read_u32() { return read_unsigned<u32>(data_, pos_, endian_); }
Result<u64> ByteReader::read_u64() { return read_unsigned<u64>(data_, pos_, endian_); }

Result<i8> ByteReader::read_i8() {
    return read_u8().transform([](u8 v) { return std::bit_cast<i8>(v); });
}
Result<i16> ByteReader::read_i16() {
    return read_u16().transform([](u16 v) { return std::bit_cast<i16>(v); });
}
Result<i32> ByteReader::read_i32() {
    return read_u32().transform([](u32 v) { return std::bit_cast<i32>(v); });
}
Result<i64> ByteReader::read_i64() {
    return read_u64().transform([](u64 v) { return std::bit_cast<i64>(v); });
}

Result<f32> ByteReader::read_f32() {
    return read_u32().transform([](u32 v) { return std::bit_cast<f32>(v); });
}
Result<f64> ByteReader::read_f64() {
    return read_u64().transform([](u64 v) { return std::bit_cast<f64>(v); });
}
Result<bool> ByteReader::read_bool() {
    return read_u8().transform([](u8 v) { return v != 0; });
}

Result<std::span<const byte>> ByteReader::read_bytes(usize count) {
    if (count > remaining()) {
        return err(ErrorCode::OutOfRange, "ByteReader::read_bytes exceeds remaining buffer");
    }
    const auto slice = data_.subspan(pos_, count);
    pos_ += count;
    return slice;
}

Result<std::string> ByteReader::read_string() {
    const auto len = read_u32();
    if (!len) {
        return std::unexpected(len.error());
    }
    const auto slice = read_bytes(*len);
    if (!slice) {
        return std::unexpected(slice.error());
    }
    std::string out;
    out.resize(*len);
    if (*len > 0) {
        std::memcpy(out.data(), slice->data(), *len);
    }
    return out;
}

Status ByteReader::seek(usize offset) {
    if (offset > data_.size()) {
        return err(ErrorCode::OutOfRange, "ByteReader::seek out of range");
    }
    pos_ = offset;
    return ok();
}

Status ByteReader::skip(usize count) {
    if (count > remaining()) {
        return err(ErrorCode::OutOfRange, "ByteReader::skip exceeds remaining buffer");
    }
    pos_ += count;
    return ok();
}

} // namespace vx::io
