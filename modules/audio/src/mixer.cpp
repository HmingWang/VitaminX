module vx.audio;

import std;
import vx.core;
import vx.containers;
import vx.math;

namespace vx::audio {

namespace {

usize bus_index(AudioBus bus) noexcept {
    const usize idx = static_cast<usize>(bus);
    return idx < static_cast<usize>(AudioBus::Count) ? idx : static_cast<usize>(AudioBus::Sfx);
}

std::pair<f32, f32> sample_clip_stereo(const AudioClip& clip, f64 frame_pos) noexcept {
    const usize frames = clip.frame_count();
    if (frames == 0) {
        return {0.0f, 0.0f};
    }

    const f64 clamped_pos = std::clamp(frame_pos, 0.0, static_cast<f64>(frames - 1));
    const usize i0 = static_cast<usize>(clamped_pos);
    const usize i1 = std::min(i0 + 1, frames - 1);
    const f32 frac = static_cast<f32>(clamped_pos - static_cast<f64>(i0));

    if (clip.channels == 1) {
        const f32 s = math::lerp(clip.samples[i0], clip.samples[i1], frac);
        return {s, s};
    }

    const f32 l = math::lerp(clip.samples[i0 * 2], clip.samples[i1 * 2], frac);
    const f32 r = math::lerp(clip.samples[i0 * 2 + 1], clip.samples[i1 * 2 + 1], frac);
    return {l, r};
}

} // namespace

AudioClipHandle SoftwareMixer::add_clip(std::shared_ptr<const AudioClip> clip) {
    if (!clip || !clip->is_valid()) {
        return AudioClipHandle::invalid();
    }
    std::lock_guard lock(mutex_);
    return clips_.insert(std::move(clip));
}

bool SoftwareMixer::remove_clip(AudioClipHandle handle) {
    std::lock_guard lock(mutex_);
    return clips_.erase(handle);
}

bool SoftwareMixer::has_clip(AudioClipHandle handle) const {
    std::lock_guard lock(mutex_);
    return clips_.contains(handle);
}

VoiceHandle SoftwareMixer::play(AudioClipHandle clip_handle, const PlayParams& params) {
    std::lock_guard lock(mutex_);
    auto* clip_ptr = clips_.get(clip_handle);
    if (!clip_ptr || !(*clip_ptr) || !(*clip_ptr)->is_valid()) {
        return VoiceHandle::invalid();
    }

    Voice v{};
    v.clip = *clip_ptr;
    v.bus = params.bus == AudioBus::Count ? AudioBus::Sfx : params.bus;
    v.frame_cursor = 0.0;
    v.volume = std::max(0.0f, params.volume);
    v.pitch = math::clamp(params.pitch, 0.125f, 4.0f);
    v.looping = params.looping;
    v.spatial = params.spatial;
    v.paused = false;
    v.position = params.position;
    v.min_distance = std::max(0.01f, params.min_distance);
    v.max_distance = std::max(v.min_distance + 0.01f, params.max_distance);
    return voices_.insert(std::move(v));
}

bool SoftwareMixer::stop(VoiceHandle voice) {
    std::lock_guard lock(mutex_);
    return voices_.erase(voice);
}

void SoftwareMixer::stop_all() {
    std::lock_guard lock(mutex_);
    voices_.clear();
}

bool SoftwareMixer::is_playing(VoiceHandle voice) const {
    std::lock_guard lock(mutex_);
    return voices_.contains(voice);
}

bool SoftwareMixer::set_voice_paused(VoiceHandle voice, bool paused) {
    std::lock_guard lock(mutex_);
    if (auto* v = voices_.get(voice)) {
        v->paused = paused;
        return true;
    }
    return false;
}

bool SoftwareMixer::set_voice_volume(VoiceHandle voice, f32 volume) {
    std::lock_guard lock(mutex_);
    if (auto* v = voices_.get(voice)) {
        v->volume = std::max(0.0f, volume);
        return true;
    }
    return false;
}

bool SoftwareMixer::set_voice_position(VoiceHandle voice, math::Vec3 position) {
    std::lock_guard lock(mutex_);
    if (auto* v = voices_.get(voice)) {
        v->position = position;
        return true;
    }
    return false;
}

void SoftwareMixer::set_bus_volume(AudioBus bus, f32 volume) {
    std::lock_guard lock(mutex_);
    bus_volumes_[bus_index(bus)] = math::clamp(volume, 0.0f, 4.0f);
}

f32 SoftwareMixer::bus_volume(AudioBus bus) const {
    std::lock_guard lock(mutex_);
    return bus_volumes_[bus_index(bus)];
}

void SoftwareMixer::set_bus_muted(AudioBus bus, bool muted) {
    std::lock_guard lock(mutex_);
    bus_muted_[bus_index(bus)] = muted;
}

bool SoftwareMixer::is_bus_muted(AudioBus bus) const {
    std::lock_guard lock(mutex_);
    return bus_muted_[bus_index(bus)];
}

void SoftwareMixer::set_listener(const AudioListenerState& listener) {
    std::lock_guard lock(mutex_);
    listener_ = listener;
}

AudioListenerState SoftwareMixer::listener() const {
    std::lock_guard lock(mutex_);
    return listener_;
}

MixerStats SoftwareMixer::stats() const {
    std::lock_guard lock(mutex_);
    return MixerStats{
        .clip_count = clips_.size(),
        .active_voices = voices_.size(),
        .mixed_frames = mixed_frames_,
    };
}

void SoftwareMixer::clear() {
    std::lock_guard lock(mutex_);
    voices_.clear();
    clips_.clear();
    mixed_frames_ = 0;
}

void SoftwareMixer::mix_interleaved_f32(
    std::span<f32> out_interleaved,
    u32 output_sample_rate,
    u32 output_channels) {
    std::fill(out_interleaved.begin(), out_interleaved.end(), 0.0f);
    if (output_sample_rate == 0 || output_channels == 0 || out_interleaved.empty()) {
        return;
    }

    const usize out_frames = out_interleaved.size() / output_channels;
    if (out_frames == 0) {
        return;
    }

    std::lock_guard lock(mutex_);
    mixed_frames_ += static_cast<u64>(out_frames);

    const bool master_silent = bus_muted_[bus_index(AudioBus::Master)] ||
                               bus_volumes_[bus_index(AudioBus::Master)] <= 0.0f;
    const f32 master_gain = master_silent ? 0.0f : bus_volumes_[bus_index(AudioBus::Master)];

    // 构建听者右手正交基
    const math::Vec3 fwd = math::normalize_safe(listener_.forward, math::Vec3::forward());
    const math::Vec3 up = math::normalize_safe(listener_.up, math::Vec3::up());
    const math::Vec3 right = math::normalize_safe(math::cross(fwd, up), math::Vec3::right());

    std::vector<VoiceHandle> finished;

    voices_.for_each([&](VoiceHandle handle, Voice& voice) {
        if (voice.paused || !voice.clip || !voice.clip->is_valid()) {
            return;
        }

        const usize total_frames = voice.clip->frame_count();
        const f64 step = (static_cast<f64>(voice.clip->sample_rate) /
                          static_cast<f64>(output_sample_rate)) *
                         static_cast<f64>(voice.pitch);

        const usize b_idx = bus_index(voice.bus);
        const f32 bus_gain = (voice.bus == AudioBus::Master)
                                 ? 1.0f
                                 : (bus_muted_[b_idx] ? 0.0f : bus_volumes_[b_idx]);
        f32 base_gain = master_gain * bus_gain * voice.volume;
        f32 gain_l = base_gain;
        f32 gain_r = base_gain;

        if (voice.spatial) {
            const math::Vec3 to_src = voice.position - listener_.position;
            const f32 dist = math::length(to_src);

            f32 attenuation = 1.0f;
            if (dist >= voice.max_distance) {
                attenuation = 0.0f;
            } else if (dist > voice.min_distance) {
                const f32 t = (dist - voice.min_distance) /
                              std::max(0.001f, voice.max_distance - voice.min_distance);
                attenuation = (1.0f - t) * (1.0f - t);
            }

            f32 pan = 0.0f;
            if (dist > math::kEpsilon) {
                const math::Vec3 dir = to_src / dist;
                pan = math::clamp(math::dot(dir, right), -1.0f, 1.0f);
            }

            // 等功率声像（pan = -1 全左，0 居中，+1 全右）
            const f32 angle = (pan + 1.0f) * (math::kPi * 0.25f);
            const f32 sp_gain = base_gain * attenuation;
            gain_l = sp_gain * std::cos(angle);
            gain_r = sp_gain * std::sin(angle);
        }

        const bool audible = (gain_l > 0.0f || gain_r > 0.0f);
        for (usize f = 0; f < out_frames; ++f) {
            if (voice.frame_cursor >= static_cast<f64>(total_frames)) {
                if (voice.looping) {
                    voice.frame_cursor = std::fmod(voice.frame_cursor, static_cast<f64>(total_frames));
                } else {
                    finished.push_back(handle);
                    break;
                }
            }

            if (audible) {
                const auto [sl, sr] = sample_clip_stereo(*voice.clip, voice.frame_cursor);
                if (output_channels == 1) {
                    const f32 mono = 0.5f * (sl * gain_l + sr * gain_r);
                    out_interleaved[f] += mono;
                } else {
                    out_interleaved[f * output_channels] += sl * gain_l;
                    out_interleaved[f * output_channels + 1] += sr * gain_r;
                }
            }

            voice.frame_cursor += step;
        }
    });

    for (VoiceHandle h : finished) {
        (void)voices_.erase(h);
    }

    // 输出端施加 tanh 软限幅，避免多音色叠加削波爆音
    for (f32& s : out_interleaved) {
        s = std::tanh(s);
    }
}

} // namespace vx::audio
