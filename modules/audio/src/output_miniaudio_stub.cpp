module vx.audio;

import std;
import vx.core;

namespace vx::audio::detail {

bool has_miniaudio_backend_impl() noexcept {
    return false;
}

Result<std::unique_ptr<IAudioOutput>> create_miniaudio_output(
    SoftwareMixer& /*mixer*/,
    const AudioConfig& /*config*/) {
    return err(
        ErrorCode::Unsupported,
        "当前构建未启用 miniaudio 后端（将 miniaudio.h 放入 third_party/miniaudio/ 即可启用）");
}

} // namespace vx::audio::detail
