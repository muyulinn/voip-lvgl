#!/usr/bin/env bash
# 从 /tmp/lvgl 裸仓库永久删除 ARM 专用汇编文件（.S），
# 避免 x86_64 上 cmake GLOB_RECURSE 把它们收入编译目标。
# 用法: bash fix_lvgl_asm.sh [裸仓库路径]  （默认 /tmp/lvgl）

set -euo pipefail

BARE="${1:-/tmp/lvgl}"
WORK="/tmp/lvgl_fix_$$"

echo "[1/4] clone $BARE → $WORK"
git clone "$BARE" "$WORK"

cd "$WORK"

S_FILES=$(find src -name "*.S" 2>/dev/null || true)
if [ -z "$S_FILES" ]; then
    echo "已无 .S 文件，无需修复。"
    rm -rf "$WORK"
    exit 0
fi

echo "[2/4] 删除以下文件:"
echo "$S_FILES"
find src -name "*.S" -delete

echo "[3/4] 提交"
git add -A
git commit -m "Remove ARM-only .S files (Helium/NEON) for x86_64 build"

echo "[4/4] 推回裸仓库"
BRANCH=$(git symbolic-ref --short HEAD 2>/dev/null || echo "master")
git push origin "$BRANCH" --force

rm -rf "$WORK"
echo "完成：$BARE 中的 .S 文件已永久删除"
