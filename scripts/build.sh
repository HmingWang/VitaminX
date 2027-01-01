#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO_ROOT"

UNAME_S="$(uname -s)"
if [[ "$UNAME_S" == "Darwin" ]]; then
    PRESET="macos-clang-debug"
else
    PRESET="linux-clang-debug"
fi

RUN_TEST=0
CLEAN=0
RUN_DEMO=0
CAPTURE_JUMP=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --preset)
            PRESET="${2:-}"
            shift 2
            ;;
        --test)
            RUN_TEST=1
            shift
            ;;
        --clean)
            CLEAN=1
            shift
            ;;
        --capture-jump)
            CAPTURE_JUMP=1
            shift
            ;;
        --run-demo)
            RUN_DEMO=1
            shift
            ;;
        -h|--help)
            echo "Usage: $0 [--preset <name>] [--clean] [--test] [--capture-jump] [--run-demo]"
            exit 0
            ;;
        *)
            echo "[VitaminX] Unknown option: $1" >&2
            exit 1
            ;;
    esac
done

# 在 macOS 上优先使用 Homebrew LLVM，以便开箱即用地支持 `import std;`。
if [[ "$UNAME_S" == "Darwin" ]] && command -v brew >/dev/null 2>&1; then
    LLVM_PREFIX="$(brew --prefix llvm 2>/dev/null || true)"
    if [[ -n "$LLVM_PREFIX" && -d "$LLVM_PREFIX/bin" ]]; then
        export PATH="$LLVM_PREFIX/bin:$PATH"
        export CPPFLAGS="-I$LLVM_PREFIX/include ${CPPFLAGS:-}"
        echo "[VitaminX] Using Homebrew LLVM from: $LLVM_PREFIX"
    fi
fi

BUILD_DIR="$REPO_ROOT/build/$PRESET"
if [[ $CLEAN -eq 1 && -d "$BUILD_DIR" ]]; then
    echo "[VitaminX] Cleaning $BUILD_DIR"
    rm -rf "$BUILD_DIR"
fi

echo "[VitaminX] Configuring preset '$PRESET'..."
cmake --preset "$PRESET"

echo "[VitaminX] Building preset '$PRESET'..."
cmake --build --preset "$PRESET"

if [[ -f "$BUILD_DIR/compile_commands.json" ]]; then
    mkdir -p "$REPO_ROOT/build"
    # 编辑器可能已将公共编译数据库链接到当前预设，避免复制到自身或覆盖其他预设。
    if [[ ! "$BUILD_DIR/compile_commands.json" -ef "$REPO_ROOT/build/compile_commands.json" ]]; then
        if [[ -L "$REPO_ROOT/build/compile_commands.json" ]]; then
            ln -sfn "$PRESET/compile_commands.json" "$REPO_ROOT/build/compile_commands.json"
        else
            cp "$BUILD_DIR/compile_commands.json" "$REPO_ROOT/build/compile_commands.json"
        fi
    fi
    echo "[VitaminX] Updated $REPO_ROOT/build/compile_commands.json"
fi

if [[ $RUN_TEST -eq 1 ]]; then
    echo "[VitaminX] Running tests for preset '$PRESET'..."
    ctest --preset "$PRESET" --output-on-failure --no-tests=error
fi

if [[ $CAPTURE_JUMP -eq 1 ]]; then
    OUTPUT="$(mktemp -d "$BUILD_DIR/jump.XXXXXX")"
    echo "[VitaminX] 跳跃验证输出目录 $OUTPUT"
    "$BUILD_DIR/bin/vx_editor" "--capture-jump=$OUTPUT" 2>&1 | tee "$OUTPUT/editor.log"
    if grep -Eq 'VUID-|Validation Error|\[ERROR\]' "$OUTPUT/editor.log"; then
        echo "[VitaminX] 跳跃验证出现渲染错误" >&2
        exit 1
    fi
    for ((i=0; i<60; i++)); do
        printf -v frame '%s/jump-%03d.png' "$OUTPUT" "$i"
        if [[ ! -s "$frame" ]]; then
            echo "[VitaminX] 缺少截图 $frame" >&2
            exit 1
        fi
    done
fi

if [[ $RUN_DEMO -eq 1 ]]; then
    DEMO_BIN="$BUILD_DIR/examples/vx_core_demo"
    if [[ ! -x "$DEMO_BIN" ]]; then
        echo "[VitaminX] Demo executable not found: $DEMO_BIN" >&2
        exit 1
    fi
    echo "[VitaminX] Running demo: $DEMO_BIN"
    "$DEMO_BIN"
fi
