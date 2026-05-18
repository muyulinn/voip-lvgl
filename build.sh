#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

ARCH=$(uname -m)
OS=$(uname -s)
BUILD_DIR="$SCRIPT_DIR/build"
BUILD_TYPE="${BUILD_TYPE:-Release}"

# Windows (MSYS2/MinGW) detection
EXE_SUFFIX=""
CMAKE_GEN_OPTS=""
case "$OS" in
    MINGW*|MSYS*|CYGWIN*)
        EXE_SUFFIX=".exe"
        CMAKE_GEN_OPTS="-G Ninja"
        ;;
esac

# ── 颜色输出 ──────────────────────────────────────────────────────────────────
RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; NC='\033[0m'
info()  { echo -e "${GREEN}[INFO]${NC}  $*"; }
warn()  { echo -e "${YELLOW}[WARN]${NC}  $*"; }
error() { echo -e "${RED}[ERROR]${NC} $*" >&2; exit 1; }

# ── 环境检测 ──────────────────────────────────────────────────────────────────
info "平台: $(uname -s) / $ARCH"

command -v cmake      >/dev/null 2>&1 || error "未找到 cmake，请先安装"
command -v pkg-config >/dev/null 2>&1 || error "未找到 pkg-config，请先安装"
command -v g++        >/dev/null 2>&1 || command -v c++ >/dev/null 2>&1 \
    || error "未找到 C++ 编译器"

info "cmake:      $(cmake --version | head -1)"
info "编译器:     $(c++ --version 2>/dev/null | head -1 || g++ --version | head -1)"

if ! pkg-config --exists libpjproject 2>/dev/null; then
    warn "未检测到 libpjproject，尝试安装..."
    if command -v apt-get >/dev/null 2>&1; then
        sudo apt-get install -y libpjproject-dev
    elif command -v brew >/dev/null 2>&1; then
        brew install pjsip
    else
        error "请手动安装 libpjproject-dev 后重试"
    fi
fi
info "libpjproject: $(pkg-config --modversion libpjproject)"

# ── Clean ─────────────────────────────────────────────────────────────────────
if [ -d "$BUILD_DIR" ]; then
    info "清理旧构建目录..."
    rm -rf "$BUILD_DIR"
fi

# ── Build ─────────────────────────────────────────────────────────────────────
info "配置 (BUILD_TYPE=$BUILD_TYPE)..."
cmake -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE="$BUILD_TYPE" $CMAKE_GEN_OPTS

# ── x86_64 上删除 LVGL ARM 汇编文件（Helium/NEON），重扫 glob ────────────────
LVGL_SRC="$BUILD_DIR/_deps/lvgl-src/src"
LVGL_CUSTOM_CMAKE="$BUILD_DIR/_deps/lvgl-src/env_support/cmake/custom.cmake"
if [ "$ARCH" = "x86_64" ] && [ -d "$LVGL_SRC" ]; then
    NEED_RECONFIGURE=false

    S_FILES=$(find "$LVGL_SRC" -name "*.S" 2>/dev/null || true)
    if [ -n "$S_FILES" ]; then
        warn "删除 LVGL ARM 汇编文件（x86_64 不兼容）..."
        find "$LVGL_SRC" -name "*.S" -delete
        NEED_RECONFIGURE=true
    fi

    # Windows: also patch custom.cmake to remove *.S from SOURCES glob
    if [ -f "$LVGL_CUSTOM_CMAKE" ] && grep -q '\.S' "$LVGL_CUSTOM_CMAKE"; then
        warn "修补 LVGL custom.cmake 移除 .S glob（Windows）..."
        sed -i 's/ \${LVGL_ROOT_DIR}\/src\/\*\.S//' "$LVGL_CUSTOM_CMAKE"
        NEED_RECONFIGURE=true
    fi

    if [ "$NEED_RECONFIGURE" = true ]; then
        info "重新扫描 cmake glob..."
        cmake -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE="$BUILD_TYPE" $CMAKE_GEN_OPTS -Wno-dev 2>&1 \
            | grep -v "^--" || true
    fi
fi

JOBS="$(nproc 2>/dev/null || sysctl -n hw.logicalcpu 2>/dev/null || echo 4)"
info "编译 (jobs=$JOBS)..."
cmake --build "$BUILD_DIR" -j"$JOBS"

# ── 结果 ──────────────────────────────────────────────────────────────────────
BIN="$BUILD_DIR/ipcall${EXE_SUFFIX}"
BIN_UI="$BUILD_DIR/ipcall_ui${EXE_SUFFIX}"
info "构建成功:"
info "  $BIN"
[ -f "$BIN_UI" ] && info "  $BIN_UI"
echo
"$BIN" --help
