// ============================================================================
// 模块：vx.text（文本处理与字符串驻留）
// 功能：提供常用的零拷贝字符串裁剪/切分工具、严格数值解析、
//       RFC 3629 UTF-8 编解码验证以及线程安全的字符串驻留池。
// 子分区：
//   :string_utils — trim/split/join/大小写转换/替换与严格 from_chars 数值解析
//   :utf8         — UTF-8 解码、合法性校验、码点计数与 UTF-8/UTF-32 互转
//   :intern       — StringId 与线程安全 StringInterner（O(1) 标识比较）
// 依赖：vx.core
// 用法：
//   import vx.text;
//   auto parts = vx::text::split(vx::text::trim(" a, b, c "), ',', true);
//   auto id = vx::text::StringInterner::global().intern("AlbedoTex");
// ============================================================================
export module vx.text;

export import :string_utils;
export import :utf8;
export import :intern;
