module vx.core;

import std;
import :log;

namespace vx::log {

namespace {

std::string_view basename(std::string_view path) noexcept {
    const auto pos = path.find_last_of("/\\");
    return pos == std::string_view::npos ? path : path.substr(pos + 1);
}

std::string_view ansi_color(Level lvl) noexcept {
    switch (lvl) {
    case Level::Trace: return "\x1b[90m";
    case Level::Debug: return "\x1b[36m";
    case Level::Info: return "\x1b[32m";
    case Level::Warn: return "\x1b[33m";
    case Level::Error: return "\x1b[31m";
    case Level::Fatal: return "\x1b[1;31m";
    case Level::Off: return "";
    }
    return "";
}

std::string format_record(const Record& record, bool color) {
    const f64 secs = record.timestamp.seconds();
    const std::string_view file = basename(record.location.file_name());
    if (color) {
        return std::format("[{:8.3f}] {}[{:<5}]\x1b[0m [{}] {} ({}:{})",
                           secs, ansi_color(record.level), level_name(record.level),
                           record.category, record.message, file, record.location.line());
    }
    return std::format("[{:8.3f}] [{:<5}] [{}] [t:{:04x}] {} ({}:{})",
                       secs, level_name(record.level), record.category,
                       record.thread_hash & 0xFFFFu, record.message, file, record.location.line());
}

} // namespace

void ConsoleSink::write(const Record& record) {
    std::ostream& stream = (record.level >= Level::Warn) ? std::cerr : std::cout;
    const std::string line = format_record(record, use_color_);
    std::println(stream, "{}", line);
}

void ConsoleSink::flush() {
    std::cout.flush();
    std::cerr.flush();
}

FileSink::FileSink(const std::filesystem::path& path)
    : file_(path, std::ios::out | std::ios::trunc) {}

FileSink::~FileSink() {
    if (file_.is_open()) {
        file_.flush();
        file_.close();
    }
}

void FileSink::write(const Record& record) {
    if (!file_.is_open()) {
        return;
    }
    file_ << format_record(record, false) << '\n';
    if (record.level >= Level::Error) {
        file_.flush();
    }
}

void FileSink::flush() {
    if (file_.is_open()) {
        file_.flush();
    }
}

void MemorySink::write(const Record& record) {
    std::lock_guard lock(mutex_);
    if (buffer_.size() >= max_records_) {
        buffer_.pop_front();
    }
    buffer_.push_back(record);
}

std::vector<Record> MemorySink::records() const {
    std::lock_guard lock(mutex_);
    return {buffer_.begin(), buffer_.end()};
}

usize MemorySink::count() const {
    std::lock_guard lock(mutex_);
    return buffer_.size();
}

void MemorySink::clear() {
    std::lock_guard lock(mutex_);
    buffer_.clear();
}

void Logger::add_sink(std::shared_ptr<ISink> sink) {
    if (!sink) {
        return;
    }
    std::lock_guard lock(mutex_);
    sinks_.push_back(std::move(sink));
}

void Logger::clear_sinks() {
    std::lock_guard lock(mutex_);
    sinks_.clear();
}

void Logger::flush() {
    std::lock_guard lock(mutex_);
    for (auto& sink : sinks_) {
        sink->flush();
    }
}

void Logger::log(Level lvl, std::string_view category, std::string message, std::source_location loc) {
    const Level min_lvl = min_level_.load(std::memory_order_acquire);
    if (lvl < min_lvl || min_lvl == Level::Off || lvl == Level::Off) {
        return;
    }

    Record record;
    record.level = lvl;
    record.category = std::string{category};
    record.message = std::move(message);
    record.location = loc;
    record.timestamp = time::Clock::since_start();
    record.thread_hash = std::hash<std::thread::id>{}(std::this_thread::get_id());

    std::lock_guard lock(mutex_);
    for (auto& sink : sinks_) {
        sink->write(record);
    }
}

Logger& default_logger() {
    static Logger instance;
    static const bool initialized = [] {
        instance.add_sink(std::make_shared<ConsoleSink>(true));
        return true;
    }();
    (void)initialized;
    return instance;
}

} // namespace vx::log
