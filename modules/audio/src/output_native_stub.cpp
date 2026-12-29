module vx.audio;

import std;
import vx.core;

namespace vx::audio::detail {

bool has_native_backend_impl() noexcept {
    return false;
}

Result<std::unique_ptr<IAudioOutput>> create_native_output(
    SoftwareMixer& /*mixer*/,
    const AudioConfig& /*config*/) {
    return err(
        ErrorCode::Unsupported,
        "当前平台未内置原生音频输出后端，请启用 miniaudio 或使用 Null 后端");
}

} // namespace vx::audio::detail
