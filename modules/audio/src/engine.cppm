// ============================================================================
// 模块分区：vx.audio:engine（音频引擎门面与可插拔输出后端）
// 功能：抽象 IAudioOutput 输出设备接口与 AudioEngine 高层门面，统一托管
//       SoftwareMixer、命名片段缓存、VFS WAV 加载及离线混音渲染；通过非导出的
//       内部桥接函数隔离可选 miniaudio 与平台原生后端（Windows WinMM）。
// 核心接口：
//   AudioBackend（Auto/Null/Miniaudio/Native）, to_string()
//   has_miniaudio_backend(), has_native_backend()
//   AudioConfig, IAudioOutput, AudioEngine
// 依赖：vx.core, vx.io, vx.math, :clip, :mixer
// 用法：
//   import vx.audio;
//   vx::audio::AudioEngine engine;
//   engine.initialize({.backend = vx::audio::AudioBackend::Auto});
//   auto clip = engine.register_clip("beep", vx::audio::make_sine_wave(440.0f, 0.2f));
//   engine.play(clip);
// ============================================================================
export module vx.audio:engine;

import std;
import vx.core;
import vx.math;
import vx.io;
import :clip;
import :mixer;

export namespace vx::audio {

// 音频输出后端类型
enum class AudioBackend : u8 {
    Auto = 0,
    Null,
    Miniaudio,
    Native,
};

// 将后端枚举转换为可读名称
constexpr std::string_view to_string(AudioBackend backend) noexcept {
    switch (backend) {
    case AudioBackend::Auto: return "Auto";
    case AudioBackend::Null: return "Null";
    case AudioBackend::Miniaudio: return "Miniaudio";
    case AudioBackend::Native: return "Native";
    }
    return "Unknown";
}

// 音频引擎启动配置
struct AudioConfig {
    AudioBackend backend{AudioBackend::Auto};
    u32 sample_rate{48000};
    u32 channels{2};
    u32 buffer_frames{512};
};

// 薄音频输出设备抽象接口
class IAudioOutput {
public:
    virtual ~IAudioOutput() = default;

    virtual AudioBackend backend() const noexcept = 0;
    virtual std::string_view device_name() const noexcept = 0;
    virtual u32 sample_rate() const noexcept = 0;
    virtual u32 channels() const noexcept = 0;
    virtual Status start() = 0;
    virtual void stop() = 0;
    virtual bool is_running() const noexcept = 0;
};

} // namespace vx::audio

namespace vx::audio::detail {

// 模块内部后端桥接函数，由对应实现单元或桩文件二选一提供
bool has_miniaudio_backend_impl() noexcept;
Result<std::unique_ptr<IAudioOutput>> create_miniaudio_output(
    SoftwareMixer& mixer,
    const AudioConfig& config);

bool has_native_backend_impl() noexcept;
Result<std::unique_ptr<IAudioOutput>> create_native_output(
    SoftwareMixer& mixer,
    const AudioConfig& config);

} // namespace vx::audio::detail

export namespace vx::audio {

// 查询当前构建是否启用了 miniaudio 跨平台后端
bool has_miniaudio_backend() noexcept;

// 查询当前构建是否启用了平台原生音频后端（如 Windows WinMM）
bool has_native_backend() noexcept;

// 音频引擎主门面：托管混音器、输出后端与命名音频资产缓存
class AudioEngine : public NonMovable {
public:
    AudioEngine() = default;
    ~AudioEngine();

    Status initialize(const AudioConfig& config = {});
    void shutdown();

    bool is_initialized() const noexcept { return initialized_; }
    AudioBackend active_backend() const noexcept;
    std::string_view device_name() const noexcept;
    u32 sample_rate() const noexcept { return sample_rate_; }
    u32 channels() const noexcept { return channels_; }

    SoftwareMixer& mixer() noexcept { return mixer_; }
    const SoftwareMixer& mixer() const noexcept { return mixer_; }

    // 命名片段注册与查询（同名直接复用）
    AudioClipHandle register_clip(std::string_view name, AudioClip clip);
    AudioClipHandle find_clip(std::string_view name) const;

    // 通过 VFS 加载并缓存 WAV 音频文件
    Result<AudioClipHandle> load_wav(
        const io::VirtualFileSystem& vfs,
        std::string_view virtual_path);

    // 常用混音与音色快捷转发
    VoiceHandle play(AudioClipHandle clip, const PlayParams& params = {});
    bool stop(VoiceHandle voice);
    void stop_all();
    bool is_playing(VoiceHandle voice) const;
    bool set_voice_position(VoiceHandle voice, math::Vec3 position);
    bool set_voice_volume(VoiceHandle voice, f32 volume);
    void set_bus_volume(AudioBus bus, f32 volume);
    void set_bus_muted(AudioBus bus, bool muted);
    void set_listener(const AudioListenerState& listener);
    MixerStats stats() const;

    // 离线渲染指定帧数的交错 float32 PCM（用于 Null 后端/无头测试与校验）
    std::vector<f32> render_offline_frames(u32 frame_count);

private:
    SoftwareMixer mixer_{};
    std::unique_ptr<IAudioOutput> output_{};
    std::unordered_map<std::string, AudioClipHandle> named_clips_{};
    u32 sample_rate_{48000};
    u32 channels_{2};
    bool initialized_{false};
};

} // namespace vx::audio
