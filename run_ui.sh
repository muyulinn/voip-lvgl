#!/usr/bin/env bash
# 在 lcs 桌面终端中运行 ipcall_ui（LVGL + SDL2 图形界面）
# 用法: ./run_ui.sh [--user NAME] [--host IP] [--port N]

BINARY="$(dirname "$0")/build/ipcall_ui"

USER_ARG="${USER:-$(whoami)}"
# 自动检测本机局域网 IP（兼容 Linux 和 Windows/MSYS2）
if command -v ip &>/dev/null; then
    HOST_ARG="$(ip route get 1.1.1.1 2>/dev/null | awk '/src/{for(i=1;i<=NF;i++) if($i=="src") print $(i+1); exit}')"
elif command -v ipconfig &>/dev/null; then
    HOST_ARG="$(ipconfig 2>/dev/null | awk '/IPv4/{gsub(/.*: /, ""); gsub(/\r/, ""); print; exit}')"
fi
HOST_ARG="${HOST_ARG:-127.0.0.1}"
PORT_ARG="5060"

while [[ $# -gt 0 ]]; do
    case $1 in
        --user) USER_ARG="$2"; shift 2 ;;
        --host) HOST_ARG="$2"; shift 2 ;;
        --port) PORT_ARG="$2"; shift 2 ;;
        *) echo "未知参数: $1"; exit 1 ;;
    esac
done

# SDL2 优先使用 Wayland，回退到 X11
if [ -n "$WAYLAND_DISPLAY" ]; then
    export SDL_VIDEODRIVER=wayland
elif [ -n "$DISPLAY" ]; then
    export SDL_VIDEODRIVER=x11
else
    echo "错误：未检测到图形环境，请在桌面终端中运行此脚本"
    exit 1
fi

echo "启动 ipcall_ui: sip:${USER_ARG}@${HOST_ARG}:${PORT_ARG}"
echo "视频驱动: SDL_VIDEODRIVER=$SDL_VIDEODRIVER"
exec "$BINARY" --user "$USER_ARG" --host "$HOST_ARG" --port "$PORT_ARG"
