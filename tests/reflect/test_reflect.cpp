import std;
import vx.core;
import vx.reflect;
import vx.test;

namespace {

struct PlayerStats {
    vx::i32 hp{100};
    vx::f32 speed{5.5f};
    std::string name{"Hero"};

    vx::f32 effective_speed() const noexcept { return speed * 2.0f; }
};

static_assert(vx::reflect::type_id<PlayerStats>().is_valid());
static_assert(vx::reflect::type_id<PlayerStats>() == vx::reflect::type_id<PlayerStats>());
static_assert(vx::reflect::type_id<vx::i32>() != vx::reflect::type_id<vx::f32>());
static_assert(vx::reflect::deduce_property_kind<vx::i32>() == vx::reflect::PropertyKind::Int32);
static_assert(vx::reflect::deduce_property_kind<std::string>() == vx::reflect::PropertyKind::String);

const vx::test::TestRegistrar t_reflect{"reflect", "type_id_registry_and_properties", [] {
    const auto name = vx::reflect::type_name<PlayerStats>();
    vx::test::expect_true(name.find("PlayerStats") != std::string_view::npos);
    vx::test::expect_false(name.starts_with("struct "));

    vx::reflect::TypeRegistry registry;
    registry.register_type<PlayerStats>("PlayerStats")
        .property("hp", &PlayerStats::hp)
        .property<vx::f32>("speed",
                           [](const PlayerStats& p) { return p.speed; },
                           [](PlayerStats& p, vx::f32 v) { p.speed = v; })
        .property("name", &PlayerStats::name)
        .read_only_property<vx::f32>("effective_speed",
                                     [](const PlayerStats& p) { return p.effective_speed(); });

    const auto* info = registry.find<PlayerStats>();
    vx::test::require_true(info != nullptr, "PlayerStats should be registered");
    vx::test::expect_eq(registry.find("PlayerStats"), info);
    vx::test::expect_eq(info->size, sizeof(PlayerStats));
    vx::test::expect_eq(info->properties.size(), vx::usize{4});

    PlayerStats player;
    const auto* hp_prop = info->find_property("hp");
    vx::test::require_true(hp_prop != nullptr);
    vx::test::expect_eq(hp_prop->kind, vx::reflect::PropertyKind::Int32);
    vx::test::expect_eq(*hp_prop->get_as<vx::i32>(&player), vx::i32{100});
    vx::test::expect_ok(hp_prop->set_as<vx::i32>(&player, 75));
    vx::test::expect_eq(player.hp, vx::i32{75});
    vx::test::expect_err(hp_prop->set_as<vx::f32>(&player, 1.0f), vx::ErrorCode::InvalidArgument);

    const auto* speed_prop = info->find_property("speed");
    vx::test::require_true(speed_prop != nullptr);
    vx::test::expect_ok(speed_prop->set_as<vx::f32>(&player, 8.0f));
    vx::test::expect_near(*speed_prop->get_as<vx::f32>(&player), 8.0);

    const auto* eff_prop = info->find_property("effective_speed");
    vx::test::require_true(eff_prop != nullptr);
    vx::test::expect_true(eff_prop->is_read_only);
    vx::test::expect_near(*eff_prop->get_as<vx::f32>(&player), 16.0);
    vx::test::expect_err(eff_prop->set_as<vx::f32>(&player, 1.0f), vx::ErrorCode::Unsupported);

    // 通过反射元数据默认构造实例
    auto created = info->construct_default();
    const auto& default_player = std::any_cast<const PlayerStats&>(created);
    vx::test::expect_eq(default_player.hp, vx::i32{100});
    vx::test::expect_eq(default_player.name, std::string{"Hero"});

    // 校验 TypeId 可作为 unordered_map 键
    std::unordered_map<vx::reflect::TypeId, int> id_map;
    id_map.emplace(vx::reflect::type_id<PlayerStats>(), 1);
    vx::test::expect_eq(id_map.at(info->id), 1);

    registry.clear();
    vx::test::expect_true(registry.all_types().empty());
}};

} // namespace
