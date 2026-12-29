import std;
import vx.core;
import vx.math;
import vx.io;
import vx.audio;
import vx.test;

namespace {

using namespace vx;

std::pair<f64, f64> compute_stereo_rms(std::span<const f32> interleaved) {
    const usize frames = interleaved.size() / 2;
    if (frames == 0) {
        return {0.0, 0.0};
    }
    f64 sum_l = 0.0;
    f64 sum_r = 0.0;
    for (usize i = 0; i < frames; ++i) {
        const f64 l = interleaved[i * 2];
        const f64 r = interleaved[i * 2 + 1];
        sum_l += l * l;
        sum_r += r * r;
    }
    return {std::sqrt(sum_l / static_cast<f64>(frames)),
            std::sqrt(sum_r / static_cast<f64>(frames))};
}

const test::TestRegistrar kMixerBusAndLifecycle{"audio", "mixer_bus_mute_loop_pause_and_finish", [] {
    audio::SoftwareMixer mixer;
    auto short_clip = mixer.add_clip(
        std::make_shared<audio::AudioClip>(audio::make_sine_wave(440.0f, 0.01f, 48000, 0.5f)));
    test::expect_true(short_clip.is_valid());

    // 1) 非循环短音色播完后自动销毁
    auto v_once = mixer.play(short_clip, {.bus = audio::AudioBus::Sfx, .looping = false});
    test::expect_true(mixer.is_playing(v_once));
    std::vector<f32> buf(256 * 2);
    mixer.mix_interleaved_f32(buf, 48000, 2);
    const auto [rms_l1, rms_r1] = compute_stereo_rms(buf);
    test::expect_true(rms_l1 > 0.1 && rms_r1 > 0.1);
    mixer.mix_interleaved_f32(buf, 48000, 2);
    test::expect_true(!mixer.is_playing(v_once));

    // 2) 循环音色持续播放且支持暂停/静音
    auto v_loop = mixer.play(short_clip, {.bus = audio::AudioBus::Music, .looping = true});
    test::expect_true(mixer.is_playing(v_loop));
    test::expect_true(mixer.set_voice_paused(v_loop, true));
    mixer.mix_interleaved_f32(buf, 48000, 2);
    test::expect_near(compute_stereo_rms(buf).first, 0.0, 1e-6);

    test::expect_true(mixer.set_voice_paused(v_loop, false));
    mixer.set_bus_muted(audio::AudioBus::Music, true);
    mixer.mix_interleaved_f32(buf, 48000, 2);
    test::expect_near(compute_stereo_rms(buf).first, 0.0, 1e-6);

    mixer.set_bus_muted(audio::AudioBus::Music, false);
    mixer.set_bus_volume(audio::AudioBus::Music, 0.5f);
    mixer.mix_interleaved_f32(buf, 48000, 2);
    const f64 rms_half = compute_stereo_rms(buf).first;
    test::expect_true(rms_half > 0.05 && rms_half < rms_l1);
    test::expect_true(mixer.is_playing(v_loop));
}};

const test::TestRegistrar kMixerSpatialAttenuationAndPan{"audio", "mixer_3d_distance_and_stereo_pan", [] {
    audio::SoftwareMixer mixer;
    mixer.set_listener({
        .position = math::Vec3::zero(),
        .forward = {0.0f, 0.0f, -1.0f},
        .up = {0.0f, 1.0f, 0.0f},
    });
    auto tone = mixer.add_clip(
        std::make_shared<audio::AudioClip>(audio::make_sine_wave(440.0f, 0.1f, 48000, 0.5f)));

    auto measure_pos = [&](math::Vec3 pos) {
        mixer.stop_all();
        (void)mixer.play(tone, {
            .spatial = true,
            .position = pos,
            .min_distance = 1.0f,
            .max_distance = 10.0f,
        });
        std::vector<f32> out(512 * 2);
        mixer.mix_interleaved_f32(out, 48000, 2);
        return compute_stereo_rms(out);
    };

    // 距离衰减：近 > 远 > 超出 max_distance 为静音
    const auto near_rms = measure_pos({0.0f, 0.0f, -1.0f});
    const auto far_rms = measure_pos({0.0f, 0.0f, -6.0f});
    const auto out_rms = measure_pos({0.0f, 0.0f, -12.0f});
    test::expect_true(near_rms.first > far_rms.first);
    test::expect_near(near_rms.first, near_rms.second, 1e-4); // 正前方左右对称
    test::expect_near(out_rms.first, 0.0, 1e-6);
    test::expect_near(out_rms.second, 0.0, 1e-6);

    // 立体声声像：右侧声源右声道显著更响，左侧声源左声道显著更响
    const auto right_rms = measure_pos({4.0f, 0.0f, 0.0f});
    test::expect_true(right_rms.second > right_rms.first * 5.0);

    const auto left_rms = measure_pos({-4.0f, 0.0f, 0.0f});
    test::expect_true(left_rms.first > left_rms.second * 5.0);
}};

const test::TestRegistrar kAudioEngineNullAndVfs{"audio", "engine_null_backend_vfs_wav_and_offline_render", [] {
    io::VirtualFileSystem vfs;
    auto mem = std::make_shared<io::MemoryMount>();
    test::expect_ok(vfs.mount("/audio", mem));

    const auto src_clip = audio::make_sine_wave(523.25f, 0.1f, 48000, 0.5f);
    auto wav_bytes = audio::encode_wav(src_clip);
    test::expect_ok(wav_bytes);
    test::expect_ok(vfs.write_bytes("/audio/chime.wav", *wav_bytes));

    audio::AudioEngine engine;
    test::expect_true(audio::has_miniaudio_backend());
    test::expect_ok(engine.initialize({
        .backend = audio::AudioBackend::Null,
        .sample_rate = 48000,
        .channels = 2,
    }));
    test::expect_true(engine.is_initialized());
    test::expect_eq(engine.active_backend(), audio::AudioBackend::Null);

    auto loaded = engine.load_wav(vfs, "/audio/chime.wav");
    test::expect_ok(loaded);
    auto cached = engine.load_wav(vfs, "/audio/chime.wav");
    test::expect_ok(cached);
    test::expect_eq(loaded->raw(), cached->raw());

    auto voice = engine.play(*loaded, {.volume = 0.8f});
    test::expect_true(engine.is_playing(voice));

    const auto pcm = engine.render_offline_frames(512);
    test::expect_eq(pcm.size(), 512u * 2u);
    const auto [l, r] = compute_stereo_rms(pcm);
    test::expect_true(l > 0.1 && r > 0.1);
    test::expect_eq(engine.stats().mixed_frames, 512u);

    engine.shutdown();
    test::expect_true(!engine.is_initialized());
}};

} // namespace
