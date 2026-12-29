module vx.text;

import std;
import vx.core;
import :string_utils;

namespace vx::text {

namespace {

constexpr bool is_ascii_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

constexpr char ascii_lower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

constexpr char ascii_upper(char c) noexcept {
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

} // namespace

std::string_view trim_left(std::string_view sv) noexcept {
    usize i = 0;
    while (i < sv.size() && is_ascii_space(sv[i])) {
        ++i;
    }
    return sv.substr(i);
}

std::string_view trim_right(std::string_view sv) noexcept {
    usize end = sv.size();
    while (end > 0 && is_ascii_space(sv[end - 1])) {
        --end;
    }
    return sv.substr(0, end);
}

std::string_view trim(std::string_view sv) noexcept {
    return trim_right(trim_left(sv));
}

std::vector<std::string_view> split(std::string_view sv, char delim, bool skip_empty) {
    std::vector<std::string_view> parts;
    usize start = 0;
    while (true) {
        const usize pos = sv.find(delim, start);
        const std::string_view piece = (pos == std::string_view::npos)
                                           ? sv.substr(start)
                                           : sv.substr(start, pos - start);
        if (!skip_empty || !piece.empty()) {
            parts.push_back(piece);
        }
        if (pos == std::string_view::npos) {
            break;
        }
        start = pos + 1;
    }
    return parts;
}

std::vector<std::string_view> split(std::string_view sv, std::string_view delim, bool skip_empty) {
    std::vector<std::string_view> parts;
    if (delim.empty()) {
        if (!skip_empty || !sv.empty()) {
            parts.push_back(sv);
        }
        return parts;
    }

    usize start = 0;
    while (true) {
        const usize pos = sv.find(delim, start);
        const std::string_view piece = (pos == std::string_view::npos)
                                           ? sv.substr(start)
                                           : sv.substr(start, pos - start);
        if (!skip_empty || !piece.empty()) {
            parts.push_back(piece);
        }
        if (pos == std::string_view::npos) {
            break;
        }
        start = pos + delim.size();
    }
    return parts;
}

std::string join(std::span<const std::string_view> parts, std::string_view separator) {
    if (parts.empty()) {
        return {};
    }
    usize total = separator.size() * (parts.size() - 1);
    for (auto p : parts) {
        total += p.size();
    }
    std::string out;
    out.reserve(total);
    for (usize i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            out.append(separator);
        }
        out.append(parts[i]);
    }
    return out;
}

std::string join(std::span<const std::string> parts, std::string_view separator) {
    if (parts.empty()) {
        return {};
    }
    usize total = separator.size() * (parts.size() - 1);
    for (const auto& p : parts) {
        total += p.size();
    }
    std::string out;
    out.reserve(total);
    for (usize i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            out.append(separator);
        }
        out.append(parts[i]);
    }
    return out;
}

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        out.push_back(ascii_lower(c));
    }
    return out;
}

std::string to_upper_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) {
        out.push_back(ascii_upper(c));
    }
    return out;
}

bool iequals_ascii(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (usize i = 0; i < lhs.size(); ++i) {
        if (ascii_lower(lhs[i]) != ascii_lower(rhs[i])) {
            return false;
        }
    }
    return true;
}

std::string replace_all(std::string_view text, std::string_view from, std::string_view to) {
    if (from.empty()) {
        return std::string{text};
    }
    std::string out;
    usize start = 0;
    while (start <= text.size()) {
        const usize pos = text.find(from, start);
        if (pos == std::string_view::npos) {
            out.append(text.substr(start));
            break;
        }
        out.append(text.substr(start, pos - start));
        out.append(to);
        start = pos + from.size();
    }
    return out;
}

Result<i64> parse_i64(std::string_view sv, int base) {
    if (sv.empty()) {
        return err(ErrorCode::InvalidArgument, "cannot parse empty string as i64");
    }
    i64 value = 0;
    const char* begin = sv.data();
    const char* end = begin + sv.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value, base);
    if (ec == std::errc::result_out_of_range) {
        return err(ErrorCode::OutOfRange, std::format("i64 out of range: '{}'", sv));
    }
    if (ec != std::errc{} || ptr != end) {
        return err(ErrorCode::InvalidArgument, std::format("invalid i64: '{}'", sv));
    }
    return value;
}

Result<u64> parse_u64(std::string_view sv, int base) {
    if (sv.empty()) {
        return err(ErrorCode::InvalidArgument, "cannot parse empty string as u64");
    }
    u64 value = 0;
    const char* begin = sv.data();
    const char* end = begin + sv.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value, base);
    if (ec == std::errc::result_out_of_range) {
        return err(ErrorCode::OutOfRange, std::format("u64 out of range: '{}'", sv));
    }
    if (ec != std::errc{} || ptr != end) {
        return err(ErrorCode::InvalidArgument, std::format("invalid u64: '{}'", sv));
    }
    return value;
}

Result<f64> parse_f64(std::string_view sv) {
    if (sv.empty()) {
        return err(ErrorCode::InvalidArgument, "cannot parse empty string as f64");
    }
    f64 value = 0.0;
    const char* begin = sv.data();
    const char* end = begin + sv.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec == std::errc::result_out_of_range) {
        return err(ErrorCode::OutOfRange, std::format("f64 out of range: '{}'", sv));
    }
    if (ec != std::errc{} || ptr != end) {
        return err(ErrorCode::InvalidArgument, std::format("invalid f64: '{}'", sv));
    }
    return value;
}

Result<bool> parse_bool(std::string_view sv) {
    if (iequals_ascii(sv, "true") || sv == "1" || iequals_ascii(sv, "yes") || iequals_ascii(sv, "on")) {
        return true;
    }
    if (iequals_ascii(sv, "false") || sv == "0" || iequals_ascii(sv, "no") || iequals_ascii(sv, "off")) {
        return false;
    }
    return err(ErrorCode::InvalidArgument, std::format("invalid bool: '{}'", sv));
}

} // namespace vx::text
