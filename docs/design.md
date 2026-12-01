# Moonlight RG DS Plus — 设计文档

> 目标：在 Anbernic RG DS Plus（RK3568 / 双 1024×768 / 1GB RAM / Weston）上跑通一个
> **面向 Steam 大屏幕**的 Moonlight 串流客户端。先把「配置 → 配对 → 串流 → 手柄」跑通，
> 副屏能力后置。

---

## 1. 范围

### M1（本轮目标，跑通主链路）
- 配置页：填 Sunshine 主机地址 / 端口 / 应用 / 分辨率 / 帧率 / 码率 / 音频。
- 配对：掌机生成 4 位 PIN，用户在 Sunshine Web UI 输入，保存配对证书。
- 连接：拉 app 列表 → 启动指定 app（Steam Big Picture）→ 出画面出声音。
- 手柄：SDL GameController → XInput 事件，Steam 大屏直接识别为 Xbox 360 手柄。
- 退出：断开串流回到配置页，不崩、不残留。

### 明确不做（M2+）
- 双屏副屏（性能 HUB / 成就 / 触控板）。
- HDR、AV1、4K、多声道。
- 公网串流 / 中继 / 打洞。

---

## 2. 技术选型

| 方案 | 结论 | 原因 |
|---|---|---|
| moonlight-qt (Qt) | ✗ | Qt 依赖重，1GB RAM + Buildroot 上部署成本高；UI 不适合双屏 |
| moonlight-embedded 原样 | △ | 协议/解码/输入齐全，但 UI 是命令行风格；Rockchip 后端 `src/video/rk.c` 走 MPP+libdrm **独占 DRM**，会和 Weston 抢 master |
| **moonlight-common-c + libgamestream + 自写 SDL2 前端** | ✓ | 协议层现成（配对/加密/RTSP/控制流），渲染/输入/UI 完全自控，贴合双屏 |

分层：

```
┌────────────────────────────── 我们的代码 ──────────────────────────────┐
│  main (状态机)  │  ui (SDL2 自绘)  │  video (FFmpeg+SDL)  │ audio │ input │
└────────┬───────────────────────────────────────────────┬───────────────┘
         │ LiStartConnection / LiSendControllerEvent      │ gs_pair / gs_start_app
┌────────▼──────────────┐                    ┌────────────▼───────────────┐
│  moonlight-common-c   │◄───────────────────│  libgamestream (gs_*)      │
│  (协议/加密/RTSP/RTP) │                    │  配对、applist、启动/退出   │
└───────────────────────┘                    └────────────────────────────┘
```

两个依赖都以源码 vendor 进 `third_party/`，静态编进可执行文件，避免设备上装库。

- moonlight-common-c：https://github.com/moonlight-stream/moonlight-common-c
- libgamestream：moonlight-embedded 仓库里的 `libgamestream/`（GPLv3，注意许可证）

---

## 3. 架构与模块

```
src/
  main.cpp            状态机：SETUP → DISCOVER → PAIR → READY → STREAM → EXIT
  config.h/.cpp       key=value 配置（/mnt/mmc/.../moonlight.conf）
  app.h/.cpp          全局 App 上下文（SDL 窗口、画布、字体、配置）
  ui/
    ui_common.h/.cpp  主题色、字体、按钮、列表、文本输入控件
    ui_setup.cpp      配置页（下屏表单 + 上屏状态）
    ui_stream.cpp     串流中的极简状态层（M1 只做角落提示）
  net/
    discover.cpp      mDNS 发现（可选）+ 手动地址
  stream/
    session.cpp       gs_init/gs_pair/gs_start_app + LiStartConnection 封装
    video.cpp         FFmpeg 解码 + SDL_UpdateNVTexture
    audio.cpp         Opus 解码 + SDL_QueueAudio
    input.cpp         SDL_GameController → LiSendControllerEvent
  platform/
    keys.cpp          设备按键（A/B/X/Y/START/SELECT/L1/R1…）
    screen.cpp        运行时探测画布尺寸与方向
```

### 线程模型

| 线程 | 职责 |
|---|---|
| 主线程 | SDL 事件、UI 绘制、状态机 |
| 解码线程 | `submitDecodeUnit` → 送入 FFmpeg → 输出 AVFrame → 通知渲染 |
| 渲染 | 主线程每帧取最新 AVFrame → `SDL_UpdateNVTexture` |
| 音频 | SDL audio callback 或独立线程消费 Opus 队列 |

解码与渲染用「最新帧」策略：只保留最新一帧，丢旧帧，避免延迟累积。

---

## 4. 连接与配对流程

Moonlight 协议的标准流程（libgamestream 已封装）：

1. `gs_init(client, host, keydir)` — 读取/生成客户端证书（`keydir` 存 `client.pem` / `key.pem`）。
2. `gs_pair(client, pin)` — 掌机生成 4 位 PIN 并显示；向 PC 的 `47989` 发起配对请求；
   **用户在 PC 浏览器打开 `https://<PC-IP>:47990`，在 PIN 页面输入这 4 位数字**；成功后服务端签名客户端证书并保存。
3. `gs_applist(client, 0)` — 拉取 Sunshine `apps.json` 的应用列表。
4. `gs_start_app(client, &config, appid, ...)` — 请求启动应用，返回 RTSP 会话参数（`rikey`、`rikeyid`、`rtspSessionUrl`、分辨率/帧率/码率协商结果）。
5. `LiStartConnection(...)` — 建立控制/视频/音频/输入四条流。

### 状态机

```
SETUP ──连接──► PAIRING ──成功──► READY ──启动 app──► STREAMING
  ▲                │失败                │                  │
  └──── 返回 ◄─────┘                    └──── 断开 ◄───────┘
```

- `PAIRING` 超时 60s，失败原因分类显示：网络不可达 / PIN 错误 / 证书被拒 / 版本不匹配。
- 配对证书持久化，第二次连接跳过配对。
- `STREAMING` 中断线：3s 内自动重连一次，仍失败回 `READY` 并提示。

### 应用选择

推荐在 Sunshine 的 `apps.json` 里加一条：

```json
{
  "name": "Steam Big Picture",
  "cmd": "steam://open/bigpicture",
  "image-path": "steam.png"
}
```

这样掌机连接时选它，Sunshine 负责把 PC 切到 Steam 大屏；退出 app 时 Steam 也会退出大屏。
M1 允许直接连 "Desktop" 兜底。

---

## 5. 配置页

竖版画布 1024×1536：**上屏 1024×768 = 状态区，下屏 1024×768 = 表单区**。

上屏：
- 未连接：品牌标题 + 主机卡片（地址/在线状态/上次连接）。
- 配对中：4 位 PIN 超大显示 + 操作提示（"在 PC 浏览器打开 https://192.168.x.x:47990 输入此 PIN"）。
- 连接中：阶段进度（握手 → 协商 → 解码器 → 首帧）。
- 错误：错误码 + 一句话原因 + 重试。

下屏表单字段：

| 字段 | 控件 | 默认值 |
|---|---|---|
| 主机地址 | 文本输入（数字键盘） | 上次使用 |
| 端口 | 数字 | 47989 |
| 应用 | 下拉（从 applist 拉取） | Steam Big Picture |
| 分辨率 | 分段选择 | 1280×720 |
| 帧率 | 分段 | 60 |
| 码率 | 分段 10/20/30/50 | 20 Mbps |
| 音频 | 开关 | 开 |
| 连接 | 主按钮 | — |

交互：手柄十字键/摇杆移动焦点，A 确认，B 返回，触摸可直接点按（下屏多点触控）。
文本输入用自绘数字键盘，不依赖系统输入法。

---

## 6. 视频管线

```
Sunshine H.264/HEVC (Annex-B)
   │  submitDecodeUnit(data, size)
   ▼
FFmpeg h264_rkmpp / hevc_rkmpp  （AVCodecContext, hwaccel=rkmpp）
   │  AVFrame (AV_PIX_FMT_NV12, copy-back)
   ▼
SDL_UpdateNVTexture(tex, NULL, frame->data[0], frame->linesize[0],
                              frame->data[1], frame->linesize[1])
   ▼
上屏（1024×768，letterbox 到 16:9 → 1024×576）
```

关键点：
- **先 copy-back 跑通**（`AV_PIX_FMT_NV12`，CPU 可读），再评估零拷贝（dma-buf → EGL）。
- 解码器选择：优先 `h264_rkmpp`，失败回落 `h264_v4l2m2m`，再回落 `h264`（软解，仅调试）。
- 纹理格式 `SDL_PIXELFORMAT_NV12`，SDL 2.0.16+ 支持。
- 渲染目标：上屏 1024×768 区域，保持 16:9，上下黑边；不做拉伸。
- 首帧前显示「等待画面」，避免黑屏假死。

性能预算（1080p60 H.264）：
- rkmpp 解码 CPU ≈ 15–25%（4×A55）。
- NV12 上传 1920×1080 ≈ 3MB/帧，60fps ≈ 180MB/s，Mali-G52 可承受；若掉帧降到 720p60。

---

## 7. 音频管线

Moonlight 音频 = Opus，48kHz 立体声，每包 5ms。

```
LiStartConnection(audioCallbacks)
   │  decodeAndPlaySample(data, len)
   ▼
opus_decode(480 samples) → PCM s16
   ▼
SDL_QueueAudio(dev, pcm, bytes)   （或 ALSA 直写）
```

- 音频设备：`SDL_OpenAudioDevice(48000, AUDIO_S16SYS, 2ch, 1024 samples)`。
- 队列超过 200ms 时丢弃旧数据，防音画不同步。
- 静音开关直接 `SDL_PauseAudioDevice`。

---

## 8. 输入与手柄映射

SDL2 GameController（Steam 大屏识别为 Xbox 360）：

| SDL 控件 | XInput / Moonlight |
|---|---|
| A / B / X / Y | A / B / X / Y |
| LB / RB | LB / RB |
| LT / RT（轴） | 左/右扳机 0–255 |
| Back / Start / Guide | Back / Start / Guide |
| 左摇杆 | LX / LY（-32768..32767） |
| 右摇杆 | RX / RY |
| 十字键 | DPAD 上/下/左/右 |
| 热键（可选） | SELECT+START 退出串流 |

调用：

```c
LiSendControllerEvent(0, 0x1, buttonFlags,
                      leftTrigger, rightTrigger,
                      leftStickX, leftStickY,
                      rightStickX, rightStickY);
```

- 只在状态变化时发送，摇杆做死区（±2000）与量化，避免刷爆控制流。
- 手柄热插拔：`SDL_CONTROLLERDEVICEADDED/REMOVED` 重新打开。
- 设备自带按键若被映射成键盘事件，需在 platform/keys.cpp 里单独处理（退出、返回）。

---

## 9. 窗口与双屏

按 skill 的五条铁律：

1. **单窗口**：`SDL_CreateWindow(2048×768 或 1024×1536)`，由运行时探测决定。
2. **离屏画布**：`SDL_CreateTexture(TARGET, 画布尺寸)`，所有 UI 画到画布，最后整幅贴到窗口。
3. **切片**：上屏 `(0,0,1024,768)`，下屏 `(0,768,1024,768)`（竖版）。
4. **viewport/clip 成对保存恢复**：切屏时 `SDL_RenderGetViewport` + `SDL_RenderSetViewport`；画完恢复。
5. **逻辑按键层**：物理键 → 逻辑键（UP/DOWN/LEFT/RIGHT/A/B/X/Y/START/SELECT/L1/R1），UI 只认逻辑键。

M1 连接前：整幅配置页；串流中：上屏视频、下屏留黑 + 角落状态（时间/延迟/码率/退出提示）。

---

## 10. 构建与部署

### 依赖（设备端）
- SDL2（带 wayland 视频驱动 + GLES2 renderer；需确认系统版本）
- FFmpeg（ffmpeg-rockchip，含 `h264_rkmpp`/`hevc_rkmpp`）
- libopus
- libcurl + OpenSSL（libgamestream 用）
- libexpat（mDNS/XML，可选）
- SDL2_ttf + 中文字体（UI 文本）

### 交叉编译
- 目标：`aarch64-linux-gnu`，Buildroot glibc 2.41。
- 需要设备 sysroot（`/usr/include`、`/usr/lib`）或与设备同版本的工具链。
- 本机 macOS 无 aarch64 工具链 → 在容器/远程 Linux 上编（沿用 mpv 的 `/work` 方式）。

### 目录（设备）
```
/mnt/mmc/Roms/APPS/MoonlightRGDS/
  moonlight-rgds        可执行
  assets/fonts/*.ttf
  moonlight.conf
  keys/client.pem, key.pem
```

---

## 11. 里程碑

| 阶段 | 内容 | 验收 |
|---|---|---|
| M0 | 环境自检（`tools/check_env.sh`）、工具链就绪 | 输出 SDL2/FFmpeg/mpp/音频/手柄信息 |
| M1a | 配置页 UI（SDL 自绘）+ 配置读写 | 掌机上能改地址/码率并保存 |
| M1b | 配对 + applist | PIN 配对成功，能列出 Steam Big Picture |
| M1c | 视频 | 720p60 出画面，延迟可接受 |
| M1d | 音频 + 手柄 | 声音正常，Steam 大屏可操作 |
| M2 | 断线重连、错误提示、性能统计 | 拔网线能恢复 |
| M3 | 双屏副屏 | 下屏状态/设置 |

---

## 12. 风险

| 风险 | 影响 | 对策 |
|---|---|---|
| 设备 SDL2 无 wayland/GLES 驱动 | 无法用 SDL 渲染 | 回退 bili 的 offscreen + wl_shm 自绘（已有代码可抄） |
| 无 aarch64 sysroot | 编不出 | 用设备 rootfs 导出 sysroot，或 Docker + qemu |
| rkmpp 解码输出格式不是 NV12 | 渲染管线要改 | 检查 `av_pix_fmt`，必要时 `av_hwframe_transfer_data` |
| 1GB RAM 下 1080p 抖动 | 卡顿/OOM | 默认 720p，限制解码队列长度 |
| GPLv3（libgamestream） | 分发义务 | 项目开源或换自写配对层 |

---

## 13. 待确认（跑 `tools/check_env.sh` 后回填）

- [ ] 系统 SDL2 版本与视频驱动（wayland/x11/offscreen/kmsdrm）
- [ ] FFmpeg 是否带 `h264_rkmpp`
- [ ] `/dev/mpp_service`、`/dev/dri/card0` 权限
- [ ] ALSA 声卡列表
- [ ] 手柄在 `/proc/bus/input/devices` 里的名字
- [ ] 交叉编译环境位置
