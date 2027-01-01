module;

// 严格将 Dear ImGui 头文件隔离在模块实现单元的全局模块片段中
#include <imgui.h>
#include <imgui_internal.h>

module vx.ui;

import std;
import vx.core;
import vx.math;
import vx.platform;

namespace vx::ui {

namespace {

std::string find_system_cjk_font_path() {
    static constexpr std::array<std::string_view, 9> kCandidates = {
#if defined(_WIN32)
        "C:/Windows/Fonts/msyh.ttc",
        "C:/Windows/Fonts/msyh.ttf",
        "C:/Windows/Fonts/simhei.ttf",
        "C:/Windows/Fonts/simsun.ttc",
        "C:/Windows/Fonts/Deng.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "C:/Windows/Fonts/consola.ttf",
        "C:/Windows/Fonts/tahoma.ttf",
#elif defined(__APPLE__)
        "/System/Library/Fonts/PingFang.ttc",
        "/System/Library/Fonts/STHeiti Light.ttc",
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
        "/Library/Fonts/Arial Unicode.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
#else
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
#endif
    };

    std::error_code ec;
    for (const auto p : kCandidates) {
        if (std::filesystem::exists(p, ec) && !ec) {
            return std::string{p};
        }
        ec.clear();
    }
    return {};
}

ImGuiKey map_key_code(platform::KeyCode key) noexcept {
    using K = platform::KeyCode;
    switch (key) {
    case K::Escape: return ImGuiKey_Escape;
    case K::Enter: return ImGuiKey_Enter;
    case K::Space: return ImGuiKey_Space;
    case K::Tab: return ImGuiKey_Tab;
    case K::Backspace: return ImGuiKey_Backspace;
    case K::Left: return ImGuiKey_LeftArrow;
    case K::Right: return ImGuiKey_RightArrow;
    case K::Up: return ImGuiKey_UpArrow;
    case K::Down: return ImGuiKey_DownArrow;
    case K::A: return ImGuiKey_A;
    case K::B: return ImGuiKey_B;
    case K::C: return ImGuiKey_C;
    case K::D: return ImGuiKey_D;
    case K::E: return ImGuiKey_E;
    case K::F: return ImGuiKey_F;
    case K::G: return ImGuiKey_G;
    case K::H: return ImGuiKey_H;
    case K::I: return ImGuiKey_I;
    case K::J: return ImGuiKey_J;
    case K::K: return ImGuiKey_K;
    case K::L: return ImGuiKey_L;
    case K::M: return ImGuiKey_M;
    case K::N: return ImGuiKey_N;
    case K::O: return ImGuiKey_O;
    case K::P: return ImGuiKey_P;
    case K::Q: return ImGuiKey_Q;
    case K::R: return ImGuiKey_R;
    case K::S: return ImGuiKey_S;
    case K::T: return ImGuiKey_T;
    case K::U: return ImGuiKey_U;
    case K::V: return ImGuiKey_V;
    case K::W: return ImGuiKey_W;
    case K::X: return ImGuiKey_X;
    case K::Y: return ImGuiKey_Y;
    case K::Z: return ImGuiKey_Z;
    case K::Num0: return ImGuiKey_0;
    case K::Num1: return ImGuiKey_1;
    case K::Num2: return ImGuiKey_2;
    case K::Num3: return ImGuiKey_3;
    case K::Num4: return ImGuiKey_4;
    case K::Num5: return ImGuiKey_5;
    case K::Num6: return ImGuiKey_6;
    case K::Num7: return ImGuiKey_7;
    case K::Num8: return ImGuiKey_8;
    case K::Num9: return ImGuiKey_9;
    case K::F1: return ImGuiKey_F1;
    case K::F2: return ImGuiKey_F2;
    case K::F3: return ImGuiKey_F3;
    case K::F4: return ImGuiKey_F4;
    case K::F5: return ImGuiKey_F5;
    case K::F6: return ImGuiKey_F6;
    case K::F7: return ImGuiKey_F7;
    case K::F8: return ImGuiKey_F8;
    case K::F9: return ImGuiKey_F9;
    case K::F10: return ImGuiKey_F10;
    case K::F11: return ImGuiKey_F11;
    case K::F12: return ImGuiKey_F12;
    case K::LeftShift: return ImGuiKey_LeftShift;
    case K::RightShift: return ImGuiKey_RightShift;
    case K::LeftCtrl: return ImGuiKey_LeftCtrl;
    case K::RightCtrl: return ImGuiKey_RightCtrl;
    case K::LeftAlt: return ImGuiKey_LeftAlt;
    case K::RightAlt: return ImGuiKey_RightAlt;
    case K::Delete: return ImGuiKey_Delete;
    case K::Home: return ImGuiKey_Home;
    case K::End: return ImGuiKey_End;
    case K::PageUp: return ImGuiKey_PageUp;
    case K::PageDown: return ImGuiKey_PageDown;
    default: return ImGuiKey_None;
    }
}

void apply_modern_dark_theme(ImGuiStyle& style) {
    ImGui::StyleColorsDark(&style);

    style.WindowRounding = 8.0f;
    style.ChildRounding = 6.0f;
    style.FrameRounding = 5.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 5.0f;

    style.WindowBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.WindowPadding = ImVec2{10.0f, 10.0f};
    style.FramePadding = ImVec2{8.0f, 4.0f};
    style.ItemSpacing = ImVec2{8.0f, 6.0f};
    style.ItemInnerSpacing = ImVec2{6.0f, 4.0f};
    style.ScrollbarSize = 11.0f;
    style.GrabMinSize = 10.0f;

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text]                 = ImVec4{0.93f, 0.96f, 0.99f, 1.00f};
    c[ImGuiCol_TextDisabled]         = ImVec4{0.56f, 0.64f, 0.74f, 1.00f};
    c[ImGuiCol_WindowBg]             = ImVec4{0.09f, 0.12f, 0.17f, 0.92f};
    c[ImGuiCol_ChildBg]              = ImVec4{0.07f, 0.09f, 0.13f, 0.70f};
    c[ImGuiCol_PopupBg]              = ImVec4{0.09f, 0.12f, 0.18f, 0.96f};
    c[ImGuiCol_Border]               = ImVec4{0.28f, 0.37f, 0.51f, 0.50f};
    c[ImGuiCol_BorderShadow]         = ImVec4{0.00f, 0.00f, 0.00f, 0.00f};
    c[ImGuiCol_FrameBg]              = ImVec4{0.15f, 0.19f, 0.26f, 0.94f};
    c[ImGuiCol_FrameBgHovered]       = ImVec4{0.21f, 0.28f, 0.39f, 0.96f};
    c[ImGuiCol_FrameBgActive]        = ImVec4{0.20f, 0.42f, 0.66f, 1.00f};
    c[ImGuiCol_TitleBg]              = ImVec4{0.10f, 0.14f, 0.21f, 0.96f};
    c[ImGuiCol_TitleBgActive]        = ImVec4{0.14f, 0.21f, 0.32f, 0.98f};
    c[ImGuiCol_TitleBgCollapsed]     = ImVec4{0.09f, 0.12f, 0.18f, 0.80f};
    c[ImGuiCol_MenuBarBg]            = ImVec4{0.10f, 0.14f, 0.20f, 0.96f};
    c[ImGuiCol_ScrollbarBg]          = ImVec4{0.06f, 0.08f, 0.11f, 0.55f};
    c[ImGuiCol_ScrollbarGrab]        = ImVec4{0.26f, 0.34f, 0.46f, 0.85f};
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4{0.34f, 0.46f, 0.62f, 0.95f};
    c[ImGuiCol_ScrollbarGrabActive]  = ImVec4{0.26f, 0.66f, 0.98f, 1.00f};
    c[ImGuiCol_CheckMark]            = ImVec4{0.30f, 0.74f, 1.00f, 1.00f};
    c[ImGuiCol_SliderGrab]           = ImVec4{0.24f, 0.64f, 0.96f, 1.00f};
    c[ImGuiCol_SliderGrabActive]     = ImVec4{0.36f, 0.78f, 1.00f, 1.00f};
    c[ImGuiCol_Button]               = ImVec4{0.19f, 0.27f, 0.38f, 0.96f};
    c[ImGuiCol_ButtonHovered]        = ImVec4{0.23f, 0.52f, 0.80f, 0.98f};
    c[ImGuiCol_ButtonActive]         = ImVec4{0.18f, 0.46f, 0.76f, 1.00f};
    c[ImGuiCol_Header]               = ImVec4{0.16f, 0.23f, 0.33f, 0.90f};
    c[ImGuiCol_HeaderHovered]        = ImVec4{0.22f, 0.46f, 0.70f, 0.92f};
    c[ImGuiCol_HeaderActive]         = ImVec4{0.20f, 0.54f, 0.84f, 1.00f};
    c[ImGuiCol_Separator]            = ImVec4{0.30f, 0.39f, 0.52f, 0.42f};
    c[ImGuiCol_SeparatorHovered]     = ImVec4{0.30f, 0.68f, 0.98f, 0.80f};
    c[ImGuiCol_SeparatorActive]      = ImVec4{0.30f, 0.74f, 1.00f, 1.00f};
    c[ImGuiCol_ResizeGrip]           = ImVec4{0.26f, 0.56f, 0.86f, 0.30f};
    c[ImGuiCol_ResizeGripHovered]    = ImVec4{0.30f, 0.70f, 1.00f, 0.72f};
    c[ImGuiCol_ResizeGripActive]     = ImVec4{0.34f, 0.78f, 1.00f, 0.95f};
    c[ImGuiCol_Tab]                  = ImVec4{0.13f, 0.18f, 0.26f, 0.92f};
    c[ImGuiCol_TabHovered]           = ImVec4{0.24f, 0.54f, 0.82f, 0.95f};
    c[ImGuiCol_TabSelected]          = ImVec4{0.18f, 0.36f, 0.56f, 1.00f};
    c[ImGuiCol_PlotLines]            = ImVec4{0.30f, 0.74f, 1.00f, 1.00f};
    c[ImGuiCol_PlotLinesHovered]     = ImVec4{0.50f, 0.86f, 1.00f, 1.00f};
    c[ImGuiCol_PlotHistogram]        = ImVec4{0.24f, 0.82f, 0.56f, 1.00f};
    c[ImGuiCol_PlotHistogramHovered] = ImVec4{0.38f, 0.94f, 0.66f, 1.00f};
}

std::vector<byte> extract_rgba8_pixels(const ImTextureData* tex) {
    std::vector<byte> out;
    if (!tex || !tex->Pixels || tex->Width <= 0 || tex->Height <= 0) {
        return out;
    }
    const usize pixel_count = static_cast<usize>(tex->Width) * static_cast<usize>(tex->Height);
    out.resize(pixel_count * 4u);
    if (tex->Format == ImTextureFormat_RGBA32) {
        std::memcpy(out.data(), tex->Pixels, pixel_count * 4u);
    } else if (tex->Format == ImTextureFormat_Alpha8) {
        const auto* src = tex->Pixels;
        for (usize i = 0; i < pixel_count; ++i) {
            out[i * 4u + 0u] = byte{0xFF};
            out[i * 4u + 1u] = byte{0xFF};
            out[i * 4u + 2u] = byte{0xFF};
            out[i * 4u + 3u] = static_cast<byte>(src[i]);
        }
    }
    return out;
}

int std_string_resize_callback(ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* str = static_cast<std::string*>(data->UserData);
        str->resize(static_cast<usize>(data->BufTextLen));
        data->Buf = str->data();
    }
    return 0;
}

std::string to_null_terminated(std::string_view sv) {
    return std::string{sv};
}

} // namespace

struct UiContext::Impl {
    ImGuiContext* ctx{nullptr};
    std::string ini_filename{};
    bool editor_theme{false};
    u64 next_tex_id{1};
    u32 window_count_this_frame{0};
    f32 font_size{15.0f};
    bool in_frame{false};
};

UiContext::UiContext() : impl_(std::make_unique<Impl>()) {}

UiContext::~UiContext() {
    shutdown();
}

Status UiContext::initialize(f32 font_size, std::string_view font_path) {
    if (impl_->ctx) {
        return ok();
    }

    IMGUI_CHECKVERSION();
    impl_->ctx = ImGui::CreateContext();
    if (!impl_->ctx) {
        return err(ErrorCode::InternalError, "创建 ImGui 上下文失败");
    }
    ImGui::SetCurrentContext(impl_->ctx);

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.BackendPlatformName = "VitaminX.Platform";
    io.BackendRendererName = "VitaminX.RHI";

    apply_modern_dark_theme(ImGui::GetStyle());

    impl_->font_size = std::max(10.0f, font_size);
    std::string chosen_font;
    std::error_code ec;
    if (!font_path.empty() && std::filesystem::exists(font_path, ec) && !ec) {
        chosen_font.assign(font_path);
    } else {
        chosen_font = find_system_cjk_font_path();
    }

    ImFont* loaded = nullptr;
    if (!chosen_font.empty()) {
        ImFontConfig fcfg{};
        fcfg.OversampleH = 2;
        fcfg.OversampleV = 2;
        loaded = io.Fonts->AddFontFromFileTTF(chosen_font.c_str(), impl_->font_size, &fcfg);
    }
    if (!loaded) {
        ImFontConfig fcfg{};
        fcfg.SizePixels = impl_->font_size;
        io.Fonts->AddFontDefaultVector(&fcfg);
    }

    impl_->next_tex_id = 1;
    impl_->window_count_this_frame = 0;
    impl_->in_frame = false;
    pending_tex_ops_.clear();
    draw_list_.clear();
    stats_ = {};
    return ok();
}

void UiContext::shutdown() {
    if (!impl_ || !impl_->ctx) {
        return;
    }
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::DestroyContext(impl_->ctx);
    impl_->ctx = nullptr;
    impl_->in_frame = false;
    pending_tex_ops_.clear();
    draw_list_.clear();
    stats_ = {};
}

bool UiContext::is_initialized() const noexcept {
    return impl_ && impl_->ctx != nullptr;
}

void UiContext::begin_frame(
    const platform::InputState& input,
    math::Vec2 logical_size,
    f32 dt_sec,
    f32 dpi_scale) {
    if (!impl_->ctx) {
        (void)initialize();
    }
    ImGui::SetCurrentContext(impl_->ctx);
    ImGuiIO& io = ImGui::GetIO();

    const f32 w = std::max(1.0f, logical_size.x);
    const f32 h = std::max(1.0f, logical_size.y);
    const f32 scale = std::clamp(dpi_scale, 1.0f, 3.0f);

    io.DisplaySize = ImVec2{w, h};
    io.DisplayFramebufferScale = ImVec2{scale, scale};
    io.DeltaTime = std::clamp(dt_sec, 1e-4f, 0.25f);

    // 同步鼠标位置、按键与滚轮
    const auto mpos = input.mouse_position();
    io.AddMousePosEvent(mpos.x, mpos.y);

    constexpr std::array<platform::MouseButton, 5> kButtons = {
        platform::MouseButton::Left,
        platform::MouseButton::Right,
        platform::MouseButton::Middle,
        platform::MouseButton::X1,
        platform::MouseButton::X2,
    };
    for (int i = 0; i < static_cast<int>(kButtons.size()); ++i) {
        if (input.is_mouse_pressed(kButtons[static_cast<usize>(i)])) {
            io.AddMouseButtonEvent(i, true);
        }
        if (input.is_mouse_released(kButtons[static_cast<usize>(i)])) {
            io.AddMouseButtonEvent(i, false);
        }
    }

    const auto scroll = input.scroll_delta();
    if (std::abs(scroll.x) > 1e-5f || std::abs(scroll.y) > 1e-5f) {
        io.AddMouseWheelEvent(scroll.x, scroll.y);
    }

    // 同步键盘按键与修饰键
    const bool ctrl_down = input.is_key_down(platform::KeyCode::LeftCtrl) || input.is_key_down(platform::KeyCode::RightCtrl);
    const bool shift_down = input.is_key_down(platform::KeyCode::LeftShift) || input.is_key_down(platform::KeyCode::RightShift);
    const bool alt_down = input.is_key_down(platform::KeyCode::LeftAlt) || input.is_key_down(platform::KeyCode::RightAlt);
    io.AddKeyEvent(ImGuiMod_Ctrl, ctrl_down);
    io.AddKeyEvent(ImGuiMod_Shift, shift_down);
    io.AddKeyEvent(ImGuiMod_Alt, alt_down);

    const auto key_count = static_cast<usize>(platform::KeyCode::Count);
    for (usize i = 1; i < key_count; ++i) {
        const auto kc = static_cast<platform::KeyCode>(i);
        const ImGuiKey ik = map_key_code(kc);
        if (ik == ImGuiKey_None) {
            continue;
        }
        if (input.is_key_pressed(kc)) {
            io.AddKeyEvent(ik, true);
        }
        if (input.is_key_released(kc)) {
            io.AddKeyEvent(ik, false);
        }
    }

    // 同步 UTF-8 文本输入（支持中文输入法）
    if (const std::string_view utf8 = input.text_input(); !utf8.empty()) {
        const std::string buf = to_null_terminated(utf8);
        io.AddInputCharactersUTF8(buf.c_str());
    }

    impl_->window_count_this_frame = 0;
    impl_->in_frame = true;
    ImGui::NewFrame();
}

void UiContext::end_frame() {
    if (!impl_->ctx || !impl_->in_frame) {
        return;
    }
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::Render();
    impl_->in_frame = false;

    const ImDrawData* dd = ImGui::GetDrawData();
    draw_list_.clear();
    stats_ = {};

    const ImGuiIO& io = ImGui::GetIO();
    stats_.window_count = impl_->window_count_this_frame;
    stats_.wants_mouse = io.WantCaptureMouse;
    stats_.wants_keyboard = io.WantCaptureKeyboard;
    stats_.wants_text_input = io.WantTextInput;

    if (!dd || !dd->Valid) {
        return;
    }

    // 1. 处理 ImGui 1.93 动态纹理请求（Create / Update / Destroy）
    if (dd->Textures != nullptr) {
        for (ImTextureData* tex : *dd->Textures) {
            if (!tex) {
                continue;
            }
            switch (tex->Status) {
            case ImTextureStatus_WantCreate: {
                const u64 tid = impl_->next_tex_id++;
                tex->SetTexID(static_cast<ImTextureID>(tid));
                pending_tex_ops_.push_back(UiTextureOp{
                    .texture_id = tid,
                    .width = static_cast<u32>(std::max(0, tex->Width)),
                    .height = static_cast<u32>(std::max(0, tex->Height)),
                    .rgba8_pixels = extract_rgba8_pixels(tex),
                    .kind = UiTextureOpKind::Create,
                });
                tex->SetStatus(ImTextureStatus_OK);
                break;
            }
            case ImTextureStatus_WantUpdates: {
                const u64 tid = static_cast<u64>(tex->GetTexID());
                if (tid != 0) {
                    pending_tex_ops_.push_back(UiTextureOp{
                        .texture_id = tid,
                        .width = static_cast<u32>(std::max(0, tex->Width)),
                        .height = static_cast<u32>(std::max(0, tex->Height)),
                        .rgba8_pixels = extract_rgba8_pixels(tex),
                        .kind = UiTextureOpKind::Update,
                    });
                }
                tex->SetStatus(ImTextureStatus_OK);
                break;
            }
            case ImTextureStatus_WantDestroy: {
                const u64 tid = static_cast<u64>(tex->GetTexID());
                if (tid != 0) {
                    pending_tex_ops_.push_back(UiTextureOp{
                        .texture_id = tid,
                        .width = 0,
                        .height = 0,
                        .rgba8_pixels = {},
                        .kind = UiTextureOpKind::Destroy,
                    });
                }
                tex->SetTexID(ImTextureID_Invalid);
                tex->SetStatus(ImTextureStatus_Destroyed);
                break;
            }
            case ImTextureStatus_OK:
            case ImTextureStatus_Destroyed:
                break;
            }
        }
    }

    // 2. 合并所有 ImDrawList 为后端无关的 UiDrawList
    draw_list_.display_pos = {dd->DisplayPos.x, dd->DisplayPos.y};
    draw_list_.display_size = {dd->DisplaySize.x, dd->DisplaySize.y};
    draw_list_.framebuffer_scale = {dd->FramebufferScale.x, dd->FramebufferScale.y};

    draw_list_.vertices.reserve(static_cast<usize>(std::max(0, dd->TotalVtxCount)));
    draw_list_.indices.reserve(static_cast<usize>(std::max(0, dd->TotalIdxCount)));

    i32 global_vtx_offset = 0;
    u32 global_idx_offset = 0;
    for (const ImDrawList* src : dd->CmdLists) {
        if (!src) {
            continue;
        }
        for (const ImDrawVert& v : src->VtxBuffer) {
            draw_list_.vertices.push_back(UiVertex{
                .pos = {v.pos.x, v.pos.y},
                .uv = {v.uv.x, v.uv.y},
                .col_rgba8 = static_cast<u32>(v.col),
            });
        }
        for (ImDrawIdx idx : src->IdxBuffer) {
            draw_list_.indices.push_back(static_cast<u32>(idx));
        }

        for (const ImDrawCmd& cmd : src->CmdBuffer) {
            if (cmd.UserCallback != nullptr || cmd.ElemCount == 0) {
                continue;
            }
            const f32 x0 = cmd.ClipRect.x - dd->DisplayPos.x;
            const f32 y0 = cmd.ClipRect.y - dd->DisplayPos.y;
            const f32 x1 = cmd.ClipRect.z - dd->DisplayPos.x;
            const f32 y1 = cmd.ClipRect.w - dd->DisplayPos.y;
            draw_list_.commands.push_back(UiDrawCmd{
                .clip_rect = {x0, y0, x1 - x0, y1 - y0},
                .texture_id = static_cast<u64>(cmd.GetTexID()),
                .elem_count = static_cast<u32>(cmd.ElemCount),
                .idx_offset = global_idx_offset + static_cast<u32>(cmd.IdxOffset),
                .vtx_offset = global_vtx_offset + static_cast<i32>(cmd.VtxOffset),
            });
        }

        global_vtx_offset += src->VtxBuffer.Size;
        global_idx_offset += static_cast<u32>(src->IdxBuffer.Size);
    }

    stats_.draw_cmd_count = static_cast<u32>(draw_list_.commands.size());
    stats_.vertex_count = static_cast<u32>(draw_list_.vertices.size());
    stats_.index_count = static_cast<u32>(draw_list_.indices.size());
}

std::vector<UiTextureOp> UiContext::take_texture_ops() {
    std::vector<UiTextureOp> out;
    out.swap(pending_tex_ops_);
    return out;
}

bool UiContext::begin_window(
    std::string_view title,
    math::Vec2 default_pos,
    math::Vec2 default_size,
    bool* open) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::SetNextWindowPos(ImVec2{default_pos.x, default_pos.y}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2{default_size.x, default_size.y}, ImGuiCond_FirstUseEver);
    const std::string t = to_null_terminated(title);
    const bool visible = ImGui::Begin(t.c_str(), open);
    if (visible) {
        ++impl_->window_count_this_frame;
    } else {
        // ImGui 规定即使 Begin 返回 false 也要配对调用 End；此处由调用方在返回 false 时不调用 end_window，
        // 为保持与引擎既有 `if (begin_window(...)) { ... end_window(); }` 惯例一致，在此立即补上 End()。
        ImGui::End();
    }
    return visible;
}

void UiContext::end_window() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::End();
}

bool UiContext::begin_main_menu_bar() {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::BeginMainMenuBar();
}

void UiContext::end_main_menu_bar() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::EndMainMenuBar();
}

bool UiContext::begin_menu(std::string_view label, bool enabled) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string s = to_null_terminated(label);
    return ImGui::BeginMenu(s.c_str(), enabled);
}

void UiContext::end_menu() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::EndMenu();
}

bool UiContext::menu_item(std::string_view label, std::string_view shortcut, bool selected, bool enabled) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string s = to_null_terminated(label);
    const std::string sc = to_null_terminated(shortcut);
    return ImGui::MenuItem(s.c_str(), shortcut.empty() ? nullptr : sc.c_str(), selected, enabled);
}

void UiContext::push_id(std::string_view id) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::PushID(id.data(), id.data() + id.size());
}

void UiContext::push_id(i32 id) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::PushID(id);
}

void UiContext::pop_id() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::PopID();
}

void UiContext::same_line(f32 offset_from_start_x, f32 spacing) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::SameLine(offset_from_start_x, spacing);
}

bool UiContext::collapsing_header(std::string_view title, bool default_open) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(title);
    const ImGuiTreeNodeFlags flags = default_open ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
    return ImGui::CollapsingHeader(t.c_str(), flags);
}

void UiContext::separator() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::Separator();
}

void UiContext::spacing() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::Spacing();
}

void UiContext::heading(std::string_view text) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::TextColored(ImVec4{0.34f, 0.76f, 1.00f, 1.00f}, "%.*s", static_cast<int>(text.size()), text.data());
}

void UiContext::label(std::string_view text, math::Color color) {
    ImGui::SetCurrentContext(impl_->ctx);
    if (color.a > 0.001f) {
        ImGui::TextColored(ImVec4{color.r, color.g, color.b, color.a}, "%.*s", static_cast<int>(text.size()), text.data());
    } else {
        ImGui::TextUnformatted(text.data(), text.data() + text.size());
    }
}

void UiContext::label_wrapped(std::string_view text, math::Color color) {
    ImGui::SetCurrentContext(impl_->ctx);
    if (color.a > 0.001f) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{color.r, color.g, color.b, color.a});
    }
    ImGui::TextWrapped("%.*s", static_cast<int>(text.size()), text.data());
    if (color.a > 0.001f) {
        ImGui::PopStyleColor();
    }
}

bool UiContext::button(std::string_view text, math::Vec2 size) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);
    const f32 w = size.x < 0.0f ? -1.0f : size.x;
    return ImGui::Button(t.c_str(), ImVec2{w, size.y});
}

bool UiContext::checkbox(std::string_view text, bool& value) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);
    return ImGui::Checkbox(t.c_str(), &value);
}

bool UiContext::toggle_switch(std::string_view text, bool& value) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);

    const std::string_view visible_text = [&]() noexcept {
        const usize hash_pos = text.find("##");
        return hash_pos == std::string_view::npos ? text : text.substr(0, hash_pos);
    }();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const f32 height = ImGui::GetFrameHeight();
    const f32 pill_h = std::max(16.0f, height * 0.80f);
    const f32 pill_w = pill_h * 1.85f;
    const f32 radius = pill_h * 0.5f;
    const f32 avail_w = ImGui::GetContentRegionAvail().x;
    const ImVec2 label_sz = ImGui::CalcTextSize(t.c_str(), nullptr, true);
    const f32 row_w = std::max(pill_w + (label_sz.x > 0.0f ? label_sz.x + 8.0f : 0.0f), avail_w);

    ImGui::InvisibleButton(t.c_str(), ImVec2{row_w, height});
    bool changed = false;
    if (ImGui::IsItemClicked()) {
        value = !value;
        changed = true;
    }

    const bool hovered = ImGui::IsItemHovered();
    const ImU32 bg_col = value
                             ? ImGui::GetColorU32(hovered ? ImVec4{0.34f, 0.78f, 1.00f, 1.0f} : ImVec4{0.22f, 0.64f, 0.96f, 1.0f})
                             : ImGui::GetColorU32(hovered ? ImVec4{0.26f, 0.34f, 0.46f, 1.0f} : ImVec4{0.18f, 0.23f, 0.31f, 1.0f});

    // 左侧文字标签，右侧胶囊开关
    if (!visible_text.empty()) {
        const ImVec2 text_pos{p.x, p.y + (height - label_sz.y) * 0.5f};
        dl->AddText(text_pos, ImGui::GetColorU32(ImGuiCol_Text), visible_text.data(), visible_text.data() + visible_text.size());
    }

    const ImVec2 pill_min{p.x + row_w - pill_w, p.y + (height - pill_h) * 0.5f};
    const ImVec2 pill_max{pill_min.x + pill_w, pill_min.y + pill_h};
    dl->AddRectFilled(pill_min, pill_max, bg_col, radius);
    const f32 knob_x = value ? (pill_max.x - radius) : (pill_min.x + radius);
    dl->AddCircleFilled(ImVec2{knob_x, pill_min.y + radius}, radius - 2.5f, IM_COL32(245, 248, 255, 255));
    return changed;
}

bool UiContext::slider_float(std::string_view text, f32& value, f32 min_val, f32 max_val, std::string_view fmt) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);
    const std::string f = to_null_terminated(fmt);
    return ImGui::SliderFloat(t.c_str(), &value, min_val, max_val, f.c_str());
}

bool UiContext::slider_int(std::string_view text, i32& value, i32 min_val, i32 max_val) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);
    return ImGui::SliderInt(t.c_str(), &value, min_val, max_val);
}

bool UiContext::drag_float(std::string_view text, f32& value, f32 speed, f32 min_val, f32 max_val, std::string_view fmt) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);
    const std::string f = to_null_terminated(fmt);
    return ImGui::DragFloat(t.c_str(), &value, speed, min_val, max_val, f.c_str());
}

bool UiContext::drag_float3(std::string_view text, math::Vec3& value, f32 speed, f32 min_val, f32 max_val, std::string_view fmt) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);
    const std::string f = to_null_terminated(fmt);
    float v[3] = {value.x, value.y, value.z};
    bool changed = false;
    if (impl_->editor_theme && !text.starts_with("##")) {
        ImGui::PushID(t.c_str());
        const auto visible = t.substr(0,t.find_first_of(" (#"));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(visible.c_str());
        const float width = (ImGui::GetContentRegionAvail().x - 62.0f) / 3.0f;
        const ImU32 axis[] = {IM_COL32(230,86,99,255), IM_COL32(131,191,77,255), IM_COL32(77,149,239,255)};
        for (int i = 0; i < 3; ++i) {
            ImGui::SameLine(i == 0 ? 62.0f : 0.0f, 2.0f);
            ImGui::PushID(i);
            ImGui::SetNextItemWidth(std::max(36.0f,width));
            changed |= ImGui::DragFloat("##axis", &v[i], speed, min_val, max_val, f.c_str());
            const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine({a.x+2,a.y+3},{a.x+2,b.y-3},axis[i],2.5f);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s · %c", t.c_str(), 'X'+i);
            ImGui::PopID();
        }
        ImGui::PopID();
    } else {
        changed = ImGui::DragFloat3(t.c_str(), v, speed, min_val, max_val, f.c_str());
    }
    if (changed) {
        value = {v[0], v[1], v[2]};
    }
    return changed;
}

bool UiContext::color_edit3(std::string_view text, math::Color& color) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);
    float c[3] = {color.r, color.g, color.b};
    const bool changed = ImGui::ColorEdit3(t.c_str(), c);
    if (changed) {
        color.r = c[0];
        color.g = c[1];
        color.b = c[2];
    }
    return changed;
}

bool UiContext::color_edit4(std::string_view text, math::Color& color) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);
    float c[4] = {color.r, color.g, color.b, color.a};
    const bool changed = ImGui::ColorEdit4(t.c_str(), c);
    if (changed) {
        color = {c[0], c[1], c[2], c[3]};
    }
    return changed;
}

void UiContext::progress_bar(f32 fraction, std::string_view overlay_text, f32 height, math::Color fill_color) {
    ImGui::SetCurrentContext(impl_->ctx);
    if (fill_color.a > 0.001f) {
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4{fill_color.r, fill_color.g, fill_color.b, fill_color.a});
    }
    const std::string ov = to_null_terminated(overlay_text);
    ImGui::ProgressBar(
        math::saturate(fraction),
        ImVec2{-1.0f, height},
        overlay_text.empty() ? nullptr : ov.c_str());
    if (fill_color.a > 0.001f) {
        ImGui::PopStyleColor();
    }
}

bool UiContext::selectable(std::string_view text, bool selected) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);
    return ImGui::Selectable(t.c_str(), selected);
}

bool UiContext::text_input(std::string_view text, std::string& value) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(text);
    return ImGui::InputText(
        t.c_str(),
        value.data(),
        value.capacity() + 1u,
        ImGuiInputTextFlags_CallbackResize,
        std_string_resize_callback,
        &value);
}

bool UiContext::begin_combo(std::string_view label, std::string_view preview_value) {
    if (!impl_->ctx || !impl_->in_frame) {
        return false;
    }
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string l = to_null_terminated(label);
    const std::string p = to_null_terminated(preview_value);
    return ImGui::BeginCombo(l.c_str(), p.c_str());
}

void UiContext::end_combo() {
    if (!impl_->ctx || !impl_->in_frame) {
        return;
    }
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::EndCombo();
}

void UiContext::plot_lines(
    std::string_view label,
    std::span<const f32> values,
    f32 scale_min,
    f32 scale_max,
    math::Vec2 graph_size,
    std::string_view overlay_text) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string l = to_null_terminated(label);
    const std::string ov = to_null_terminated(overlay_text);
    const bool auto_scale = (scale_min == 0.0f && scale_max == 0.0f);
    ImGui::PlotLines(
        l.c_str(),
        values.data(),
        static_cast<int>(values.size()),
        0,
        overlay_text.empty() ? nullptr : ov.c_str(),
        auto_scale ? FLT_MAX : scale_min,
        auto_scale ? FLT_MAX : scale_max,
        ImVec2{graph_size.x, graph_size.y});
}

void UiContext::show_demo_window(bool* open) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::ShowDemoWindow(open);
}

// 编辑器单独启用石墨灰工作区，不覆盖游戏与示例应用的默认配色。
void UiContext::apply_editor_theme() {
    ImGui::SetCurrentContext(impl_->ctx);
    impl_->editor_theme = true;
    auto& s = ImGui::GetStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowPadding = {6, 5};
    // 11 像素字号下保留 17 像素的控件高度和双字按钮的点击宽度。
    s.FramePadding = {7, 3};
    s.ItemSpacing = {4, 3};
    s.ItemInnerSpacing = {4, 2};
    s.WindowRounding = 4;
    s.FrameRounding = 3;
    s.TabRounding = 4;
    s.ChildRounding = 3;
    s.GrabRounding = 3;
    s.PopupRounding = 5;
    s.WindowBorderSize = 1;
    s.FrameBorderSize = 0;
    s.TabBarBorderSize = 0;
    s.TabBarOverlineSize = 2;
    s.ScrollbarSize = 10;
    s.DockingSeparatorSize = 4;
    s.IndentSpacing = 14;
    s.TreeLinesFlags = ImGuiTreeNodeFlags_DrawLinesFull;
    auto* c = s.Colors;
    auto gray = [](float v) { return ImVec4{v, v, v, 1}; };
    const ImVec4 blue{0.255f,0.475f,0.745f,1};
    const ImVec4 selection{0.19f,0.33f,0.51f,1};
    c[ImGuiCol_Text] = gray(0.91f);
    c[ImGuiCol_TextDisabled] = gray(0.60f);
    c[ImGuiCol_MenuBarBg] = gray(0.108f);
    c[ImGuiCol_WindowBg] = gray(0.167f);
    c[ImGuiCol_ChildBg] = gray(0.145f);
    c[ImGuiCol_PopupBg] = gray(0.155f);
    c[ImGuiCol_Border] = c[ImGuiCol_DockingEmptyBg] = gray(0.07f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = gray(0.118f);
    c[ImGuiCol_Tab] = c[ImGuiCol_TabDimmed] = gray(0.13f);
    c[ImGuiCol_TabSelected] = c[ImGuiCol_TabDimmedSelected] = gray(0.24f);
    c[ImGuiCol_TabHovered] = gray(0.29f);
    c[ImGuiCol_TabSelectedOverline] = blue;
    c[ImGuiCol_TabDimmedSelectedOverline] = gray(0.34f);
    c[ImGuiCol_FrameBg] = gray(0.245f);
    c[ImGuiCol_Button] = gray(0.28f);
    c[ImGuiCol_Header] = gray(0.225f);
    c[ImGuiCol_FrameBgHovered] = c[ImGuiCol_ButtonHovered] = gray(0.36f);
    c[ImGuiCol_HeaderHovered] = gray(0.31f);
    c[ImGuiCol_HeaderActive] = c[ImGuiCol_FrameBgActive] = c[ImGuiCol_ButtonActive] = selection;
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrabActive] = {0.52f,0.76f,1,1};
    c[ImGuiCol_SliderGrab] = c[ImGuiCol_SeparatorActive] = blue;
    c[ImGuiCol_Separator] = gray(0.108f);
    c[ImGuiCol_SeparatorHovered] = blue;
    c[ImGuiCol_TreeLines] = gray(0.34f);
    c[ImGuiCol_ScrollbarBg] = gray(0.15f);
    c[ImGuiCol_ScrollbarGrab] = gray(0.35f);
}

bool UiContext::tool_button(std::string_view label, bool selected) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::PushStyleColor(ImGuiCol_Button, selected ? IM_COL32(65,119,181,255) : IM_COL32(0,0,0,0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, selected ? IM_COL32(78,134,198,255) : IM_COL32(84,84,84,255));
    const bool pressed = ImGui::Button(to_null_terminated(label).c_str());
    ImGui::PopStyleColor(2);
    return pressed;
}

void UiContext::set_ini_filename(std::string_view path) {
    if (!impl_->ctx) {
        return;
    }
    ImGui::SetCurrentContext(impl_->ctx);
    impl_->ini_filename.assign(path);
    ImGui::GetIO().IniFilename = impl_->ini_filename.empty() ? nullptr : impl_->ini_filename.c_str();
}

u32 UiContext::dockspace_over_viewport() {
    ImGui::SetCurrentContext(impl_->ctx);
    return static_cast<u32>(ImGui::DockSpaceOverViewport(
        0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode));
}

void UiContext::setup_default_editor_docking(
    u32 dockspace_id,
    std::string_view left_win,
    std::string_view center_win,
    std::string_view right_win,
    std::string_view bottom_a,
    std::string_view bottom_b,
    std::string_view environment, std::string_view profiler, bool reset) {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImGuiID id = static_cast<ImGuiID>(dockspace_id);
    if (ImGuiDockNode* existing = ImGui::DockBuilderGetNode(id);
        !reset && existing && existing->IsSplitNode()) {
        // 工作区切换引入固定窗口标识，首次加载旧布局时沿用原面板的停靠位置。
        const auto migrate_panel = [](std::string_view name) {
            const auto marker = name.find("###");
            if (marker == std::string_view::npos) return;
            const auto title = to_null_terminated(name);
            if (ImGui::FindWindowByName(title.c_str()) ||
                ImGui::FindWindowSettingsByID(ImHashStr(title.c_str()))) return;
            const auto* previous = ImGui::FindWindowSettingsByID(ImHashStr(name.data(), marker));
            if (previous && previous->DockId && ImGui::DockBuilderGetNode(previous->DockId))
                ImGui::DockBuilderDockWindow(title.c_str(), previous->DockId);
        };
        migrate_panel(left_win);
        migrate_panel(right_win);
        migrate_panel(bottom_a);
        return;
    }

    ImGui::DockBuilderRemoveNode(id);
    ImGui::DockBuilderAddNode(id, ImGuiDockNodeFlags_DockSpace);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::DockBuilderSetNodeSize(id, vp->WorkSize);

    ImGuiID dock_main = id;
    ImGuiID dock_left = 0;
    ImGuiID dock_right = 0;
    ImGuiID dock_bottom = 0;

    // 右侧上方为场景集合，下方为属性；底部仅占视口所在列。
    const float fraction = std::clamp(350.0f / std::max(vp->WorkSize.x, 1.0f), 0.23f, 0.36f);
    ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Right, fraction, &dock_right, &dock_main);
    ImGui::DockBuilderSplitNode(dock_right, ImGuiDir_Up, 0.34f, &dock_left, &dock_right);
    ImGui::DockBuilderSplitNode(dock_main, ImGuiDir_Down, 0.25f, &dock_bottom, &dock_main);

    const std::string lw = to_null_terminated(left_win);
    const std::string cw = to_null_terminated(center_win);
    const std::string rw = to_null_terminated(right_win);
    const std::string ba = to_null_terminated(bottom_a);
    const std::string bb = to_null_terminated(bottom_b);

    ImGui::DockBuilderDockWindow(lw.c_str(), dock_left);
    ImGui::DockBuilderDockWindow(cw.c_str(), dock_main);
    ImGui::DockBuilderDockWindow(rw.c_str(), dock_right);
    ImGui::DockBuilderDockWindow(ba.c_str(), dock_bottom);
    ImGui::DockBuilderDockWindow(bb.c_str(), dock_bottom);
    if (!environment.empty()) ImGui::DockBuilderDockWindow(to_null_terminated(environment).c_str(), dock_right);
    if (!profiler.empty()) ImGui::DockBuilderDockWindow(to_null_terminated(profiler).c_str(), dock_bottom);
    ImGui::DockBuilderFinish(id);
}

bool UiContext::begin_window_no_padding(std::string_view title, bool* open) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
    const std::string t = to_null_terminated(title);
    const bool visible = ImGui::Begin(t.c_str(), open);
    ImGui::PopStyleVar();
    if (visible) {
        ++impl_->window_count_this_frame;
    } else {
        ImGui::End();
    }
    return visible;
}

math::Vec2 UiContext::content_region_avail() const {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImVec2 sz = ImGui::GetContentRegionAvail();
    return {sz.x, sz.y};
}

math::Vec2 UiContext::cursor_screen_pos() const {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    return {p.x, p.y};
}

void UiContext::image(u64 texture_id, math::Vec2 size) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::Image(
        ImTextureRef(static_cast<ImTextureID>(texture_id)),
        ImVec2{std::max(1.0f, size.x), std::max(1.0f, size.y)});
}

bool UiContext::is_window_hovered() const {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
}

bool UiContext::is_window_focused() const {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::IsWindowFocused();
}

bool UiContext::is_item_hovered() const {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::IsItemHovered();
}

bool UiContext::is_item_clicked(i32 mouse_button) const {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::IsItemClicked(mouse_button);
}

bool UiContext::is_item_double_clicked(i32 mouse_button) const {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(mouse_button);
}

void UiContext::set_tooltip(std::string_view text) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::SetTooltip("%.*s", static_cast<int>(text.size()), text.data());
}

bool UiContext::is_mouse_clicked(i32 mouse_button) const {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::IsMouseClicked(mouse_button);
}

bool UiContext::is_mouse_down(i32 mouse_button) const {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::IsMouseDown(mouse_button);
}

bool UiContext::is_mouse_dragging(i32 mouse_button) const {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::IsMouseDragging(mouse_button);
}

math::Vec2 UiContext::mouse_pos() const {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImVec2 p = ImGui::GetIO().MousePos;
    return {p.x, p.y};
}

math::Vec2 UiContext::mouse_delta() const {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImVec2 d = ImGui::GetIO().MouseDelta;
    return {d.x, d.y};
}

void UiContext::reset_tree_view() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::GetStateStorage()->Clear();
    ImGui::SetScrollY(0.0f);
}

bool UiContext::tree_node_ex(std::string_view label, bool is_leaf, bool is_selected, bool default_open) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                               ImGuiTreeNodeFlags_SpanAvailWidth;
    if (is_leaf) {
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    }
    if (is_selected) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    if (default_open) {
        flags |= ImGuiTreeNodeFlags_DefaultOpen;
    }
    const std::string l = to_null_terminated(label);
    if (impl_->editor_theme && is_selected) ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(52,91,137,255));
    const bool opened = ImGui::TreeNodeEx(l.c_str(), flags);
    if (impl_->editor_theme && is_selected) ImGui::PopStyleColor();
    return is_leaf ? false : opened;
}

void UiContext::tree_pop() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::TreePop();
}

bool UiContext::begin_drag_drop_source() {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::BeginDragDropSource(ImGuiDragDropFlags_None);
}

void UiContext::set_drag_drop_payload_u64(std::string_view type, u64 value) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(type);
    ImGui::SetDragDropPayload(t.c_str(), &value, sizeof(u64));
}

void UiContext::set_drag_drop_payload_string(std::string_view type, std::string_view value) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(type);
    ImGui::SetDragDropPayload(t.c_str(), value.data(), value.size());
}

void UiContext::end_drag_drop_source() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::EndDragDropSource();
}

bool UiContext::begin_drag_drop_target() {
    ImGui::SetCurrentContext(impl_->ctx);
    return ImGui::BeginDragDropTarget();
}

std::optional<u64> UiContext::accept_drag_drop_payload_u64(std::string_view type) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(type);
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(t.c_str())) {
        if (payload->Data && payload->DataSize == static_cast<int>(sizeof(u64))) {
            u64 val = 0;
            std::memcpy(&val, payload->Data, sizeof(u64));
            return val;
        }
    }
    return std::nullopt;
}

std::optional<std::string> UiContext::accept_drag_drop_payload_string(std::string_view type) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string t = to_null_terminated(type);
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(t.c_str())) {
        if (payload->Data && payload->DataSize > 0) {
            return std::string{static_cast<const char*>(payload->Data), static_cast<usize>(payload->DataSize)};
        }
    }
    return std::nullopt;
}

void UiContext::end_drag_drop_target() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::EndDragDropTarget();
}

bool UiContext::begin_child(std::string_view id, math::Vec2 size, bool border) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string s = to_null_terminated(id);
    const bool visible = ImGui::BeginChild(
        s.c_str(),
        ImVec2{size.x, size.y},
        border ? ImGuiChildFlags_Borders : ImGuiChildFlags_None);
    if (!visible) {
        // ImGui 规定即使 BeginChild 返回 false 也必须配对调用 EndChild；
        // 与 begin_window/begin_window_no_padding 保持一致，在内部自动补调。
        ImGui::EndChild();
    }
    return visible;
}

void UiContext::end_child() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::EndChild();
}

bool UiContext::begin_popup_context_window(std::string_view id) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string s = to_null_terminated(id);
    return ImGui::BeginPopupContextWindow(id.empty() ? nullptr : s.c_str(), ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems);
}

bool UiContext::begin_popup_context_item(std::string_view id) {
    ImGui::SetCurrentContext(impl_->ctx);
    const std::string s = to_null_terminated(id);
    return ImGui::BeginPopupContextItem(id.empty() ? nullptr : s.c_str());
}

bool UiContext::begin_modal(std::string_view title, f32 width) {
    ImGui::SetCurrentContext(impl_->ctx);
    const auto name = to_null_terminated(title);
    if (!ImGui::IsPopupOpen(name.c_str())) ImGui::OpenPopup(name.c_str());
    const auto* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::min(width, viewport->WorkSize.x), 0.0f});
    return ImGui::BeginPopupModal(name.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize);
}

void UiContext::close_current_popup() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::CloseCurrentPopup();
}

void UiContext::end_popup() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::EndPopup();
}

void UiContext::set_next_item_width(f32 width) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::SetNextItemWidth(width);
}

void UiContext::push_button_colors(math::Color normal, math::Color hovered, math::Color active) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{normal.r, normal.g, normal.b, normal.a});
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4{hovered.r, hovered.g, hovered.b, hovered.a});
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4{active.r, active.g, active.b, active.a});
}

void UiContext::pop_button_colors() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::PopStyleColor(3);
}

bool UiContext::begin_hud_overlay(std::string_view id, math::Vec2 pos, math::Vec2 size) {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::SetNextWindowPos(ImVec2{pos.x, pos.y}, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2{std::max(1.0f, size.x), std::max(1.0f, size.y)}, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const std::string s = to_null_terminated(id);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoBackground;
    const bool visible = ImGui::Begin(s.c_str(), nullptr, flags);
    ImGui::PopStyleVar(2);
    if (!visible) {
        // 与 begin_window/begin_child 保持一致：返回 false 时内部自动补调 End()
        ImGui::End();
    }
    return visible;
}

void UiContext::end_hud_overlay() {
    ImGui::SetCurrentContext(impl_->ctx);
    ImGui::End();
}

void UiContext::draw_line(math::Vec2 a, math::Vec2 b, math::Color col, f32 thickness) {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImU32 c = ImGui::ColorConvertFloat4ToU32(ImVec4{col.r, col.g, col.b, col.a});
    ImGui::GetWindowDrawList()->AddLine(ImVec2{a.x, a.y}, ImVec2{b.x, b.y}, c, thickness);
}

void UiContext::draw_rect_filled(math::Vec2 min_pos, math::Vec2 max_pos, math::Color col, f32 rounding) {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImU32 c = ImGui::ColorConvertFloat4ToU32(ImVec4{col.r, col.g, col.b, col.a});
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2{min_pos.x, min_pos.y}, ImVec2{max_pos.x, max_pos.y}, c, rounding);
}

void UiContext::draw_rect(math::Vec2 min_pos, math::Vec2 max_pos, math::Color col, f32 rounding, f32 thickness) {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImU32 c = ImGui::ColorConvertFloat4ToU32(ImVec4{col.r, col.g, col.b, col.a});
    ImGui::GetWindowDrawList()->AddRect(ImVec2{min_pos.x, min_pos.y}, ImVec2{max_pos.x, max_pos.y}, c, rounding, 0, thickness);
}

void UiContext::draw_circle(math::Vec2 center, f32 radius, math::Color col, f32 thickness, i32 segments) {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImU32 c = ImGui::ColorConvertFloat4ToU32(ImVec4{col.r, col.g, col.b, col.a});
    ImGui::GetWindowDrawList()->AddCircle(ImVec2{center.x, center.y}, radius, c, segments, thickness);
}

void UiContext::draw_circle_filled(math::Vec2 center, f32 radius, math::Color col, i32 segments) {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImU32 c = ImGui::ColorConvertFloat4ToU32(ImVec4{col.r, col.g, col.b, col.a});
    ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2{center.x, center.y}, radius, c, segments);
}

void UiContext::draw_triangle_filled(math::Vec2 a, math::Vec2 b, math::Vec2 c, math::Color col) {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImU32 packed = ImGui::ColorConvertFloat4ToU32(ImVec4{col.r, col.g, col.b, col.a});
    ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2{a.x, a.y}, ImVec2{b.x, b.y}, ImVec2{c.x, c.y}, packed);
}

void UiContext::draw_text_at(math::Vec2 pos, std::string_view text, math::Color col) {
    ImGui::SetCurrentContext(impl_->ctx);
    const ImU32 c = ImGui::ColorConvertFloat4ToU32(ImVec4{col.r, col.g, col.b, col.a});
    ImGui::GetWindowDrawList()->AddText(ImVec2{pos.x, pos.y}, c, text.data(), text.data() + text.size());
}

math::Vec2 UiContext::calc_text_size(std::string_view text) const {
    if (!impl_ || !impl_->ctx || text.empty()) {
        return {0.0f, 0.0f};
    }
    ImGui::SetCurrentContext(impl_->ctx);
    const ImVec2 sz = ImGui::CalcTextSize(text.data(), text.data() + text.size());
    return {sz.x, sz.y};
}

void* UiContext::raw_imgui_context() noexcept {
    return impl_ ? impl_->ctx : nullptr;
}

} // namespace vx::ui
