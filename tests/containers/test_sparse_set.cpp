import std;
import vx.core;
import vx.containers;
import vx.test;

namespace {

const vx::test::TestRegistrar t_basic{"sparse_set", "insert_find_erase_and_pages", [] {
    vx::SparseSet<std::string> set;
    vx::test::expect_true(set.empty());
    vx::test::expect_false(set.contains(10));

    // 跨多个分页插入元素
    set.emplace(5, "five");
    set.emplace(1024 + 7, "page1");
    set.emplace(3000, "page2");

    vx::test::expect_eq(set.size(), vx::usize{3});
    vx::test::expect_true(set.contains(5));
    vx::test::expect_true(set.contains(1031));
    vx::test::expect_eq(set.get(1031), std::string{"page1"});

    // try_emplace 不应覆盖已存在的键
    auto [ref, inserted] = set.try_emplace(5, "ignored");
    vx::test::expect_false(inserted);
    vx::test::expect_eq(ref, std::string{"five"});

    // emplace 会覆盖已存在的键
    set.emplace(5, "FIVE");
    vx::test::expect_eq(set.get(5), std::string{"FIVE"});

    // swap_dense 交换后稀疏索引映射必须保持一致
    set.swap_dense(0, 2);
    vx::test::expect_eq(set.get(5), std::string{"FIVE"});
    vx::test::expect_eq(set.get(3000), std::string{"page2"});

    // 删除中间元素（内部与尾部交换）
    vx::test::expect_true(set.erase(1031));
    vx::test::expect_false(set.erase(1031));
    vx::test::expect_false(set.contains(1031));
    vx::test::expect_eq(set.size(), vx::usize{2});
    vx::test::expect_eq(set.get(5), std::string{"FIVE"});
    vx::test::expect_eq(set.get(3000), std::string{"page2"});

    set.clear();
    vx::test::expect_true(set.empty());
    vx::test::expect_true(set.find(5) == nullptr);
}};

} // namespace
