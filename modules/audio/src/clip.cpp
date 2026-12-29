module vx.audio;

import std;
import vx.core;
import vx.math;
import vx.io;

namespace vx::audio {

namespace {

constexpr bool match_fourcc(std::span<const byte> bytes, std::string_view tag) noexcept {
    if (bytes.size() != 4 || tag.size() != 4) {
        return false;
    }
    return static_cast<char>(bytes[0]) == tag[0] &&
           static_cast<char>(bytes[1]) == tag[1] &&
           static_cast<char>(bytes[2]) == tag[2] &&
           static_cast<char>(bytes[3]) == tag[3];
}

void write_fourcc(io::ByteWriter& writer, std::string_view tag) {
    for (char ch : tag) {
        writer.write_u8(static_cast<u8>(ch));
    }
}

f32 decode_pcm24(std::span<const byte> p) noexcept {
    i32 value = static_cast<i32>(p[0]) |
                (static_cast<i32>(p[1]) << 8) |
                (static_cast<i32>(p[2]) << 16);
    if ((value & 0x00800000) != 0) {
        value |= ~0x00FFFFFF;
    }
    return static_cast<f32>(value) / 8388608.0f;
}

} // namespace

Result<AudioClip> decode_wav(std::span<const byte> bytes) {
    if (bytes.size() < 12) {
        return err(ErrorCode::InvalidArgument, "WAV 数据过短，无法解析 RIFF 头");
    }

    io::ByteReader reader(bytes, io::Endian::Little);
    auto riff_tag = reader.read_bytes(4);
    auto riff_size = reader.read_u32();
    auto wave_tag = reader.read_bytes(4);
    if (!riff_tag || !riff_size || !wave_tag) {
        return err(ErrorCode::InvalidArgument, "WAV RIFF/WAVE 头读取失败");
    }
    if (!match_fourcc(*riff_tag, "RIFF") || !match_fourcc(*wave_tag, "WAVE")) {
        return err(ErrorCode::InvalidArgument, "WAV 文件签名无效（期望 RIFF/WAVE）");
    }

    bool has_fmt = false;
    bool has_data = false;
    u16 audio_format = 0;
    u16 channels = 0;
    u32 sample_rate = 0;
    u16 bits_per_sample = 0;
    std::span<const byte> data_chunk{};

    while (reader.remaining() >= 8) {
        auto chunk_id = reader.read_bytes(4);
        auto chunk_size_res = reader.read_u32();
        if (!chunk_id || !chunk_size_res) {
            return err(ErrorCode::InvalidArgument, "WAV 块头读取失败");
        }
        const u32 chunk_size = *chunk_size_res;
        if (chunk_size > reader.remaining()) {
            return err(ErrorCode::InvalidArgument, "WAV 块长度超出剩余缓冲范围");
        }

        if (match_fourcc(*chunk_id, "fmt ")) {
            if (chunk_size < 16) {
                return err(ErrorCode::InvalidArgument, "WAV fmt 块过短");
            }
            const usize fmt_end = reader.position() + chunk_size;
            auto fmt_res = reader.read_u16();
            auto ch_res = reader.read_u16();
            auto sr_res = reader.read_u32();
            auto byte_rate_res = reader.read_u32();
            auto block_align_res = reader.read_u16();
            auto bps_res = reader.read_u16();
            if (!fmt_res || !ch_res || !sr_res || !byte_rate_res || !block_align_res || !bps_res) {
                return err(ErrorCode::InvalidArgument, "WAV fmt 块字段读取失败");
            }
            audio_format = *fmt_res;
            channels = *ch_res;
            sample_rate = *sr_res;
            bits_per_sample = *bps_res;
            has_fmt = true;
            if (auto st = reader.seek(fmt_end); !st) {
                return std::unexpected(st.error());
            }
        } else if (match_fourcc(*chunk_id, "data")) {
            auto payload = reader.read_bytes(chunk_size);
            if (!payload) {
                return std::unexpected(payload.error());
            }
            data_chunk = *payload;
            has_data = true;
        } else {
            // 跳过未知元数据块（如 JUNK、LIST、INFO 等）
            if (auto st = reader.skip(chunk_size); !st) {
                return std::unexpected(st.error());
            }
        }

        // RIFF 块长度按 2 字节偶对齐，奇数长度块后存在 1 字节填充
        if ((chunk_size & 1u) != 0u && reader.remaining() > 0) {
            (void)reader.skip(1);
        }
    }

    if (!has_fmt || !has_data) {
        return err(ErrorCode::InvalidArgument, "WAV 缺少必需的 fmt 或 data 块");
    }
    if (sample_rate == 0 || (channels != 1 && channels != 2)) {
        return err(ErrorCode::Unsupported, "WAV 仅支持非零采样率与 1/2 声道");
    }

    const bool is_pcm = (audio_format == 1);
    const bool is_float = (audio_format == 3);
    if (!is_pcm && !is_float) {
        return err(ErrorCode::Unsupported, "WAV 仅支持 PCM（格式 1）或 IEEE float（格式 3）");
    }

    const usize bytes_per_sample = bits_per_sample / 8;
    if ((is_pcm && bits_per_sample != 8 && bits_per_sample != 16 && bits_per_sample != 24) ||
        (is_float && bits_per_sample != 32) ||
        bytes_per_sample == 0) {
        return err(ErrorCode::Unsupported, "不支持的 WAV 位深");
    }

    const usize frame_bytes = bytes_per_sample * channels;
    if (data_chunk.empty() || (data_chunk.size() % frame_bytes) != 0) {
        return err(ErrorCode::InvalidArgument, "WAV data 块大小与采样帧格式不对齐");
    }

    const usize total_samples = data_chunk.size() / bytes_per_sample;
    AudioClip clip{};
    clip.sample_rate = sample_rate;
    clip.channels = channels;
    clip.samples.resize(total_samples);

    io::ByteReader pcm_reader(data_chunk, io::Endian::Little);
    for (usize i = 0; i < total_samples; ++i) {
        if (is_pcm) {
            switch (bits_per_sample) {
            case 8: {
                auto v = pcm_reader.read_u8();
                if (!v) {
                    return std::unexpected(v.error());
                }
                clip.samples[i] = (static_cast<f32>(*v) - 128.0f) / 128.0f;
                break;
            }
            case 16: {
                auto v = pcm_reader.read_i16();
                if (!v) {
                    return std::unexpected(v.error());
                }
                clip.samples[i] = static_cast<f32>(*v) / 32768.0f;
                break;
            }
            case 24: {
                auto raw = pcm_reader.read_bytes(3);
                if (!raw) {
                    return std::unexpected(raw.error());
                }
                clip.samples[i] = decode_pcm24(*raw);
                break;
            }
            default:
                break;
            }
        } else {
            auto v = pcm_reader.read_f32();
            if (!v) {
                return std::unexpected(v.error());
            }
            clip.samples[i] = *v;
        }
    }

    return clip;
}

Result<std::vector<byte>> encode_wav(const AudioClip& clip) {
    if (!clip.is_valid()) {
        return err(ErrorCode::InvalidArgument, "待编码 AudioClip 参数无效");
    }

    const usize data_bytes_sz = clip.samples.size() * sizeof(i16);
    if (data_bytes_sz > static_cast<usize>(std::numeric_limits<u32>::max() - 36)) {
        return err(ErrorCode::InvalidArgument, "AudioClip 过大，超出 RIFF/WAVE 32 位长度限制");
    }

    const u32 data_size = static_cast<u32>(data_bytes_sz);
    const u32 riff_size = 36u + data_size;
    const u16 block_align = static_cast<u16>(clip.channels * sizeof(i16));
    const u32 byte_rate = clip.sample_rate * block_align;

    io::ByteWriter writer(io::Endian::Little);
    writer.reserve(44 + data_bytes_sz);

    write_fourcc(writer, "RIFF");
    writer.write_u32(riff_size);
    write_fourcc(writer, "WAVE");

    write_fourcc(writer, "fmt ");
    writer.write_u32(16u);
    writer.write_u16(1u); // PCM
    writer.write_u16(static_cast<u16>(clip.channels));
    writer.write_u32(clip.sample_rate);
    writer.write_u32(byte_rate);
    writer.write_u16(block_align);
    writer.write_u16(16u);

    write_fourcc(writer, "data");
    writer.write_u32(data_size);
    for (f32 s : clip.samples) {
        const f32 clamped = math::clamp(s, -1.0f, 1.0f);
        const i32 q = static_cast<i32>(std::lround(clamped * 32767.0f));
        writer.write_i16(static_cast<i16>(math::clamp(q, -32768, 32767)));
    }

    return writer.take();
}

AudioClip make_sine_wave(
    f32 frequency_hz,
    f32 duration_sec,
    u32 sample_rate,
    f32 amplitude) {
    AudioClip clip{};
    clip.sample_rate = sample_rate > 0 ? sample_rate : 48000u;
    clip.channels = 1;
    const usize frames = std::max<usize>(
        1, static_cast<usize>(std::lround(std::max(0.0f, duration_sec) * static_cast<f32>(clip.sample_rate))));
    clip.samples.resize(frames);

    const f32 amp = math::clamp(amplitude, 0.0f, 1.0f);
    const f32 inv_sr = 1.0f / static_cast<f32>(clip.sample_rate);
    for (usize i = 0; i < frames; ++i) {
        const f32 t = static_cast<f32>(i) * inv_sr;
        clip.samples[i] = amp * std::sin(math::kTwoPi * frequency_hz * t);
    }
    return clip;
}

AudioClip make_square_wave(
    f32 frequency_hz,
    f32 duration_sec,
    u32 sample_rate,
    f32 amplitude) {
    AudioClip clip{};
    clip.sample_rate = sample_rate > 0 ? sample_rate : 48000u;
    clip.channels = 1;
    const usize frames = std::max<usize>(
        1, static_cast<usize>(std::lround(std::max(0.0f, duration_sec) * static_cast<f32>(clip.sample_rate))));
    clip.samples.resize(frames);

    const f32 amp = math::clamp(amplitude, 0.0f, 1.0f);
    const f32 inv_sr = 1.0f / static_cast<f32>(clip.sample_rate);
    for (usize i = 0; i < frames; ++i) {
        const f32 t = static_cast<f32>(i) * inv_sr;
        const f32 s = std::sin(math::kTwoPi * frequency_hz * t);
        clip.samples[i] = s >= 0.0f ? amp : -amp;
    }
    return clip;
}

AudioClip make_impact_sfx(
    f32 duration_sec,
    u32 sample_rate,
    f32 base_freq_hz) {
    AudioClip clip{};
    clip.sample_rate = sample_rate > 0 ? sample_rate : 48000u;
    clip.channels = 1;
    const f32 safe_dur = std::max(0.01f, duration_sec);
    const usize frames = std::max<usize>(
        1, static_cast<usize>(std::lround(safe_dur * static_cast<f32>(clip.sample_rate))));
    clip.samples.resize(frames);

    // 使用固定种子 PCG32，确保跨平台音效波形完全确定
    math::Rng rng{0xC0FFEE123456789Bull};
    const f32 inv_sr = 1.0f / static_cast<f32>(clip.sample_rate);
    f32 phase = 0.0f;

    for (usize i = 0; i < frames; ++i) {
        const f32 t = static_cast<f32>(i) * inv_sr;
        const f32 u = t / safe_dur;

        // 瞬态频率指数下滑的锤击低频 + 快速衰减的高频噪声爆发
        const f32 freq = base_freq_hz * std::exp(-3.2f * u) + 38.0f;
        phase += math::kTwoPi * freq * inv_sr;
        const f32 body_env = std::exp(-18.0f * t / std::max(0.08f, safe_dur));
        const f32 noise_env = std::exp(-45.0f * t / std::max(0.08f, safe_dur));
        const f32 thud = std::sin(phase) * body_env * 0.78f;
        const f32 crack = rng.range_f32(-1.0f, 1.0f) * noise_env * 0.35f;

        // 末尾微小淡出消除截断爆音
        const f32 tail_fade = (u > 0.9f) ? ((1.0f - u) / 0.1f) : 1.0f;
        clip.samples[i] = math::clamp((thud + crack) * tail_fade, -1.0f, 1.0f);
    }
    return clip;
}

} // namespace vx::audio
