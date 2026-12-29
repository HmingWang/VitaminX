module;

// 严格将 Windows WinMM 头文件隔离在后端实现单元的全局模块片段内
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>

module vx.audio;

import std;
import vx.core;
import vx.math;

namespace vx::audio::detail {

namespace {

// Windows 原生零依赖 WinMM 输出后端
// 使用 CALLBACK_EVENT + 独立后台线程填充 4 块 16-bit PCM 缓冲，避免回调死锁
class WinMmAudioOutput final : public IAudioOutput {
public:
    WinMmAudioOutput(SoftwareMixer& mixer, const AudioConfig& config)
        : mixer_(mixer),
          sample_rate_(config.sample_rate > 0 ? config.sample_rate : 48000u),
          channels_((config.channels == 1 || config.channels == 2) ? config.channels : 2u),
          buffer_frames_(config.buffer_frames > 0 ? config.buffer_frames : 512u) {}

    ~WinMmAudioOutput() override { stop(); }

    AudioBackend backend() const noexcept override { return AudioBackend::Native; }
    std::string_view device_name() const noexcept override { return "Windows WinMM Output"; }
    u32 sample_rate() const noexcept override { return sample_rate_; }
    u32 channels() const noexcept override { return channels_; }

    Status start() override {
        if (running_.load(std::memory_order_acquire)) {
            return ok();
        }

        event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!event_) {
            return err(ErrorCode::InternalError, "WinMM 创建事件句柄失败");
        }

        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = static_cast<WORD>(channels_);
        wfx.nSamplesPerSec = static_cast<DWORD>(sample_rate_);
        wfx.wBitsPerSample = 16;
        wfx.nBlockAlign = static_cast<WORD>(wfx.nChannels * (wfx.wBitsPerSample / 8));
        wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

        const MMRESULT open_res = waveOutOpen(
            &wave_out_,
            WAVE_MAPPER,
            &wfx,
            reinterpret_cast<DWORD_PTR>(event_),
            0,
            CALLBACK_EVENT);
        if (open_res != MMSYSERR_NOERROR) {
            CloseHandle(event_);
            event_ = nullptr;
            return err(ErrorCode::InternalError, "WinMM 打开默认音频输出设备失败");
        }

        const usize samples_per_buf = static_cast<usize>(buffer_frames_) * static_cast<usize>(channels_);
        float_scratch_.assign(samples_per_buf, 0.0f);

        for (usize i = 0; i < kBufferCount; ++i) {
            pcm_buffers_[i].assign(samples_per_buf, 0);
            headers_[i] = WAVEHDR{};
            headers_[i].lpData = reinterpret_cast<LPSTR>(pcm_buffers_[i].data());
            headers_[i].dwBufferLength = static_cast<DWORD>(samples_per_buf * sizeof(i16));
            headers_[i].dwFlags = 0;
            if (waveOutPrepareHeader(wave_out_, &headers_[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                cleanup_device();
                return err(ErrorCode::InternalError, "WinMM 准备音频缓冲头失败");
            }
            // 先预填静音并投递，驱动事件循环
            (void)waveOutWrite(wave_out_, &headers_[i], sizeof(WAVEHDR));
        }

        stop_requested_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);
        worker_ = std::thread(&WinMmAudioOutput::worker_loop, this);
        return ok();
    }

    void stop() override {
        if (!wave_out_ && !event_ && !worker_.joinable()) {
            running_.store(false, std::memory_order_release);
            return;
        }
        stop_requested_.store(true, std::memory_order_release);
        if (event_) {
            SetEvent(event_);
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        cleanup_device();
        running_.store(false, std::memory_order_release);
    }

    bool is_running() const noexcept override {
        return running_.load(std::memory_order_acquire);
    }

private:
    static constexpr usize kBufferCount = 4;

    void fill_and_submit(usize idx) {
        mixer_.mix_interleaved_f32(float_scratch_, sample_rate_, channels_);
        auto& dst = pcm_buffers_[idx];
        for (usize s = 0; s < dst.size(); ++s) {
            const f32 clamped = math::clamp(float_scratch_[s], -1.0f, 1.0f);
            dst[s] = static_cast<i16>(math::clamp(static_cast<i32>(std::lround(clamped * 32767.0f)), -32768, 32767));
        }
        (void)waveOutWrite(wave_out_, &headers_[idx], sizeof(WAVEHDR));
    }

    void worker_loop() {
        while (!stop_requested_.load(std::memory_order_acquire)) {
            WaitForSingleObject(event_, 50);
            if (stop_requested_.load(std::memory_order_acquire)) {
                break;
            }
            for (usize i = 0; i < kBufferCount; ++i) {
                if ((headers_[i].dwFlags & WHDR_DONE) != 0) {
                    fill_and_submit(i);
                }
            }
        }
    }

    void cleanup_device() {
        if (wave_out_) {
            (void)waveOutReset(wave_out_);
            for (usize i = 0; i < kBufferCount; ++i) {
                if ((headers_[i].dwFlags & WHDR_PREPARED) != 0) {
                    (void)waveOutUnprepareHeader(wave_out_, &headers_[i], sizeof(WAVEHDR));
                }
                headers_[i] = WAVEHDR{};
            }
            (void)waveOutClose(wave_out_);
            wave_out_ = nullptr;
        }
        if (event_) {
            CloseHandle(event_);
            event_ = nullptr;
        }
    }

    SoftwareMixer& mixer_;
    u32 sample_rate_{48000};
    u32 channels_{2};
    u32 buffer_frames_{512};
    HWAVEOUT wave_out_{nullptr};
    HANDLE event_{nullptr};
    std::array<WAVEHDR, kBufferCount> headers_{};
    std::array<std::vector<i16>, kBufferCount> pcm_buffers_{};
    std::vector<f32> float_scratch_{};
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> running_{false};
    std::thread worker_{};
};

} // namespace

bool has_native_backend_impl() noexcept {
    return true;
}

Result<std::unique_ptr<IAudioOutput>> create_native_output(
    SoftwareMixer& mixer,
    const AudioConfig& config) {
    return std::make_unique<WinMmAudioOutput>(mixer, config);
}

} // namespace vx::audio::detail
