import std;
import vx.core;
import vx.test;

namespace {

vx::Result<int> divide(int a, int b) {
    if (b == 0) {
        return vx::err(vx::ErrorCode::InvalidArgument, "division by zero");
    }
    return a / b;
}

vx::Status check_positive(int v) {
    if (v <= 0) {
        return vx::err(vx::ErrorCode::OutOfRange, "value must be positive");
    }
    return vx::ok();
}

int g_assert_hits = 0;
std::string g_last_assert_msg;

void test_assert_handler(std::string_view message, std::source_location) {
    ++g_assert_hits;
    g_last_assert_msg = std::string{message};
}

const vx::test::TestRegistrar t_result{"error", "result_and_monadic", [] {
    const auto r1 = divide(20, 4);
    vx::test::expect_ok(r1);
    vx::test::expect_eq(r1.value(), 5);

    const auto r2 = divide(10, 0);
    vx::test::expect_err(r2, vx::ErrorCode::InvalidArgument);
    vx::test::expect_true(r2.error().format().find("InvalidArgument") != std::string::npos);
    vx::test::expect_true(r2.error().format().find("division by zero") != std::string::npos);

    const auto chained = divide(24, 3)
                             .transform([](int v) { return v * 2; })
                             .and_then([](int v) { return divide(v, 4); });
    vx::test::expect_ok(chained);
    vx::test::expect_eq(chained.value(), 4);

    const auto failed_chain = divide(24, 0).transform([](int v) { return v * 2; });
    vx::test::expect_err(failed_chain, vx::ErrorCode::InvalidArgument);
}};

const vx::test::TestRegistrar t_status{"error", "status_ok_and_err", [] {
    vx::test::expect_ok(check_positive(5));
    vx::test::expect_err(check_positive(-1), vx::ErrorCode::OutOfRange);
}};

const vx::test::TestRegistrar t_ensure{"error", "ensure_custom_handler", [] {
    auto* prev = vx::get_assert_handler();
    const auto restore = vx::make_scope_exit([prev] { vx::set_assert_handler(prev); });

    g_assert_hits = 0;
    g_last_assert_msg.clear();
    vx::set_assert_handler(&test_assert_handler);

    vx::ensure(true, "should not fire");
    vx::test::expect_eq(g_assert_hits, 0);

    vx::ensure(false, "custom invariant violated");
    vx::test::expect_eq(g_assert_hits, 1);
    vx::test::expect_eq(g_last_assert_msg, std::string{"custom invariant violated"});
}};

} // namespace
