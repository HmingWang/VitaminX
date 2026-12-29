// ============================================================================
// 模块分区：vx.audio:mixer（多总线软混音器与 3D 空间化）
// 功能：提供线程安全的软件混音器，支持 Master/SFX/Music 三总线增益与静音、
//       基于 SlotMap 的代际安全音色池、线性插值重采样、循环播放、暂停/恢复、
//       基于听者右向量的等功率 3D 立体声声像、距离平方衰减与 tanh 软限幅。
// 核心接口：
//   AudioBus, VoiceTag, VoiceHandle, AudioListenerState, PlayParams, MixerStats
//   SoftwareMixer（add_clip/play/stop/set_bus_*/set_listener/mix_interleaved_f32）
// 依赖：vx.core, vx.containers, vx.math, :clip
// 用法：
//   import vx.audio;
//   vx::audio::SoftwareMixer mixer;
//   auto clip = mixer.add_clip(std::make_shared<vx::audio::AudioClip>(vx::audio::make_sine_wave(440.0f, 0.5f)));
//   mixer.play(clip, {.spatial = true, .position = {4.0f, 0.0f, 0.0f}});
//   std::vector<vx::f32> out(512 * 2);
//   mixer.mix_interleaved_f32(out, 48000, 2);
// ============================================================================
export module vx.audio:mixer;

import std;
import vx.core;
import vx.containers;
import vx.math;
import :clip;

export namespace vx::audio {

// 混音总线类型
enum class AudioBus : u8 {
    Master = 0,
    Sfx = 1,
    Music = 2,
    Count = 3,
};

// 强类型活动音色句柄标签
struct VoiceTag {};
using VoiceHandle = Handle<VoiceTag>;

// 3D 听者状态（右手坐标系 Y-up，默认朝向 -Z）
struct AudioListenerState {
    math::Vec3 position{math::Vec3::zero()};
    math::Vec3 forward{0.0f, 0.0f, -1.0f};
    math::Vec3 up{0.0f, 1.0f, 0.0f};
};

// 音色播放参数
struct PlayParams {
    AudioBus bus{AudioBus::Sfx};
    f32 volume{1.0f};
    f32 pitch{1.0f};
    bool looping{false};
    bool spatial{false};
    math::Vec3 position{math::Vec3::zero()};
    f32 min_distance{1.0f};
    f32 max_distance{25.0f};
};

// 混音器运行统计快照
struct MixerStats {
    usize clip_count{0};
    usize active_voices{0};
    u64 mixed_frames{0};
};

// 线程安全多总线软件混音器
class SoftwareMixer : public NonMovable {
public:
    SoftwareMixer() = default;

    // 注册/移除/查询音频片段
    AudioClipHandle add_clip(std::shared_ptr<const AudioClip> clip);
    bool remove_clip(AudioClipHandle handle);
    bool has_clip(AudioClipHandle handle) const;

    // 播放与控制音色
    VoiceHandle play(AudioClipHandle clip, const PlayParams& params = {});
    bool stop(VoiceHandle voice);
    void stop_all();
    bool is_playing(VoiceHandle voice) const;
    bool set_voice_paused(VoiceHandle voice, bool paused);
    bool set_voice_volume(VoiceHandle voice, f32 volume);
    bool set_voice_position(VoiceHandle voice, math::Vec3 position);

    // 总线增益与静音控制
    void set_bus_volume(AudioBus bus, f32 volume);
    f32 bus_volume(AudioBus bus) const;
    void set_bus_muted(AudioBus bus, bool muted);
    bool is_bus_muted(AudioBus bus) const;

    // 3D 听者姿态
    void set_listener(const AudioListenerState& listener);
    AudioListenerState listener() const;

    // 运行统计与清空
    MixerStats stats() const;
    void clear();

    // 混音输出交错 float32 PCM（默认双声道立体声，自动施加 tanh 软限幅）
    void mix_interleaved_f32(
        std::span<f32> out_interleaved,
        u32 output_sample_rate,
        u32 output_channels = 2);

private:
    struct Voice {
        std::shared_ptr<const AudioClip> clip{};
        AudioBus bus{AudioBus::Sfx};
        f64 frame_cursor{0.0};
        f32 volume{1.0f};
        f32 pitch{1.0f};
        bool looping{false};
        bool spatial{false};
        bool paused{false};
        math::Vec3 position{math::Vec3::zero()};
        f32 min_distance{1.0f};
        f32 max_distance{25.0f};
    };

    static constexpr usize kBusCount = static_cast<usize>(AudioBus::Count);

    mutable std::mutex mutex_{};
    SlotMap<std::shared_ptr<const AudioClip>, AudioClipTag> clips_{};
    SlotMap<Voice, VoiceTag> voices_{};
    std::array<f32, kBusCount> bus_volumes_{1.0f, 1.0f, 1.0f};
    std::array<bool, kBusCount> bus_muted_{false, false, false};
    AudioListenerState listener_{};
    u64 mixed_frames_{0};
};

} // namespace vx::audio
