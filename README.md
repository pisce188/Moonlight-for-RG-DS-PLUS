# Moonlight RG DS Plus

> 在 Anbernic RG DS Plus 上串流 Steam 大屏幕的双屏 Moonlight 客户端。

![Moonlight RG DS Plus](icon/moonlight-icon-512.png)

## 这是什么

Anbernic RG DS Plus 是一台翻盖双屏掌机：RK3568、两块 4.3 英寸 1024×768 屏、下屏多点触控、1GB 内存。这个项目把 [Moonlight](https://moonlight-stream.org/) 的串流能力搬上去，并针对双屏重做了交互：

- **上屏**：真正的 1024×768 串流画面
- **下屏**：整块触控操作台（设置、配对、应用列表、性能页、关于），串流时也随时可切

串流协议复用 moonlight-common-c / libgamestream，视频交给带 Rockchip MPP 硬解的 mpv，UI、输入、音频是自写的 SDL2 前端。

| 串流 | 设置 | 性能 |
|---|---|---|
| ![stream](docs/screens/stream-b.png) | ![settings](docs/screens/m1-bottom.png) | ![perf](docs/screens/perf-page3.png) |

## 特性

- **双屏单窗口**：Weston 把两块屏拼成 2048×768，程序开两个全屏窗口分别落在上/下屏。
- **Sunshine 直连**：填地址 → 生成 4 位 PIN → 在 Sunshine Web UI 输入 → 配对并保存客户端证书。
- **应用直启**：拉取 Sunshine 应用列表，选中「Steam Big Picture」一键启动，自动处理 400「已有应用在运行」。
- **全键转发**：方向键、ABXY、肩键、摇杆、Start/Select 走 evdev 直读（SDL 在 Buildroot 上枚举不到这个手柄），转成 Xbox 360 手柄事件；音量键留在本机调音量并显示 OSD。
- **Opus 音频**：48kHz 立体声，libopus 解码后走 ALSA。
- **性能页**：FPS + 帧时间 + 60 秒曲线、网络 RTT、解码队列、渲染队列、码率、RTP 丢包，按概念图的五卡版式。

## 前置条件

- Anbernic RG DS Plus（Buildroot + Weston，已确认在 2024.02 固件上跑通）
- Sunshine 服务端（Windows 或 Linux），H.264 编码
- 同一局域网，建议 5GHz
- **PC 上安装 [ViGEmBus](https://github.com/nefarius/ViGEmBus/releases)**：Sunshine 靠它创建虚拟 Xbox 手柄，没装时手柄事件全部被丢弃

## 下载

不想自己编译的话，直接从 [Releases](https://github.com/pisce188/Moonlight-for-RG-DS-PLUS/releases) 下载 `moonlight-rgds-v0.3.0.tar.gz`（约 25MB，含 mpv 运行库），解压后把 `MoonlightRGDS.sh`、`Imgs/`、`MoonlightRGDS/` 一起放到掌机 `/mnt/mmc/Roms/APPS/` 即可。

## 快速开始

### 1. Sunshine 侧

- Sunshine Web UI（`https://<PC>:47990`）→ Applications 里添加：
  - Name: `Steam Big Picture`
  - Command: `steam://open/bigpicture`
- 安装 ViGEmBus，重启 Sunshine
- 防火墙放行：UDP `47998-48010`，TCP `47984,47989,48010`

### 2. 掌机侧

把 `package/` 推到掌机（`package/` 需要先准备好 `mpv/`，见下文「构建」）：

```sh
sh tools/deploy.sh root@<掌机IP>
```

部署后的目录：

```
/mnt/mmc/Roms/APPS/
  MoonlightRGDS.sh          # 前端菜单入口
  Imgs/MoonlightRGDS.png    # 前端菜单图标（名字必须和 .sh 一致）
  MoonlightRGDS/
    moonlight-rgds          # 主程序
    mpv/bin/mpv             # 带 rkmpp 的 mpv
    mpv/lib/                # mpv 的运行库
    config.conf             # 首次运行后生成
```

`deploy.sh` 同时会写一条 udev 规则，把触摸设备绑到下屏（`WL_OUTPUT=DSI-2`）。规则写入后需要重启一次 Weston：

```sh
/etc/init.d/S49weston restart
```

### 3. 配对与串流

1. 打开应用，设置页填 Sunshine 地址和端口（默认 `47989`）
2. 点「配对」，下屏显示 4 位 PIN
3. 在 PC 浏览器打开 `https://<PC>:47990`，输入 PIN
4. 配对成功自动进入应用列表，选「Steam Big Picture」→ 点底部「启动」
5. 串流中：上屏出画，下屏可切「性能 / 设置 / 关于」，随时可断开

## 构建

交叉编译在 arm64 Linux 容器里完成（macOS 用 Docker Desktop）：

```sh
docker run --rm --platform linux/arm64 -v "$PWD":/work/mlrgds fm-build:latest \
  sh /work/mlrgds/tools/build.sh
```

产物：`build/moonlight-rgds`（约 600KB，动态链接设备上的 SDL2 / SDL2_ttf / freetype / opus / OpenSSL）。

`third_party/` 里已经 vendor：

- [moonlight-common-c](https://github.com/moonlight-stream/moonlight-common-c)（固定 commit `e44e4290ed19de4812dad0ac11211832598a6a34`）
- [libgamestream](https://github.com/moonlight-stream/moonlight-embedded)（来自 moonlight-embedded）
- [enet](https://github.com/cgutman/enet)、[nanors](https://github.com/sleepybishop/nanors)、[expat](https://github.com/libexpat/libexpat)

### mpv

视频解依赖独立的 mpv 进程（`--hwdec=rkmpp-copy --vo=gpu --gpu-context=wayland`）。`package/mpv/` 不入库，需要自己准备：

- 掌机固件里自带的 mpv 通常不支持 rkmpp，建议用 bili-rg-ds-plus 项目编译的那套 `mpv`（FFmpeg 6.1 + libavcodec 60.31 + libplacebo）
- 放到 `package/mpv/{bin,lib}`，注意 vfat 不支持符号链接，`deploy.sh` 前先 `cp -RL`

## 配置

`config.conf`（key=value，位于应用目录）：

| 键 | 默认 | 说明 |
|---|---|---|
| `host` | `192.168.1.100` | Sunshine 地址 |
| `port` | `47989` | Sunshine HTTP 端口 |
| `width` / `height` | `1280` / `720` | 串流分辨率 |
| `fps` | `60` | 帧率 |
| `bitrate_mbps` | `20` | 码率（Mbps） |
| `audio` | `1` | 音频开关 |
| `volume` | `80` | 本机音量 0–100 |
| `paired` | `0` | 是否已配对（避免重复配对触发 Sunshine 的证书重复 bug） |

## 目录

```
src/
  main.cpp        状态机、双窗渲染、触控命中、各页面绘制
  ui.cpp/.h       SDL2 + SDL2_ttf 绘制层（圆角卡、文字缓存、折线）
  gs.cpp/.h       libgamestream 封装：probe / pair / apps / launch / startStream
  stream.cpp/.h   mpv 子进程 + FIFO 喂流
  input.cpp/.h    evdev 键盘/手柄直读 + 转发
  audio.cpp/.h    Opus 解码 + SDL audio
  config.cpp/.h   配置读写（tmp + rename 原子写）
tools/
  build.sh        容器内交叉编译
  deploy.sh       推包 + 触摸 udev 规则
  entry.sh        设备上的启动脚本模板
  check_env.sh    设备环境自检
docs/
  design.md       设计文档
  screens/        真机截图
icon/             图标与设计稿
```

## 已知限制

- **性能上限**：目前只有 **1280×720 @ 60fps、码率 ≤ 10 Mbps** 能稳定流畅。再往上（更高分辨率、更高码率、或 60fps 下超过 10Mbps）会开始丢帧、进入 buffering，RK3568 的硬解和 1GB 内存扛不住更高码率。想更稳就从 10 Mbps 往下调。
- **没有右摇杆**：RG DS Plus 只有左摇杆，没有右摇杆。当前把 `ABS_RX` 当作左摇杆的纵向轴使用，因此只能玩不需要右摇杆视角的独立游戏、2D 游戏、平台跳跃。3D 动作/射击等需要右摇杆转视角的游戏无法正常操作。
- **手柄**：依赖 PC 侧 ViGEmBus；Sunshine 没装时日志每分钟报一次 `ViGEmBus is not installed or running`。
- **视频**：走 `rkmpp-copy`（copy-back），不是零拷贝；`dmabuf-wayland` 在这台设备的 mpv 包上初始化失败。
- **触摸**：需要 udev 把触摸绑到 `DSI-2` 并重启 Weston，否则 Weston 会把触摸算到上屏，被全屏 mpv 吃掉。
- **编码**：只实现了 H.264；HEVC / AV1 / HDR 未做。
- **Steam 数据**：没有做成就/时长副屏，串流不同步 Steam 账号。
- **公网**：只支持局域网直连，无中继/打洞。

## 许可证

本项目以 **GPL-3.0** 发布，因为依赖的 moonlight-common-c 与 libgamestream 是 GPLv3。

第三方组件：

- moonlight-common-c — GPLv3
- libgamestream（moonlight-embedded）— GPLv3
- enet — MIT
- nanors — MIT
- expat — MIT
- mpv — GPLv2+ / LGPLv2.1+
- SDL2 / SDL2_ttf / freetype / libopus — zlib / FTL / BSD

## 免责声明

本项目与 NVIDIA、Moonlight 官方、Anbernic、Sunshine 均无隶属关系。仅用于个人设备上的局域网串流。
