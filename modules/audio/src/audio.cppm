// ============================================================================
// 模块：vx.audio（纯 C++23 空间音频与可插拔输出后端）
// 功能：提供与 SDL3 完全解耦的跨平台音频能力，包括内存音频片段、纯 C++23 WAV
//       编解码器、程序化波形/碰撞音效合成、线程安全多总线软混音器（Master/SFX/Music
//       总线、3D 距离衰减与等功率立体声声像、tanh 软限幅）以及可插拔输出后端
//       （Null / miniaudio / Windows WinMM）。
// 子分区：
//   :clip   — AudioClip、AudioClipHandle、WAV 编解码与程序化音效生成
//   :mixer  — AudioBus、VoiceHandle、AudioListenerState 与线程安全 SoftwareMixer
//   :engine — AudioBackend、AudioConfig、IAudioOutput 与 AudioEngine 主门面
// 依赖：vx.core, vx.containers, vx.math, vx.io
// 用法：
//   import vx.audio;
//   vx::audio::AudioEngine audio;
//   audio.initialize({.backend = vx::audio::AudioBackend::Null});
//   auto clip = audio.register_clip("impact", vx::audio::make_impact_sfx());
//   auto voice = audio.play(clip, {.spatial = true, .position = {2.0f, 0.0f, -1.0f}});
//   auto pcm = audio.render_offline_frames(512);
// ============================================================================
export module vx.audio;

export import :clip;
export import :mixer;
export import :engine;
