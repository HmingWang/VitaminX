import std;
import vx.core;
import vx.containers;
import vx.test;

namespace {

const vx::test::TestRegistrar t_bitset{"bit_set", "ops_iteration_and_tail_mask", [] {
    vx::BitSet a(130, false);
    vx::test::expect_true(a.none());
    vx::test::expect_eq(a.count(), vx::usize{0});

    a.set(0);
    a.set(63);
    a.set(64);
    a.set(129);
    vx::test::expect_eq(a.count(), vx::usize{4});
    vx::test::expect_true(a.test(64));
    vx::test::expect_false(a.test(65));

    // 遍历所有已置位的比特索引
    std::vector<vx::usize> bits;
    for (auto it = a.find_first_set(); it.has_value(); it = a.find_next_set(*it)) {
        bits.push_back(*it);
    }
    vx::test::require_true(bits.size() == 4, "Expected 4 set bits");
    vx::test::expect_eq(bits[0], vx::usize{0});
    vx::test::expect_eq(bits[1], vx::usize{63});
    vx::test::expect_eq(bits[2], vx::usize{64});
    vx::test::expect_eq(bits[3], vx::usize{129});

    vx::BitSet full(70, true);
    vx::test::expect_true(full.all());
    vx::test::expect_eq(full.count(), vx::usize{70});
    full.resize(130, false);
    vx::test::expect_eq(full.count(), vx::usize{70});
    vx::test::expect_false(full.test(70));

    vx::BitSet sub(130, false);
    sub.set(0);
    sub.set(64);
    vx::test::expect_true(sub.is_subset_of(a));
    vx::test::expect_false(a.is_subset_of(sub));

    const auto x = a ^ sub;
    vx::test::expect_eq(x.count(), vx::usize{2});
    vx::test::expect_eq(a & sub, sub);
    vx::test::expect_eq((a | sub), a);
}};

} // namespace
