// ============================================================================
// 模块分区：vx.audio:clip（音频片段、WAV 编解码与程序化合成）
// 功能：定义强类型音频片段句柄、归一化 float32 PCM 片段结构，并基于 vx.io:binary
//       实现零第三方依赖的 WAV 编解码（解码支持 PCM 8/16/24-bit 与 IEEE float 32-bit，
//       编码输出标准 16-bit PCM RIFF/WAVE），同时提供正弦波、方波与碰撞音效合成器。
// 核心接口：
//   AudioClipTag, AudioClipHandle, AudioClip
//   decode_wav(bytes), encode_wav(clip)
//   make_sine_wave(...), make_square_wave(...), make_impact_sfx(...)
// 依赖：vx.core, vx.math, vx.io
// 用法：
//   import vx.audio;
//   auto sfx = vx::audio::make_impact_sfx();
//   auto wav_bytes = vx::audio::encode_wav(sfx);
//   auto decoded = vx::audio::decode_wav(*wav_bytes);
// ============================================================================
export module vx.audio:clip;

import std;
import vx.core;

export namespace vx::audio {

// 强类型音频片段句柄标签
struct AudioClipTag {};
using AudioClipHandle = Handle<AudioClipTag>;

// 交错布局归一化 float32 PCM 音频片段（范围通常在 [-1, 1]）
struct AudioClip {
    u32 sample_rate{48000};
    u32 channels{1};
    std::vector<f32> samples{};

    // 返回总采样帧数（每个声道计为 1 帧）
    usize frame_count() const noexcept {
        return channels > 0 ? (samples.size() / channels) : 0;
    }

    // 返回时长（秒）
    f64 duration_seconds() const noexcept {
        return sample_rate > 0
                   ? (static_cast<f64>(frame_count()) / static_cast<f64>(sample_rate))
                   : 0.0;
    }

    // 判断采样率、声道数（1 或 2）与样本长度是否合法
    bool is_valid() const noexcept {
        return sample_rate > 0 && (channels == 1 || channels == 2) &&
               !samples.empty() && (samples.size() % channels == 0);
    }
};

// 从 RIFF/WAVE 字节流解码音频片段（支持 PCM 8/16/24-bit 与 IEEE float 32-bit，1/2 声道）
Result<AudioClip> decode_wav(std::span<const byte> bytes);

// 将音频片段编码为标准 16-bit PCM RIFF/WAVE 字节流
Result<std::vector<byte>> encode_wav(const AudioClip& clip);

// 生成单声道正弦波测试音频
AudioClip make_sine_wave(
    f32 frequency_hz,
    f32 duration_sec,
    u32 sample_rate = 48000,
    f32 amplitude = 0.5f);

// 生成单声道方波音频
AudioClip make_square_wave(
    f32 frequency_hz,
    f32 duration_sec,
    u32 sample_rate = 48000,
    f32 amplitude = 0.35f);

// 生成确定性碰撞冲击音效（频移低频正弦 + 衰减噪声爆发）
AudioClip make_impact_sfx(
    f32 duration_sec = 0.16f,
    u32 sample_rate = 48000,
    f32 base_freq_hz = 160.0f);

} // namespace vx::audio
