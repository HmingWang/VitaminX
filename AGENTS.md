# VitaminX 项目开发与验证规则

## 构建与验证规则
- 使用项目脚本构建与测试，避免裸跑 `cmake --build`。
- Windows 常规修改验证仅执行 `msvc-debug`。
  ```powershell
  pwsh -NoProfile -File scripts/build.ps1 -Preset msvc-debug -Test
  ```
- macOS 常规修改验证仅执行 `macos-clang-debug`，使用以下命令或等效的 `pwsh -NoProfile -File scripts/build.ps1 -Preset macos-clang-debug -Test`。
  ```bash
  bash scripts/build.sh --preset macos-clang-debug --test
  ```
- 仅在需要时补充运行 Debug 无头冒烟验证；**不要**在常规验证中等待或执行 `msvc-release`，除非用户明确要求 Release 构建、打包或基准测试。
- 构建与测试必须保持零警告、零失败。

## 语言与模块注释规范
- 所有代码注释、文档以及对用户的回复统一使用中文。
- 每个 `.cppm` 模块文件顶部注释必须写明：`功能：`、`核心接口：`（聚合主模块可用 `子分区：`）、`用法：`。

## 技术栈与架构约束
- 使用纯 C++23 模块（`import std;`），始终保持 Windows / macOS / Linux 跨平台兼容性。
- 严格零警告：MSVC `/W4 /WX`，Clang/GCC `-Wall -Wextra -Wpedantic -Werror`。
- Vulkan 必须使用 C++ 版本 Vulkan-Hpp（`import vulkan;`），禁止直接使用原始 C Vulkan API。
- 窗口层使用 GLFW（不引入 SDL3 依赖），编辑器/调试 UI 使用 Dear ImGui。
- 第三方头文件必须严格隔离在 `.cpp` 文件的 Global Module Fragment 中，避免污染 `.cppm` 模块接口。

## Git 提交与推送规范
- 每完成并通过验证一个阶段后，自动执行 `git commit` 与普通 `git push origin main`。
- 严禁执行 force push（`--force` / `--force-with-lease`）。
- 不要提交 `build/`、`*.glb`、`editor_scene.json`、`*.ini` 等构建产物或本地忽略文件。
