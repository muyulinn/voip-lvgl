#!/usr/bin/env bash
# fix.sh — 在目标机器上修复 PJSIP 音视频后端并重建 ipcall
#
# 解决的问题：libpjproject 编译时使用了 --disable-sound / --enable-ext-sound，
# 导致 ALSA 音频后端和 V4L2 视频后端均未编译进库，ipcall devices 显示 0 个设备。
#
# 使用方式：
#   sudo bash fix.sh [PJSIP源码目录]   # 不传则自动搜索
#
# 执行步骤：
#   1. 将当前用户加入 audio / video 组
#   2. 向 config_site.h 写入三个宏
#   3. 重新 configure（去掉 --disable-sound / --enable-ext-sound）
#   4. 强制重编 audiodev / videodev 模块，make install，ldconfig
#   5. 重建本项目的 ipcall 二进制

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'; CYAN='\033[0;36m'; NC='\033[0m'
info()  { echo -e "${GREEN}[INFO]${NC}  $*"; }
warn()  { echo -e "${YELLOW}[WARN]${NC}  $*"; }
step()  { echo -e "${CYAN}[STEP]${NC}  $*"; }
error() { echo -e "${RED}[ERROR]${NC} $*" >&2; exit 1; }

# ── 权限检查 ──────────────────────────────────────────────────────────────────
if [[ $EUID -ne 0 ]]; then
    error "请以 root 身份运行：sudo bash $0"
fi

# 记录真实调用者（sudo 场景下为原始用户）
REAL_USER="${SUDO_USER:-${USER}}"

# ── 查找 PJSIP 源码目录 ───────────────────────────────────────────────────────
find_pjsip_src() {
    # 优先使用命令行参数
    if [[ -n "${1:-}" ]]; then
        echo "$1"; return
    fi
    # 自动搜索常见位置
    for dir in /opt/pjproject* /usr/src/pjproject* /tmp/pjproject* "$HOME/pjproject"*; do
        [[ -f "$dir/configure" || -f "$dir/aconfigure" ]] && { echo "$dir"; return; }
    done
    error "未找到 PJSIP 源码目录，请手动传入路径：sudo bash $0 /path/to/pjproject"
}

PJSIP_SRC="$(find_pjsip_src "${1:-}")"
info "PJSIP 源码目录：$PJSIP_SRC"

# ── 操作确认 ──────────────────────────────────────────────────────────────────
echo
echo -e "${YELLOW}即将执行以下操作：${NC}"
echo "  1. 将用户 '$REAL_USER' 加入 audio/video 组"
echo "  2. 修改 $PJSIP_SRC/pjlib/include/pj/config_site.h"
echo "  3. 重新 configure PJSIP（去掉 --disable-sound / --enable-ext-sound）"
echo "  4. 重编并 make install（会覆盖 /usr/local/lib 中的 PJSIP 库）"
echo "  5. 重建 $SCRIPT_DIR/build/ipcall"
echo
read -r -p "确认继续？[y/N] " _confirm
[[ "${_confirm,,}" == "y" ]] || { echo "已取消。"; exit 0; }

CONFIG_SITE="$PJSIP_SRC/pjlib/include/pj/config_site.h"
CONFIG_LOG="$PJSIP_SRC/config.log"
CONFIGURE="$PJSIP_SRC/aconfigure"
[[ -f "$CONFIGURE" ]] || CONFIGURE="$PJSIP_SRC/configure"
[[ -f "$CONFIGURE" ]] || error "找不到 configure 脚本：$PJSIP_SRC"

# ── Step 1：将用户加入 audio / video 组 ──────────────────────────────────────
step "1/5  将用户 '$REAL_USER' 加入 audio/video 组"
GROUPS_ADDED=0
for grp in audio video; do
    if ! id -nG "$REAL_USER" 2>/dev/null | grep -qw "$grp"; then
        usermod -aG "$grp" "$REAL_USER"
        info "  已加入 $grp 组（需重新登录后生效）"
        GROUPS_ADDED=1
    else
        info "  已在 $grp 组，跳过"
    fi
done

# ── Step 2：写入 config_site.h ────────────────────────────────────────────────
step "2/5  更新 $CONFIG_SITE"
# 确保文件存在
touch "$CONFIG_SITE"

add_define() {
    local macro="$1" value="$2"
    if grep -q "^#define ${macro}" "$CONFIG_SITE" 2>/dev/null; then
        # 已存在则替换
        sed -i "s|^#define ${macro}.*|#define ${macro} ${value}|" "$CONFIG_SITE"
        info "  更新：#define ${macro} ${value}"
    else
        echo "#define ${macro} ${value}" >> "$CONFIG_SITE"
        info "  追加：#define ${macro} ${value}"
    fi
}

add_define PJMEDIA_AUDIO_DEV_HAS_ALSA 1
add_define PJMEDIA_VIDEO_DEV_HAS_V4L2 1
add_define PJMEDIA_HAS_VIDEO          1

info "  当前 config_site.h 内容："
cat "$CONFIG_SITE" | sed 's/^/    /'

# ── Step 3：重新 configure ────────────────────────────────────────────────────
step "3/5  重新 configure"

# 从 config.log 提取上次的 configure 命令，去掉有问题的两个 flag
if [[ -f "$CONFIG_LOG" ]]; then
    ORIG_FLAGS="$(grep -A1 '^\s*\$' "$CONFIG_LOG" 2>/dev/null \
        | grep 'aconfigure\|configure' | head -1 \
        | sed 's|.*/aconfigure||;s|.*/configure||' \
        | tr -s ' ')"
    # 若提取失败则留空
    if [[ -z "$ORIG_FLAGS" ]]; then
        # 备用：直接在 config.log 里找 $ ./aconfigure 行
        ORIG_FLAGS="$(grep '^\s*\$ \./a\?configure' "$CONFIG_LOG" 2>/dev/null \
            | head -1 | sed 's|.*configure||' | tr -s ' ')"
    fi
fi
ORIG_FLAGS="${ORIG_FLAGS:-}"

# 去掉导致问题的 flag
CLEAN_FLAGS="$(echo "$ORIG_FLAGS" \
    | sed 's/--disable-sound\b//g' \
    | sed 's/--enable-ext-sound\b//g' \
    | tr -s ' ')"

info "  原始 flags：${ORIG_FLAGS:-（未提取到，使用默认）}"
info "  清理后 flags：${CLEAN_FLAGS:-（空，使用默认）}"

cd "$PJSIP_SRC"
# shellcheck disable=SC2086
"$CONFIGURE" $CLEAN_FLAGS 2>&1 | tail -15

# ── Step 4：强制重编 audiodev / videodev，安装 ───────────────────────────────
step "4/5  重编 PJSIP 并安装"

# 删除受影响的目标文件，强制重新编译
for pattern in \
    "pjmedia-audiodev-*/alsa_dev.o" \
    "pjmedia-videodev-*/v4l2_dev.o" \
    "pjmedia-videodev-*/videodev.o"
do
    find "$PJSIP_SRC/pjmedia/build/output" -name "${pattern##*/}" 2>/dev/null \
        | xargs rm -f
done
info "  旧 audiodev/videodev 目标文件已清除"

JOBS=$(nproc 2>/dev/null || echo 4)
make -j"$JOBS" 2>&1 | grep -E 'error:|warning:|Linking|Building|^\s*\[' || true
make install 2>&1 | tail -5
ldconfig
info "  安装完成，ldconfig 已更新"

# ── Step 5：重建 ipcall ───────────────────────────────────────────────────────
step "5/5  重建 ipcall"
cd "$SCRIPT_DIR"
# 用当前真实用户身份构建，避免 build 目录权限混乱
if [[ "$REAL_USER" != "root" ]]; then
    sudo -u "$REAL_USER" cmake --build build -j"$JOBS" 2>&1
else
    cmake --build build -j"$JOBS" 2>&1
fi
info "  ipcall 重建完成：$SCRIPT_DIR/build/ipcall"

# ── 完成 ──────────────────────────────────────────────────────────────────────
echo
echo -e "${GREEN}========================================${NC}"
echo -e "${GREEN} 修复完成！验证命令：${NC}"
echo -e "   $SCRIPT_DIR/build/ipcall devices"
if [[ $GROUPS_ADDED -eq 1 ]]; then
    warn "用户组变更需重新登录后生效；当前可用 'sg audio -c ...' 临时切换"
fi
echo -e "${GREEN}========================================${NC}"
