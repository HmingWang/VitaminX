module vx.test;

import std;
import vx.core;

namespace vx::test {

namespace {

struct TestCase {
    std::string suite;
    std::string name;
    TestFn fn;

    std::string full_name() const {
        return std::format("{}.{}", suite, name);
    }
};

struct TestSkip { std::string reason; };

struct TestAbort final : std::runtime_error {
    using std::runtime_error::runtime_error;
};

std::vector<TestCase>& registry() {
    static std::vector<TestCase> cases;
    return cases;
}

thread_local std::vector<TestFailure>* g_current_failures = nullptr;

std::string_view basename(std::string_view path) noexcept {
    const auto pos = path.find_last_of("/\\");
    return pos == std::string_view::npos ? path : path.substr(pos + 1);
}

} // namespace

[[noreturn]] void skip_current_test(std::string reason) {
    throw TestSkip{std::move(reason)};
}

void register_test(std::string suite, std::string name, TestFn fn) {
    registry().push_back(TestCase{std::move(suite), std::move(name), std::move(fn)});
}

void record_failure(std::string message, std::source_location loc) {
    if (g_current_failures) {
        g_current_failures->push_back(TestFailure{std::move(message), loc});
    } else {
        std::println(std::cerr, "[FAIL] {} ({}:{})", message, basename(loc.file_name()), loc.line());
    }
}

[[noreturn]] void abort_current_test(std::string message, std::source_location loc) {
    record_failure(message, loc);
    throw TestAbort(message);
}

int run_all(int argc, char** argv) {
    std::string filter;
    bool list_only = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg == "--list") {
            list_only = true;
        } else if (arg.starts_with("--filter=")) {
            filter = std::string{arg.substr(9)};
        }
    }

    auto& cases = registry();
    std::vector<const TestCase*> selected;
    selected.reserve(cases.size());

    for (const auto& tc : cases) {
        if (filter.empty() || tc.full_name().find(filter) != std::string::npos) {
            selected.push_back(&tc);
        }
    }

    if (list_only) {
        for (const auto* tc : selected) {
            std::println("{}", tc->full_name());
        }
        return 0;
    }

    std::println("[TEST] Running {} test(s)...", selected.size());
    usize passed = 0;
    usize failed = 0;
    usize skipped = 0;
    time::Stopwatch total_sw;
    total_sw.start();

    for (const auto* tc : selected) {
        const std::string full = tc->full_name();
        std::println("[RUN ] {}", full);

        std::vector<TestFailure> failures;
        g_current_failures = &failures;
        const auto reset_ctx = make_scope_exit([] { g_current_failures = nullptr; });

        time::Stopwatch sw;
        sw.start();
        try {
            tc->fn();
        } catch (const TestSkip& skip) {
            if (failures.empty()) {
                ++skipped;
                std::println("[SKIP] {} ({})", full, skip.reason);
                continue;
            }
        } catch (const TestAbort&) {
            // 失败信息已由 abort_current_test 记录
        } catch (const std::exception& ex) {
            record_failure(std::format("Unhandled std::exception: {}", ex.what()));
        } catch (...) {
            record_failure("Unhandled unknown exception");
        }
        sw.stop();

        if (failures.empty()) {
            ++passed;
            std::println("[PASS] {} ({:.3f} ms)", full, sw.elapsed().milliseconds());
        } else {
            ++failed;
            std::println("[FAIL] {} ({:.3f} ms)", full, sw.elapsed().milliseconds());
            for (const auto& f : failures) {
                std::println("       -> {} ({}:{})",
                             f.message, basename(f.location.file_name()), f.location.line());
            }
        }
    }

    total_sw.stop();
    std::println("[DONE] {} passed, {} failed, {} skipped, {} total ({:.3f} ms)",
                 passed, failed, skipped, selected.size(), total_sw.elapsed().milliseconds());

    if (failed != 0) return 1;
    return skipped != 0 && passed == 0 ? 77 : 0;
}

} // namespace vx::test
