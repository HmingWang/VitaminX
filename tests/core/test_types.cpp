import std;
import vx.core;
import vx.test;

using namespace vx::literals;

namespace {

struct EntityTag {};
struct TextureTag {};

using EntityHandle = vx::Handle<EntityTag>;
using TextureHandle = vx::Handle<TextureTag>;

enum class RenderFlags : vx::u32 {
    None = 0,
    Visible = 1u << 0,
    CastShadow = 1u << 1,
    ReceiveShadow = 1u << 2,
    Transparent = 1u << 3,
};

static_assert(vx::kib(2) == 2048);
static_assert(vx::mib(1) == 1024 * 1024);
static_assert(vx::gib(1) == 1024ull * 1024ull * 1024ull);

static_assert(!EntityHandle::invalid().is_valid());
static_assert(EntityHandle::make(42, 3).index() == 42);
static_assert(EntityHandle::make(42, 3).generation() == 3);
static_assert(EntityHandle::make(42, 3).is_valid());

static_assert("VitaminX"_h32 == vx::fnv1a_32("VitaminX"));
static_assert("VitaminX"_h64 == vx::fnv1a_64("VitaminX"));
static_assert(vx::StringHash{"player"} == vx::StringHash{"player"_h64});

const vx::test::TestRegistrar t_handle{"types", "handle_and_hash", [] {
    EntityHandle invalid;
    vx::test::expect_false(invalid.is_valid());
    vx::test::expect_false(static_cast<bool>(invalid));
    vx::test::expect_eq(invalid.raw(), vx::u64{0});

    const auto h1 = EntityHandle::make(7, 1);
    const auto h2 = EntityHandle::make(7, 2);
    const auto h1_copy = EntityHandle::from_raw(h1.raw());

    vx::test::expect_true(h1.is_valid());
    vx::test::expect_eq(h1.index(), vx::u32{7});
    vx::test::expect_eq(h1.generation(), vx::u32{1});
    vx::test::expect_eq(h1, h1_copy);
    vx::test::expect_ne(h1, h2);
    vx::test::expect_lt(h1, h2);

    std::unordered_map<EntityHandle, std::string> names;
    names.emplace(h1, "hero");
    names.emplace(h2, "respawned_hero");
    vx::test::expect_eq(names.at(h1), std::string{"hero"});
    vx::test::expect_eq(names.at(h2), std::string{"respawned_hero"});

    std::unordered_map<vx::StringHash, int> hashes;
    hashes.emplace(vx::StringHash{"alpha"}, 1);
    hashes.emplace(vx::StringHash{"beta"}, 2);
    vx::test::expect_eq(hashes.at(vx::StringHash{"alpha"}), 1);
    vx::test::expect_eq(hashes.at(vx::StringHash{"beta"}), 2);
}};

const vx::test::TestRegistrar t_flags{"types", "flags_operations", [] {
    vx::Flags<RenderFlags> f;
    vx::test::expect_true(f.empty());
    vx::test::expect_false(static_cast<bool>(f));

    f.set(RenderFlags::Visible).set(RenderFlags::CastShadow);
    vx::test::expect_false(f.empty());
    vx::test::expect_true(f.has(RenderFlags::Visible));
    vx::test::expect_true(f.has(RenderFlags::CastShadow));
    vx::test::expect_false(f.has(RenderFlags::Transparent));

    vx::Flags<RenderFlags> query = vx::Flags<RenderFlags>{RenderFlags::Transparent} | RenderFlags::Visible;
    vx::test::expect_true(f.has_any(query));

    f.toggle(RenderFlags::Transparent);
    vx::test::expect_true(f.has(RenderFlags::Transparent));
    f.clear(RenderFlags::CastShadow);
    vx::test::expect_false(f.has(RenderFlags::CastShadow));

    auto combined = vx::Flags<RenderFlags>{RenderFlags::Visible} | RenderFlags::ReceiveShadow;
    auto intersected = combined & RenderFlags::Visible;
    vx::test::expect_eq(intersected, vx::Flags<RenderFlags>{RenderFlags::Visible});
}};

const vx::test::TestRegistrar t_scope_exit{"types", "scope_exit", [] {
    int counter = 0;
    {
        auto guard = vx::make_scope_exit([&] { counter += 10; });
        vx::test::expect_eq(counter, 0);
    }
    vx::test::expect_eq(counter, 10);

    {
        auto guard = vx::make_scope_exit([&] { counter += 100; });
        guard.dismiss();
    }
    vx::test::expect_eq(counter, 10);

    {
        auto g1 = vx::make_scope_exit([&] { counter += 1; });
        auto g2 = std::move(g1);
        (void)g2;
    }
    vx::test::expect_eq(counter, 11);
}};

const vx::test::TestRegistrar t_overloaded{"types", "overloaded_visit", [] {
    using Value = std::variant<int, double, std::string>;
    auto classify = vx::Overloaded{
        [](int v) { return std::format("int:{}", v); },
        [](double v) { return std::format("double:{:.1f}", v); },
        [](const std::string& v) { return std::format("str:{}", v); },
    };

    vx::test::expect_eq(std::visit(classify, Value{42}), std::string{"int:42"});
    vx::test::expect_eq(std::visit(classify, Value{3.5}), std::string{"double:3.5"});
    vx::test::expect_eq(std::visit(classify, Value{std::string{"vx"}}), std::string{"str:vx"});
}};

const vx::test::TestRegistrar t_string_hash{"types", "string_hash_collision_sanity", [] {
    constexpr auto h1 = "vx.core.types"_h64;
    constexpr auto h2 = "vx.core.error"_h64;
    constexpr auto h3 = "vx.core.memory"_h64;
    vx::test::expect_ne(h1, h2);
    vx::test::expect_ne(h2, h3);
    vx::test::expect_ne(h1, h3);
    vx::test::expect_eq(vx::fnv1a_32(""), vx::u32{2166136261u});
}};

} // namespace
