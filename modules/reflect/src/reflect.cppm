// ============================================================================
// 模块：vx.reflect（轻量级编译期类型标识与运行时反射）
// 功能：在无宏、无外部代码生成的前提下，利用 C++20/23 source_location 提取
//       类型名与 FNV-1a TypeId，并提供支持成员/Getter-Setter 的 TypeRegistry。
// 子分区：
//   :type_id  — 编译期 type_name<T>()、TypeId 与 type_id<T>()
//   :registry — PropertyKind、PropertyInfo、TypeInfo、TypeBuilder<T>、TypeRegistry
// 依赖：vx.core
// 用法：
//   import vx.reflect;
//   struct Player { int hp{100}; };
//   auto& reg = vx::reflect::TypeRegistry::global();
//   reg.register_type<Player>().property("hp", &Player::hp);
// ============================================================================
export module vx.reflect;

export import :type_id;
export import :registry;
