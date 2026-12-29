import std;
import vx.core;
import vx.io;
import vx.test;

namespace {

void check_roundtrip(vx::io::Endian endian) {
    vx::io::ByteWriter writer(endian);
    writer.write_u8(0xAB);
    writer.write_u16(0x1234);
    writer.write_u32(0xDEADBEEFu);
    writer.write_u64(0x0123456789ABCDEFull);
    writer.write_i32(-987654);
    writer.write_f32(3.5f);
    writer.write_f64(-12.25);
    writer.write_bool(true);
    writer.write_string("VitaminX");

    vx::io::ByteReader reader(writer.bytes(), endian);
    vx::test::expect_eq(*reader.read_u8(), vx::u8{0xAB});
    vx::test::expect_eq(*reader.read_u16(), vx::u16{0x1234});
    vx::test::expect_eq(*reader.read_u32(), vx::u32{0xDEADBEEFu});
    vx::test::expect_eq(*reader.read_u64(), vx::u64{0x0123456789ABCDEFull});
    vx::test::expect_eq(*reader.read_i32(), vx::i32{-987654});
    vx::test::expect_near(*reader.read_f32(), 3.5);
    vx::test::expect_near(*reader.read_f64(), -12.25);
    vx::test::expect_eq(*reader.read_bool(), true);
    vx::test::expect_eq(*reader.read_string(), std::string{"VitaminX"});
    vx::test::expect_true(reader.eof());
    vx::test::expect_err(reader.read_u8(), vx::ErrorCode::OutOfRange);
}

const vx::test::TestRegistrar t_binary{"binary", "little_and_big_endian_roundtrip", [] {
    check_roundtrip(vx::io::Endian::Little);
    check_roundtrip(vx::io::Endian::Big);

    vx::io::ByteWriter w(vx::io::Endian::Big);
    w.write_u16(0x1234);
    const auto b = w.bytes();
    vx::test::expect_eq(std::to_integer<vx::u8>(b[0]), vx::u8{0x12});
    vx::test::expect_eq(std::to_integer<vx::u8>(b[1]), vx::u8{0x34});
}};

} // namespace
