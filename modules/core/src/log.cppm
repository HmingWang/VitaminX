// ============================================================================
// 模块分区：vx.core:log（分级日志系统）
// 功能：提供线程安全、支持 std::format 与自动源码位置捕获的多输出分级日志器，
//       内置控制台、文件与环形内存三种 Sink，并支持按模块分类记录。
// 核心接口：
//   Level, level_name(), Record, ISink
//   ConsoleSink, FileSink, MemorySink, FormatWithLocation<Args...>
//   Logger, default_logger(), CategoryLogger
//   trace(), debug(), info(), warn(), error(), fatal()
// 用法：
//   import vx.core;
//   vx::log::info("启动完成，线程数={}", 8);
//   vx::log::CategoryLogger render_log{"render"};
//   render_log.warn("显存占用接近阈值: {}%", 85);
// ============================================================================
export module vx.core:log;

import std;
import :types;
import :time;

export namespace vx::log {

enum class Level : u8 {
    Trace = 0,
    Debug,
    Info,
    Warn,
    Error,
    Fatal,
    Off,
};

constexpr std::string_view level_name(Level lvl) noexcept {
    switch (lvl) {
    case Level::Trace: return "TRACE";
    case Level::Debug: return "DEBUG";
    case Level::Info: return "INFO";
    case Level::Warn: return "WARN";
    case Level::Error: return "ERROR";
    case Level::Fatal: return "FATAL";
    case Level::Off: return "OFF";
    }
    return "UNKNOWN";
}

struct Record {
    Level level{Level::Info};
    std::string category{};
    std::string message{};
    std::source_location location{std::source_location::current()};
    time::Duration timestamp{time::Duration::zero()};
    usize thread_hash{0};
};

class ISink {
public:
    virtual ~ISink() = default;
    virtual void write(const Record& record) = 0;
    virtual void flush() = 0;
};

class ConsoleSink final : public ISink {
public:
    explicit ConsoleSink(bool use_color = true) noexcept : use_color_(use_color) {}

    void write(const Record& record) override;
    void flush() override;

private:
    bool use_color_;
};

class FileSink final : public ISink {
public:
    explicit FileSink(const std::filesystem::path& path);
    ~FileSink() override;

    bool is_open() const noexcept { return file_.is_open(); }
    void write(const Record& record) override;
    void flush() override;

private:
    std::ofstream file_;
};

class MemorySink final : public ISink {
public:
    explicit MemorySink(usize max_records = 256) : max_records_(max_records > 0 ? max_records : 1) {}

    void write(const Record& record) override;
    void flush() override {}

    std::vector<Record> records() const;
    usize count() const;
    void clear();

private:
    mutable std::mutex mutex_;
    usize max_records_;
    std::deque<Record> buffer_;
};

template <typename... Args>
struct FormatWithLocation {
    std::format_string<Args...> fmt;
    std::source_location loc;

    template <typename T>
        requires std::convertible_to<const T&, std::string_view>
    consteval FormatWithLocation(
        const T& s,
        std::source_location location = std::source_location::current())
        : fmt(s), loc(location) {}
};

class Logger : public NonMovable {
public:
    Logger() = default;

    void set_level(Level level) noexcept { min_level_.store(level, std::memory_order_release); }
    Level level() const noexcept { return min_level_.load(std::memory_order_acquire); }

    void add_sink(std::shared_ptr<ISink> sink);
    void clear_sinks();
    void flush();

    void log(
        Level lvl,
        std::string_view category,
        std::string message,
        std::source_location loc = std::source_location::current());

private:
    std::atomic<Level> min_level_{Level::Trace};
    mutable std::mutex mutex_;
    std::vector<std::shared_ptr<ISink>> sinks_;
};

Logger& default_logger();

template <typename... Args>
void trace(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) {
    default_logger().log(Level::Trace, "core", std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
}

template <typename... Args>
void debug(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) {
    default_logger().log(Level::Debug, "core", std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
}

template <typename... Args>
void info(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) {
    default_logger().log(Level::Info, "core", std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
}

template <typename... Args>
void warn(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) {
    default_logger().log(Level::Warn, "core", std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
}

template <typename... Args>
void error(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) {
    default_logger().log(Level::Error, "core", std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
}

template <typename... Args>
void fatal(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) {
    default_logger().log(Level::Fatal, "core", std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
}

class CategoryLogger {
public:
    explicit CategoryLogger(std::string category, Logger& logger = default_logger())
        : category_(std::move(category)), logger_(&logger) {}

    std::string_view category() const noexcept { return category_; }

    template <typename... Args>
    void trace(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) const {
        logger_->log(Level::Trace, category_, std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
    }

    template <typename... Args>
    void debug(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) const {
        logger_->log(Level::Debug, category_, std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
    }

    template <typename... Args>
    void info(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) const {
        logger_->log(Level::Info, category_, std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
    }

    template <typename... Args>
    void warn(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) const {
        logger_->log(Level::Warn, category_, std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
    }

    template <typename... Args>
    void error(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) const {
        logger_->log(Level::Error, category_, std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
    }

    template <typename... Args>
    void fatal(FormatWithLocation<std::type_identity_t<Args>...> fmt, Args&&... args) const {
        logger_->log(Level::Fatal, category_, std::format(fmt.fmt, std::forward<Args>(args)...), fmt.loc);
    }

private:
    std::string category_;
    Logger* logger_;
};

} // namespace vx::log
