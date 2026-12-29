module;

// 严格将第三方 miniaudio 单头文件隔离在实现单元的全局模块片段内
#if defined(_MSC_VER)
#pragma warning(push, 0)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif

#if defined(_WIN32) && !defined(NOMINMAX)
#define NOMINMAX
#endif
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_GENERATION
#include <miniaudio.h>

#if defined(_MSC_VER)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif

module vx.audio;

import std;
import vx.core;

namespace vx::audio::detail {

namespace {

class MiniaudioOutput final : public IAudioOutput {
public:
    MiniaudioOutput(SoftwareMixer& mixer, const AudioConfig& config)
        : mixer_(mixer),
          sample_rate_(config.sample_rate > 0 ? config.sample_rate : 48000u),
          channels_((config.channels == 1 || config.channels == 2) ? config.channels : 2u),
          buffer_frames_(config.buffer_frames > 0 ? config.buffer_frames : 512u) {}

    ~MiniaudioOutput() override { stop(); }

    AudioBackend backend() const noexcept override { return AudioBackend::Miniaudio; }
    std::string_view device_name() const noexcept override { return "miniaudio Default Playback"; }
    u32 sample_rate() const noexcept override { return sample_rate_; }
    u32 channels() const noexcept override { return channels_; }

    Status start() override {
        if (running_) {
            return ok();
        }
        ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
        cfg.playback.format = ma_format_f32;
        cfg.playback.channels = channels_;
        cfg.sampleRate = sample_rate_;
        cfg.periodSizeInFrames = buffer_frames_;
        cfg.dataCallback = &MiniaudioOutput::data_callback;
        cfg.pUserData = this;

        if (ma_device_init(nullptr, &cfg, &device_) != MA_SUCCESS) {
            return err(ErrorCode::InternalError, "miniaudio 初始化音频播放设备失败");
        }
        initialized_ = true;

        if (ma_device_start(&device_) != MA_SUCCESS) {
            ma_device_uninit(&device_);
            initialized_ = false;
            return err(ErrorCode::InternalError, "miniaudio 启动音频播放设备失败");
        }
        running_ = true;
        return ok();
    }

    void stop() override {
        if (initialized_) {
            ma_device_uninit(&device_);
            initialized_ = false;
        }
        running_ = false;
    }

    bool is_running() const noexcept override { return running_; }

private:
    static void data_callback(
        ma_device* device,
        void* output,
        const void* /*input*/,
        ma_uint32 frame_count) {
        auto* self = static_cast<MiniaudioOutput*>(device->pUserData);
        if (!self || !output || frame_count == 0) {
            return;
        }
        auto* out_f32 = static_cast<f32*>(output);
        const usize count = static_cast<usize>(frame_count) * static_cast<usize>(self->channels_);
        self->mixer_.mix_interleaved_f32(
            std::span<f32>{out_f32, count}, self->sample_rate_, self->channels_);
    }

    SoftwareMixer& mixer_;
    u32 sample_rate_{48000};
    u32 channels_{2};
    u32 buffer_frames_{512};
    ma_device device_{};
    bool initialized_{false};
    bool running_{false};
};

} // namespace

bool has_miniaudio_backend_impl() noexcept {
    return true;
}

Result<std::unique_ptr<IAudioOutput>> create_miniaudio_output(
    SoftwareMixer& mixer,
    const AudioConfig& config) {
    return std::make_unique<MiniaudioOutput>(mixer, config);
}

} // namespace vx::audio::detail
