// ============================================================================
// 模块分区：vx.io:binary（二进制读写流）
// 功能：提供显式指定字节序（小端/大端）的内存字节写入器与带越界校验的读取器，
//       用于网络协议封包、资源缓存与自定义二进制格式序列化。
// 核心接口：
//   Endian（Little, Big）
//   ByteWriter（write_u8..u64/i8..i64/f32/f64/bool/bytes/string, bytes/take）
//   ByteReader（read_u8..u64/i8..i64/f32/f64/bool/bytes/string, seek/skip/eof）
// 用法：
//   import vx.io;
//   vx::io::ByteWriter w{vx::io::Endian::Little};
//   w.write_u32(0x12345678u); w.write_string("VX");
//   vx::io::ByteReader r{w.bytes(), vx::io::Endian::Little};
//   auto magic = r.read_u32();
// ============================================================================
export module vx.io:binary;

import std;
import vx.core;

export namespace vx::io {

enum class Endian : u8 {
    Little,
    Big,
};

class ByteWriter {
public:
    explicit ByteWriter(Endian endian = Endian::Little) noexcept : endian_(endian) {}

    Endian endian() const noexcept { return endian_; }

    void write_u8(u8 value);
    void write_u16(u16 value);
    void write_u32(u32 value);
    void write_u64(u64 value);

    void write_i8(i8 value);
    void write_i16(i16 value);
    void write_i32(i32 value);
    void write_i64(i64 value);

    void write_f32(f32 value);
    void write_f64(f64 value);
    void write_bool(bool value);

    void write_bytes(std::span<const byte> data);
    void write_string(std::string_view text);

    std::span<const byte> bytes() const noexcept { return buffer_; }
    std::vector<byte> take() noexcept { return std::move(buffer_); }
    usize size() const noexcept { return buffer_.size(); }
    void clear() noexcept { buffer_.clear(); }
    void reserve(usize cap) { buffer_.reserve(cap); }

private:
    Endian endian_;
    std::vector<byte> buffer_;
};

class ByteReader {
public:
    explicit ByteReader(std::span<const byte> data, Endian endian = Endian::Little) noexcept
        : data_(data), endian_(endian) {}

    Endian endian() const noexcept { return endian_; }

    Result<u8> read_u8();
    Result<u16> read_u16();
    Result<u32> read_u32();
    Result<u64> read_u64();

    Result<i8> read_i8();
    Result<i16> read_i16();
    Result<i32> read_i32();
    Result<i64> read_i64();

    Result<f32> read_f32();
    Result<f64> read_f64();
    Result<bool> read_bool();

    Result<std::span<const byte>> read_bytes(usize count);
    Result<std::string> read_string();

    usize position() const noexcept { return pos_; }
    usize remaining() const noexcept { return data_.size() - pos_; }
    bool eof() const noexcept { return pos_ >= data_.size(); }

    Status seek(usize offset);
    Status skip(usize count);

private:
    std::span<const byte> data_;
    Endian endian_;
    usize pos_{0};
};

} // namespace vx::io
