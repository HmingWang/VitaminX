// ============================================================================
// 模块：vx.io（二进制序列化、JSON 与虚拟文件系统）
// 功能：提供端序可控的二进制读写流、RFC 8259 JSON 解析/序列化以及
//       支持物理目录与内存挂载点的统一虚拟文件系统（VFS）。
// 子分区：
//   :binary — ByteWriter/ByteReader（Little/Big Endian 二进制读写）
//   :json   — JsonValue、parse_json()、dump_json()
//   :vfs    — IMountPoint、PhysicalMount、MemoryMount、VirtualFileSystem
//   :pak    — 纯 C++23 LZ77 编解码、FNV-1a 校验、.vxpak 构建器（PakBuilder）与只读 PakMount
// 依赖：vx.core
// 用法：
//   import vx.io;
//   auto cfg = vx::io::parse_json(R"({"width":1280,"height":720})");
//   vx::io::VirtualFileSystem vfs;
//   vfs.mount("/mem", std::make_shared<vx::io::MemoryMount>());
// ============================================================================
export module vx.io;

export import :binary;
export import :json;
export import :vfs;
export import :pak;
