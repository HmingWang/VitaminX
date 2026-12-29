module vx.audio;

import std;
import vx.core;
import vx.math;
import vx.io;

namespace vx::audio {

namespace {

// 无硬件依赖的离线空音频输出后端（CI、无头模式与单元测试默认使用）
class NullAudioOutput final : public IAudioOutput {
public:
    explicit NullAudioOutput(const AudioConfig& config) noexcept
        : sample_rate_(config.sample_rate > 0 ? config.sample_rate : 48000u),
          channels_((config.channels == 1 || config.channels == 2) ? config.channels : 2u) {}

    AudioBackend backend() const noexcept override { return AudioBackend::Null; }
    std::string_view device_name() const noexcept override { return "Null Audio Output"; }
    u32 sample_rate() const noexcept override { return sample_rate_; }
    u32 channels() const noexcept override { return channels_; }

    Status start() override {
        running_ = true;
        return ok();
    }

    void stop() override { running_ = false; }
    bool is_running() const noexcept override { return running_; }

private:
    u32 sample_rate_{48000};
    u32 channels_{2};
    bool running_{false};
};

} // namespace

bool has_miniaudio_backend() noexcept {
    return detail::has_miniaudio_backend_impl();
}

bool has_native_backend() noexcept {
    return detail::has_native_backend_impl();
}

AudioEngine::~AudioEngine() {
    shutdown();
}

Status AudioEngine::initialize(const AudioConfig& config) {
    if (initialized_) {
        return ok();
    }

    AudioConfig normalized = config;
    if (normalized.sample_rate == 0) {
        normalized.sample_rate = 48000;
    }
    if (normalized.channels != 1 && normalized.channels != 2) {
        normalized.channels = 2;
    }
    if (normalized.buffer_frames == 0) {
        normalized.buffer_frames = 512;
    }

    sample_rate_ = normalized.sample_rate;
    channels_ = normalized.channels;

    std::unique_ptr<IAudioOutput> candidate{};
    if (normalized.backend == AudioBackend::Null) {
        candidate = std::make_unique<NullAudioOutput>(normalized);
    } else if (normalized.backend == AudioBackend::Miniaudio) {
        auto res = detail::create_miniaudio_output(mixer_, normalized);
        if (!res) {
            return std::unexpected(res.error());
        }
        candidate = std::move(*res);
    } else if (normalized.backend == AudioBackend::Native) {
        auto res = detail::create_native_output(mixer_, normalized);
        if (!res) {
            return std::unexpected(res.error());
        }
        candidate = std::move(*res);
    } else {
        // Auto 优先级：miniaudio -> 平台原生（Windows WinMM） -> Null
        if (has_miniaudio_backend()) {
            auto res = detail::create_miniaudio_output(mixer_, normalized);
            if (res) {
                candidate = std::move(*res);
            } else {
                log::warn("[Audio] miniaudio 后端初始化失败，尝试回退: {}", res.error().format());
            }
        }
        if (!candidate && has_native_backend()) {
            auto res = detail::create_native_output(mixer_, normalized);
            if (res) {
                candidate = std::move(*res);
            } else {
                log::warn("[Audio] 原生音频后端初始化失败，回退至 Null: {}", res.error().format());
            }
        }
        if (!candidate) {
            candidate = std::make_unique<NullAudioOutput>(normalized);
        }
    }

    if (auto st = candidate->start(); !st) {
        if (normalized.backend != AudioBackend::Auto) {
            return st;
        }
        log::warn("[Audio] 音频设备启动失败，回退至 Null 后端: {}", st.error().format());
        candidate = std::make_unique<NullAudioOutput>(normalized);
        if (auto null_st = candidate->start(); !null_st) {
            return null_st;
        }
    }

    sample_rate_ = candidate->sample_rate();
    channels_ = candidate->channels();
    output_ = std::move(candidate);
    initialized_ = true;
    return ok();
}

void AudioEngine::shutdown() {
    if (output_) {
        output_->stop();
        output_.reset();
    }
    named_clips_.clear();
    mixer_.clear();
    initialized_ = false;
}

AudioBackend AudioEngine::active_backend() const noexcept {
    return output_ ? output_->backend() : AudioBackend::Null;
}

std::string_view AudioEngine::device_name() const noexcept {
    return output_ ? output_->device_name() : std::string_view{"None"};
}

AudioClipHandle AudioEngine::register_clip(std::string_view name, AudioClip clip) {
    const std::string key{name};
    if (auto it = named_clips_.find(key); it != named_clips_.end()) {
        if (mixer_.has_clip(it->second)) {
            return it->second;
        }
    }
    auto handle = mixer_.add_clip(std::make_shared<AudioClip>(std::move(clip)));
    if (handle.is_valid()) {
        named_clips_[key] = handle;
    }
    return handle;
}

AudioClipHandle AudioEngine::find_clip(std::string_view name) const {
    if (auto it = named_clips_.find(std::string{name}); it != named_clips_.end()) {
        return mixer_.has_clip(it->second) ? it->second : AudioClipHandle::invalid();
    }
    return AudioClipHandle::invalid();
}

Result<AudioClipHandle> AudioEngine::load_wav(
    const io::VirtualFileSystem& vfs,
    std::string_view virtual_path) {
    if (auto existing = find_clip(virtual_path); existing.is_valid()) {
        return existing;
    }
    auto bytes_res = vfs.read_bytes(virtual_path);
    if (!bytes_res) {
        return std::unexpected(bytes_res.error());
    }
    auto clip_res = decode_wav(*bytes_res);
    if (!clip_res) {
        return std::unexpected(clip_res.error());
    }
    auto handle = register_clip(virtual_path, std::move(*clip_res));
    if (!handle.is_valid()) {
        return err(ErrorCode::InternalError, "无法注册 WAV 音频片段");
    }
    return handle;
}

VoiceHandle AudioEngine::play(AudioClipHandle clip, const PlayParams& params) {
    return mixer_.play(clip, params);
}

bool AudioEngine::stop(VoiceHandle voice) {
    return mixer_.stop(voice);
}

void AudioEngine::stop_all() {
    mixer_.stop_all();
}

bool AudioEngine::is_playing(VoiceHandle voice) const {
    return mixer_.is_playing(voice);
}

bool AudioEngine::set_voice_position(VoiceHandle voice, math::Vec3 position) {
    return mixer_.set_voice_position(voice, position);
}

bool AudioEngine::set_voice_volume(VoiceHandle voice, f32 volume) {
    return mixer_.set_voice_volume(voice, volume);
}

void AudioEngine::set_bus_volume(AudioBus bus, f32 volume) {
    mixer_.set_bus_volume(bus, volume);
}

void AudioEngine::set_bus_muted(AudioBus bus, bool muted) {
    mixer_.set_bus_muted(bus, muted);
}

void AudioEngine::set_listener(const AudioListenerState& listener) {
    mixer_.set_listener(listener);
}

MixerStats AudioEngine::stats() const {
    return mixer_.stats();
}

std::vector<f32> AudioEngine::render_offline_frames(u32 frame_count) {
    std::vector<f32> pcm(static_cast<usize>(frame_count) * static_cast<usize>(channels_), 0.0f);
    mixer_.mix_interleaved_f32(pcm, sample_rate_, channels_);
    return pcm;
}

} // namespace vx::audio
