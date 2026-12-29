import std;
import vx.core;
import vx.io;
import vx.audio;
import vx.test;

namespace {

using namespace vx;

std::vector<byte> make_custom_wav_bytes(
    u16 audio_format,
    u16 channels,
    u32 sample_rate,
    u16 bits_per_sample,
    std::span<const byte> pcm_data,
    bool include_odd_junk_chunk) {
    const u32 junk_size = include_odd_junk_chunk ? 5u : 0u; // 奇数长度，测试 1 字节偶对齐跳过
    const u32 junk_total = include_odd_junk_chunk ? (8u + junk_size + 1u) : 0u;
    const u32 data_padded = static_cast<u32>(pcm_data.size() + (pcm_data.size() & 1u));
    const u32 riff_size = 4u + 24u + junk_total + 8u + data_padded;
    const u16 block_align = static_cast<u16>(channels * (bits_per_sample / 8));

    io::ByteWriter w(io::Endian::Little);
    auto write_tag = [&](std::string_view tag) {
        for (char c : tag) {
            w.write_u8(static_cast<u8>(c));
        }
    };

    write_tag("RIFF");
    w.write_u32(riff_size);
    write_tag("WAVE");

    write_tag("fmt ");
    w.write_u32(16u);
    w.write_u16(audio_format);
    w.write_u16(channels);
    w.write_u32(sample_rate);
    w.write_u32(sample_rate * block_align);
    w.write_u16(block_align);
    w.write_u16(bits_per_sample);

    if (include_odd_junk_chunk) {
        write_tag("JUNK");
        w.write_u32(junk_size);
        for (u32 i = 0; i < junk_size; ++i) {
            w.write_u8(static_cast<u8>(0xAA));
        }
        w.write_u8(0u); // 偶对齐填充字节
    }

    write_tag("data");
    w.write_u32(static_cast<u32>(pcm_data.size()));
    w.write_bytes(pcm_data);
    if ((pcm_data.size() & 1u) != 0u) {
        w.write_u8(0u);
    }
    return w.take();
}

const test::TestRegistrar kWavRoundTripMono{"audio", "wav_roundtrip_mono_16bit", [] {
    const auto src = audio::make_sine_wave(440.0f, 0.05f, 48000, 0.6f);
    test::expect_true(src.is_valid());
    test::expect_eq(src.channels, 1u);
    test::expect_eq(src.frame_count(), 2400u);

    auto encoded = audio::encode_wav(src);
    test::expect_ok(encoded);
    test::expect_eq(encoded->size(), 44u + src.samples.size() * 2u);

    auto decoded = audio::decode_wav(*encoded);
    test::expect_ok(decoded);
    test::expect_eq(decoded->sample_rate, 48000u);
    test::expect_eq(decoded->channels, 1u);
    test::expect_eq(decoded->samples.size(), src.samples.size());

    f32 max_err = 0.0f;
    for (usize i = 0; i < src.samples.size(); ++i) {
        max_err = std::max(max_err, std::abs(src.samples[i] - decoded->samples[i]));
    }
    test::expect_true(max_err < 1e-3f);
}};

const test::TestRegistrar kWavRoundTripStereo{"audio", "wav_roundtrip_stereo_16bit", [] {
    audio::AudioClip src{};
    src.sample_rate = 44100;
    src.channels = 2;
    src.samples = {0.0f, 0.0f, 0.5f, -0.5f, 0.9f, -0.25f, -0.8f, 0.75f};

    auto encoded = audio::encode_wav(src);
    test::expect_ok(encoded);
    auto decoded = audio::decode_wav(*encoded);
    test::expect_ok(decoded);
    test::expect_eq(decoded->sample_rate, 44100u);
    test::expect_eq(decoded->channels, 2u);
    test::expect_eq(decoded->frame_count(), 4u);

    for (usize i = 0; i < src.samples.size(); ++i) {
        test::expect_near(decoded->samples[i], src.samples[i], 1e-3);
    }
}};

const test::TestRegistrar kWavFormatsAndJunk{"audio", "wav_pcm8_pcm24_float32_and_junk", [] {
    // 1) 8-bit PCM + 奇数长度 JUNK 块
    {
        io::ByteWriter pcm(io::Endian::Little);
        pcm.write_u8(128);
        pcm.write_u8(255);
        pcm.write_u8(0);
        const auto bytes = make_custom_wav_bytes(1, 1, 16000, 8, pcm.bytes(), true);
        auto clip = audio::decode_wav(bytes);
        test::expect_ok(clip);
        test::expect_eq(clip->samples.size(), 3u);
        test::expect_near(clip->samples[0], 0.0, 1e-3);
        test::expect_true(clip->samples[1] > 0.98f);
        test::expect_true(clip->samples[2] <= -0.99f);
    }

    // 2) 24-bit PCM（0, +max/2, -max/2）
    {
        io::ByteWriter pcm(io::Endian::Little);
        // 0
        pcm.write_u8(0); pcm.write_u8(0); pcm.write_u8(0);
        // +4194304 (0x400000 -> +0.5)
        pcm.write_u8(0x00); pcm.write_u8(0x00); pcm.write_u8(0x40);
        // -4194304 (0xC00000 -> -0.5)
        pcm.write_u8(0x00); pcm.write_u8(0x00); pcm.write_u8(0xC0);
        const auto bytes = make_custom_wav_bytes(1, 1, 48000, 24, pcm.bytes(), true);
        auto clip = audio::decode_wav(bytes);
        test::expect_ok(clip);
        test::expect_eq(clip->samples.size(), 3u);
        test::expect_near(clip->samples[0], 0.0, 1e-5);
        test::expect_near(clip->samples[1], 0.5, 1e-5);
        test::expect_near(clip->samples[2], -0.5, 1e-5);
    }

    // 3) 32-bit IEEE float
    {
        io::ByteWriter pcm(io::Endian::Little);
        pcm.write_f32(0.25f);
        pcm.write_f32(-0.75f);
        const auto bytes = make_custom_wav_bytes(3, 2, 48000, 32, pcm.bytes(), false);
        auto clip = audio::decode_wav(bytes);
        test::expect_ok(clip);
        test::expect_eq(clip->channels, 2u);
        test::expect_eq(clip->frame_count(), 1u);
        test::expect_near(clip->samples[0], 0.25, 1e-6);
        test::expect_near(clip->samples[1], -0.75, 1e-6);
    }
}};

const test::TestRegistrar kWavInvalidInputs{"audio", "wav_invalid_headers_rejected", [] {
    std::vector<byte> empty{};
    test::expect_true(!audio::decode_wav(empty).has_value());

    std::vector<byte> bad_magic(16, byte{0x42});
    test::expect_true(!audio::decode_wav(bad_magic).has_value());

    // 截断的 RIFF/WAVE
    std::vector<byte> truncated{byte{'R'}, byte{'I'}, byte{'F'}, byte{'F'},
                                byte{10}, byte{0}, byte{0}, byte{0},
                                byte{'W'}, byte{'A'}, byte{'V'}, byte{'E'},
                                byte{'f'}, byte{'m'}, byte{'t'}, byte{' '},
                                byte{16}, byte{0}, byte{0}, byte{0}};
    test::expect_true(!audio::decode_wav(truncated).has_value());

    // 无效片段编码应报错
    audio::AudioClip invalid_clip{};
    test::expect_true(!audio::encode_wav(invalid_clip).has_value());
}};

const test::TestRegistrar kProceduralGenerators{"audio", "procedural_waveforms_valid", [] {
    const auto sine = audio::make_sine_wave(440.0f, 0.1f, 48000, 0.5f);
    const auto square = audio::make_square_wave(220.0f, 0.1f, 48000, 0.4f);
    const auto impact = audio::make_impact_sfx(0.16f, 48000, 160.0f);

    test::expect_true(sine.is_valid());
    test::expect_true(square.is_valid());
    test::expect_true(impact.is_valid());
    test::expect_eq(sine.frame_count(), 4800u);
    test::expect_eq(square.frame_count(), 4800u);
    test::expect_eq(impact.frame_count(), 7680u);

    f64 impact_energy = 0.0;
    for (f32 s : impact.samples) {
        test::expect_true(s >= -1.0f && s <= 1.0f);
        impact_energy += static_cast<f64>(s) * static_cast<f64>(s);
    }
    test::expect_true(impact_energy > 10.0);
}};

} // namespace
