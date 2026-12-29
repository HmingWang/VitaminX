module vx.text;

import std;
import vx.core;
import :utf8;

namespace vx::text::utf8 {

namespace {

constexpr bool is_continuation(u8 b) noexcept {
    return (b & 0xC0u) == 0x80u;
}

constexpr bool is_valid_scalar(char32_t cp) noexcept {
    return cp <= 0x10FFFFu && !(cp >= 0xD800u && cp <= 0xDFFFu);
}

} // namespace

Result<DecodeResult> decode_next(std::string_view bytes) {
    if (bytes.empty()) {
        return err(ErrorCode::InvalidArgument, "cannot decode empty UTF-8 buffer");
    }

    const auto b0 = static_cast<u8>(bytes[0]);

    // 1 字节 ASCII
    if (b0 <= 0x7Fu) {
        return DecodeResult{static_cast<char32_t>(b0), 1};
    }

    // 2 字节序列
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
        if (bytes.size() < 2) {
            return err(ErrorCode::InvalidArgument, "truncated 2-byte UTF-8 sequence");
        }
        const auto b1 = static_cast<u8>(bytes[1]);
        if (!is_continuation(b1)) {
            return err(ErrorCode::InvalidArgument, "invalid UTF-8 continuation byte");
        }
        const char32_t cp = (static_cast<char32_t>(b0 & 0x1Fu) << 6u) |
                            static_cast<char32_t>(b1 & 0x3Fu);
        if (cp < 0x80u) {
            return err(ErrorCode::InvalidArgument, "overlong 2-byte UTF-8 sequence");
        }
        return DecodeResult{cp, 2};
    }

    // 3 字节序列
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        if (bytes.size() < 3) {
            return err(ErrorCode::InvalidArgument, "truncated 3-byte UTF-8 sequence");
        }
        const auto b1 = static_cast<u8>(bytes[1]);
        const auto b2 = static_cast<u8>(bytes[2]);
        if (!is_continuation(b1) || !is_continuation(b2)) {
            return err(ErrorCode::InvalidArgument, "invalid UTF-8 continuation byte");
        }
        const char32_t cp = (static_cast<char32_t>(b0 & 0x0Fu) << 12u) |
                            (static_cast<char32_t>(b1 & 0x3Fu) << 6u) |
                            static_cast<char32_t>(b2 & 0x3Fu);
        if (cp < 0x800u) {
            return err(ErrorCode::InvalidArgument, "overlong 3-byte UTF-8 sequence");
        }
        if (cp >= 0xD800u && cp <= 0xDFFFu) {
            return err(ErrorCode::InvalidArgument, "UTF-8 surrogate code point is invalid");
        }
        return DecodeResult{cp, 3};
    }

    // 4 字节序列
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if (bytes.size() < 4) {
            return err(ErrorCode::InvalidArgument, "truncated 4-byte UTF-8 sequence");
        }
        const auto b1 = static_cast<u8>(bytes[1]);
        const auto b2 = static_cast<u8>(bytes[2]);
        const auto b3 = static_cast<u8>(bytes[3]);
        if (!is_continuation(b1) || !is_continuation(b2) || !is_continuation(b3)) {
            return err(ErrorCode::InvalidArgument, "invalid UTF-8 continuation byte");
        }
        const char32_t cp = (static_cast<char32_t>(b0 & 0x07u) << 18u) |
                            (static_cast<char32_t>(b1 & 0x3Fu) << 12u) |
                            (static_cast<char32_t>(b2 & 0x3Fu) << 6u) |
                            static_cast<char32_t>(b3 & 0x3Fu);
        if (cp < 0x10000u) {
            return err(ErrorCode::InvalidArgument, "overlong 4-byte UTF-8 sequence");
        }
        if (cp > 0x10FFFFu) {
            return err(ErrorCode::InvalidArgument, "UTF-8 code point exceeds U+10FFFF");
        }
        return DecodeResult{cp, 4};
    }

    return err(ErrorCode::InvalidArgument, "invalid UTF-8 leading byte");
}

bool is_valid(std::string_view bytes) noexcept {
    usize offset = 0;
    while (offset < bytes.size()) {
        const auto res = decode_next(bytes.substr(offset));
        if (!res) {
            return false;
        }
        offset += res->bytes_consumed;
    }
    return true;
}

Result<usize> codepoint_count(std::string_view bytes) {
    usize offset = 0;
    usize count = 0;
    while (offset < bytes.size()) {
        const auto res = decode_next(bytes.substr(offset));
        if (!res) {
            return std::unexpected(res.error());
        }
        offset += res->bytes_consumed;
        ++count;
    }
    return count;
}

Status append_codepoint(std::string& out, char32_t cp) {
    if (!is_valid_scalar(cp)) {
        return err(ErrorCode::InvalidArgument,
                   std::format("invalid Unicode scalar value: U+{:04X}", static_cast<u32>(cp)));
    }

    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
    return ok();
}

Result<std::string> encode_codepoint(char32_t cp) {
    std::string out;
    out.reserve(4);
    if (auto status = append_codepoint(out, cp); !status) {
        return std::unexpected(status.error());
    }
    return out;
}

Result<std::u32string> to_utf32(std::string_view utf8) {
    std::u32string out;
    usize offset = 0;
    while (offset < utf8.size()) {
        const auto res = decode_next(utf8.substr(offset));
        if (!res) {
            return std::unexpected(res.error());
        }
        out.push_back(res->codepoint);
        offset += res->bytes_consumed;
    }
    return out;
}

Result<std::string> from_utf32(std::u32string_view utf32) {
    std::string out;
    out.reserve(utf32.size());
    for (char32_t cp : utf32) {
        if (auto status = append_codepoint(out, cp); !status) {
            return std::unexpected(status.error());
        }
    }
    return out;
}

} // namespace vx::text::utf8
