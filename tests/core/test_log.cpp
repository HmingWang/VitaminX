import std;
import vx.core;
import vx.test;

namespace {

const vx::test::TestRegistrar t_memory_sink{"log", "memory_sink_and_filtering", [] {
    vx::log::Logger logger;
    auto sink = std::make_shared<vx::log::MemorySink>(4);
    logger.add_sink(sink);
    logger.set_level(vx::log::Level::Info);

    vx::log::CategoryLogger cat("audio", logger);
    cat.trace("ignored trace");
    cat.debug("ignored debug");
    cat.info("hello {}", 123);
    cat.warn("warning line");

    const auto recs = sink->records();
    vx::test::require_true(recs.size() == 2, "Expected exactly 2 filtered log records");
    vx::test::expect_eq(recs[0].category, std::string{"audio"});
    vx::test::expect_eq(recs[0].message, std::string{"hello 123"});
    vx::test::expect_eq(recs[0].level, vx::log::Level::Info);
    vx::test::expect_true(std::string_view{recs[0].location.file_name()}.find("test_log.cpp") != std::string_view::npos);
    vx::test::expect_eq(recs[1].level, vx::log::Level::Warn);

    // 验证有界环形缓冲淘汰行为
    cat.info("m1");
    cat.info("m2");
    cat.info("m3");
    vx::test::expect_eq(sink->count(), vx::usize{4});
    vx::test::expect_eq(sink->records().back().message, std::string{"m3"});
}};

const vx::test::TestRegistrar t_file_sink{"log", "file_sink_write_and_read", [] {
    const auto path = std::filesystem::temp_directory_path() / "vitaminx_test_log.txt";
    const auto cleanup = vx::make_scope_exit([&] {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    });

    {
        vx::log::Logger logger;
        auto sink = std::make_shared<vx::log::FileSink>(path);
        vx::test::require_true(sink->is_open(), "FileSink failed to open temp file");
        logger.add_sink(sink);

        vx::log::CategoryLogger cat("io", logger);
        cat.info("persisted value = {}", 42);
        logger.flush();
    }

    std::ifstream in(path);
    vx::test::require_true(in.is_open(), "Failed to reopen temp log file");
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    vx::test::expect_true(content.find("persisted value = 42") != std::string::npos);
    vx::test::expect_true(content.find("[io]") != std::string::npos);
}};

const vx::test::TestRegistrar t_multithread{"log", "concurrent_logging_stress", [] {
    vx::log::Logger logger;
    auto sink = std::make_shared<vx::log::MemorySink>(512);
    logger.add_sink(sink);

    constexpr int kThreads = 4;
    constexpr int kPerThread = 100;
    std::vector<std::jthread> threads;
    threads.reserve(kThreads);

    for (int t = 0; t < kThreads; ++t) {
        threads.emplace_back([&logger, t] {
            vx::log::CategoryLogger cat("mt", logger);
            for (int i = 0; i < kPerThread; ++i) {
                cat.info("t={} i={}", t, i);
            }
        });
    }
    threads.clear();

    vx::test::expect_eq(sink->count(), vx::usize{kThreads * kPerThread});
}};

} // namespace
