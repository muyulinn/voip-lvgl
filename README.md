# IP电话CLI通讯工具

开发语言使用c++，基于psip库实现一个命令行的IP电话通讯工具，支持点对点的双向拨号，支持音视频之间切换


## 项目结构如下

```
pjsip-of-jiahua/
├── CMakeLists.txt
├── build/ipcall          ← 可执行文件
└── src/
    ├── phone.hpp         ← Phone / MyCall / MyAccount 声明
    ├── phone.cpp         ← 核心逻辑
    └── main.cpp          ← CLI 入口
```
### 功能说明

启动（两端各起一个实例）：

### 端 A（Alice）
./ipcall --user alice --host 192.168.1.10 --port 5060

### 端 B（Bob）
./ipcall --user bob --host 192.168.1.20 --port 5060

### 交互命令：

| 命令                                         | 简写    | 说明                             |
| :------------------------------------------- | :------ | :------------------------------- |
| `call <sip_uri> [video]`                     | `c` `d` | 拨号；加 `video` 开启音视频      |
| `answer [video]`                             | `a`     | 接听；加 `video` 接听音视频      |
| `hangup`                                     | `h`     | 挂断 / 拒接                      |
| `video add`                                  |         | 通话中添加视频流                 |
| `video remove`                               |         | 通话中关闭视频流                 |
| `register <sip:registrar> <user> <pass> [realm]` |     | 注册到 SIP PBX                   |
| `unregister`                                 |         | 注销注册                         |
| `volume`                                     |         | 查看扬声器 / 麦克风音量（0–100） |
| `volume out <0-100>`                         |         | 设置扬声器音量                   |
| `volume in <0-100>`                          |         | 设置麦克风音量                   |
| `devices`                                    |         | 列出音视频设备（★ = 使用中）     |
| `status`                                     |         | 查看当前通话状态                 |
| `help`                                       | `?`     | 显示帮助                         |
| `quit`                                       | `q`     | 退出                             |



### 关键设计

P2P 直连：账号不注册 SIP 服务器，使用 sip:user@ip:port 直接寻址
音视频切换：通话建立后通过 vidSetStream(ADD/REMOVE) 动态增删视频流
生命周期：MyCall 在 DISCONNECTED 回调中 delete this（PJSUA2 标准模式），Phone 用互斥锁保护指针
音频路由：onCallMediaState 中自动连接声卡的采集/播放设备


## 音视频整个修复链路：

- 用户加入 audio/video 组
- libpjproject 原编译用了 --disable-sound --enable-ext-sound，ALSA/V4L2 后端均被排除
- 重新 configure（去掉这两个 flag），在 config_site.h 中显式设置 PJMEDIA_AUDIO_DEV_HAS_ALSA=1、PJMEDIA_VIDEO_DEV_HAS_V4L2=1、PJMEDIA_HAS_VIDEO=1，重编安装
- ipcall devices 改为 CLI 子命令，跳过 transport 创建，避免端口占用导致无法运行

## PI4 编译脚本
```shell
 # 1. 重新 configure（去掉 --disable-sound）：


cd /opt/pjproject-2.14
sudo ./aconfigure --enable-shared --enable-video --disable-libyuv --with-ffmpeg
# 2. 编译并安装：


sudo make dep -j$(nproc) && sudo make -j$(nproc) && sudo make install
```


## 安装案例

- ubuntu 26 desktop
```
安装 build-essential / cmake / libsdl2-dev 等工具链
从 jiahua1 同步 pjproject-2.14 源码 → 在 jiahua2 上 x86_64 编译安装到 /data/jiahua/pjsip-x86/
同步项目源码，修复 CMakeLists.txt 缺少 target_link_directories 的链接问题，删除 LVGL Helium ARM .S 文件
LD_LIBRARY_PATH 和 PKG_CONFIG_PATH 已写入 ~/.bashrc
```

## 状态机设计

```mermaid
flowchart TD
    IDLE([空闲])

    subgraph 呼叫建立
        CALLING[CALLING / EARLY]
    end

    subgraph 通话中
        AUDIO_ONLY[纯音频通话]
        VIDEO_ACTIVE[视频激活]
    end

    CONFIRMED_CHECK{withVideo 标志命中\n当前 callId?}
    ADD_VIDEO_CHECK{视频流已 SENDRECV?}
    MEDIA_CHECK{onCallMediaState:\nvideoNowActive?}
    USER_INIT{pendingUserVideoAdd_?}
    UPGRADE_DIALOG[onRemoteVideoUpgrade\nUI 弹升级对话框]

    IDLE -->|"call / answer withVideo=false"| CALLING
    IDLE -->|"call / answer withVideo=true\n(设 callId + userAdd 标志)"| CALLING
    CALLING -->|CONFIRMED| CONFIRMED_CHECK
    CALLING -->|DISCONNECTED / hangup| IDLE

    CONFIRMED_CHECK -->|否| AUDIO_ONLY
    CONFIRMED_CHECK -->|是，清除标志| ADD_VIDEO_CHECK

    ADD_VIDEO_CHECK -->|是，autoTransmitOutgoing 已就绪| VIDEO_ACTIVE
    ADD_VIDEO_CHECK -->|否，pendingUserVideoAdd_=true\n发 re-INVITE| MEDIA_CHECK

    AUDIO_ONLY -->|addVideo\npendingUserVideoAdd_=true, 发 re-INVITE| MEDIA_CHECK

    MEDIA_CHECK -->|videoNowActive=true| USER_INIT
    MEDIA_CHECK -->|videoNowActive=false| AUDIO_ONLY

    USER_INIT -->|是，用户主动| VIDEO_ACTIVE
    USER_INIT -->|否，远端发起| UPGRADE_DIALOG

    UPGRADE_DIALOG -->|acceptVideoUpgrade| VIDEO_ACTIVE
    UPGRADE_DIALOG -->|rejectVideoUpgrade| AUDIO_ONLY

    VIDEO_ACTIVE -->|removeVideo| AUDIO_ONLY
    VIDEO_ACTIVE -->|远端 re-INVITE 减少视频| AUDIO_ONLY
    VIDEO_ACTIVE -->|DISCONNECTED| IDLE
    AUDIO_ONLY -->|DISCONNECTED| IDLE

    style VIDEO_ACTIVE fill:#1a6b3c,color:#fff
    style AUDIO_ONLY fill:#1a3d6b,color:#fff
    style UPGRADE_DIALOG fill:#6b3d1a,color:#fff
    style IDLE fill:#2d2d2d,color:#fff

```
