// Moonlight RGDS — M2：双屏窗口 + 配置页（IP/端口可输入）+ PIN 配对 + 应用启动
#include "common.h"
#include "ui.h"
#include "net.h"
#include "gs.h"
#include "input.h"
#include "audio.h"

#include <SDL.h>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <algorithm>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

static const char* kFontCandidates[] = {
    "/usr/share/fonts/source-han-sans-cn/SourceHanSansCN-Regular.otf",
    "/usr/share/fonts/source-han-sans-cn/SourceHanSansCN-Medium.otf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
};

static volatile sig_atomic_t g_sig = 0;
static void onSig(int) { g_sig = 1; }

enum Focus {
  F_HOST = 0, F_PORT, F_RES, F_FPS, F_BITRATE, F_AUDIO, F_SWAP, F_APP, F_CONNECT, F_PAIR, F_COUNT
};
enum View { V_SETTINGS = 0, V_KEYPAD_HOST, V_KEYPAD_PORT, V_PAIRING, V_APPS, V_PERF, V_ABOUT };

struct Screen {
  SDL_Window* win = nullptr;
  SDL_Renderer* ren = nullptr;
  Ui ui;
  bool ok = false;
};

enum JobState { JOB_IDLE = 0, JOB_RUNNING, JOB_OK, JOB_FAIL };

static bool gFakeStream = false;  // dump 时伪造串流态，只为看 UI

struct App {
  Config cfg;
  Probe probe;
  Screen top, bot;
  int focus = 0;
  std::atomic<bool> dirty{true};
  std::atomic<bool> running{true};
  int lastProbe = -1;
  std::string toast;
  Uint32 toastUntil = 0;
  std::string confPath;

  View view = V_SETTINGS;
  bool confirm = false;
  std::string editBuf;
  int keyFocus = 0;

  std::string pin;
  std::string pairMsg;
  std::atomic<int> pairState{JOB_IDLE};

  std::vector<gs::App> appList;
  int appSel = 0;
  std::string appMsg;
  std::atomic<int> launchState{JOB_IDLE};
  int lastStream = -1;
  Uint32 volOsdUntil = 0;

  std::mutex mu;
  bool paired = false;

  bool stickActive = false;
  short stickRx = 0, stickRy = 0;
  float stickAnchorX = 0, stickAnchorY = 0;
  View settingsLast = V_SETTINGS;  // 设置标签里最后停留的子页

  // 性能页采样（1Hz，60 点）
  std::deque<float> fpsHist, brHist;
  Uint32 lastSampleT = 0;
  long lastSampleF = 0, lastSampleB = 0;
  float curFps = 0, curMbps = 0, minFps = 0;
};

static void setToast(App& a, const std::string& msg) {
  std::lock_guard<std::mutex> lk(a.mu);
  a.toast = msg;
  a.toastUntil = SDL_GetTicks() + 2400;
  a.dirty = true;
}

static std::string genPin() {
  static bool seeded = false;
  if (!seeded) { srand((unsigned)time(nullptr)); seeded = true; }
  char buf[8];
  std::snprintf(buf, sizeof buf, "%04d", rand() % 10000);
  return buf;
}

// ---------- 全局侧栏 ----------
static void drawSidebar(App& a, Screen& s, int active) {
  Ui& u = s.ui;
  SDL_Rect nav{0, 0, 72, 768};
  u.fill(nav, C_PANEL);
  const char* navs[4] = {"设置", "性能", "关于", "退出"};
  for (int i = 0; i < 4; ++i) {
    int cy = 140 + i * 96;
    if (i == active) {
      SDL_Rect bar{0, cy - 22, 3, 44};
      u.fill(bar, C_ACCENT);
      u.text(26, cy - 10, navs[i], 15, C_TEXT);
    } else {
      u.text(26, cy - 10, navs[i], 15, C_DIM);
    }
  }
  u.text(24, 728, "v0.3", 12, C_DIM);
}

// ---------- 设置列表 ----------
static SDL_Rect itemRect(int i) { return SDL_Rect{104, 136 + i * 60, 872, 56}; }
static const SDL_Rect kBtnStart{104, 628, 560, 56};
static const SDL_Rect kBtnStop{104, 640, 300, 60};
// 虚拟右摇杆：串流中显示在下屏右下角，触摸拖动映射到 RX/RY
static const int kStickCx = 908, kStickCy = 600, kStickR = 86;
static const SDL_Rect kAppsBack{824, 22, 176, 46};
static const SDL_Rect kAppsLaunch{104, 640, 872, 60};
static const SDL_Rect kModalBox{212, 190, 600, 330};
static const SDL_Rect kModalCancel{252, 440, 240, 56};
static const SDL_Rect kModalGo{532, 440, 240, 56};
static const SDL_Rect kBtnPair{684, 628, 292, 56};
static const SDL_Rect kPairRetry{104, 636, 380, 56};
static const SDL_Rect kPairBack{516, 636, 380, 56};

static const char* resLabel(const Config& c) {
  static char buf[32];
  std::snprintf(buf, sizeof buf, "%d×%d", c.width, c.height);
  return buf;
}

static void drawTop(App& a, Screen& s) {
  Ui& u = s.ui;
  SDL_Renderer* r = s.ren;
  SDL_SetRenderDrawColor(r, C_BG.r, C_BG.g, C_BG.b, 255);
  SDL_RenderClear(r);

  u.text(48, 36, "MOONLIGHT", 26, C_TEXT);
  {
    const char* sub = "RG DS PLUS · 双屏串流";
    u.text(976 - u.textW(sub, 13), 46, sub, 13, C_DIM);
  }

  SDL_Rect card{192, 196, 640, 372};
  u.roundFill(card, 18, C_CARD, C_LINE);

  ProbeState st = a.probe.state();
  Color dot = (st == ProbeState::Online) ? C_ACCENT
            : (st == ProbeState::Probing) ? C_WARN
            : (st == ProbeState::Offline) ? C_BAD : C_DIM;
  u.circle(232, 244, 6, dot);
  u.text(250, 234, "SUNSHINE 主机", 14, C_MUTED);

  u.text(232, 268, a.cfg.host, 36, C_TEXT);

  char info[160];
  const char* stTxt = (st == ProbeState::Online) ? "在线"
                    : (st == ProbeState::Probing) ? "检测中…"
                    : (st == ProbeState::Offline) ? "无法连接" : "未检测";
  bool paired; { std::lock_guard<std::mutex> lk(a.mu); paired = a.paired; }
  if (st == ProbeState::Online && a.probe.lastMs() >= 0)
    std::snprintf(info, sizeof info, "端口 %d · %s · %d ms · %s", a.cfg.port, stTxt,
                  a.probe.lastMs(), paired ? "已配对" : "未配对");
  else
    std::snprintf(info, sizeof info, "端口 %d · %s · %s", a.cfg.port, stTxt,
                  paired ? "已配对" : "未配对");
  u.text(232, 324, info, 16, (st == ProbeState::Online) ? C_ACCENT : C_MUTED);

  u.hline(232, 368, 560, C_LINE);

  const char* labels[3] = {"分辨率", "帧率", "码率"};
  char vals[3][32];
  std::snprintf(vals[0], sizeof vals[0], "%s", resLabel(a.cfg));
  std::snprintf(vals[1], sizeof vals[1], "%d FPS", a.cfg.fps);
  std::snprintf(vals[2], sizeof vals[2], "%d Mbps", a.cfg.bitrateMbps);
  for (int i = 0; i < 3; ++i) {
    int x = 232 + i * 190;
    u.text(x, 392, labels[i], 13, C_DIM);
    u.text(x, 414, vals[i], 24, C_TEXT);
  }

  u.text(232, 500, "启动目标：Steam 大屏幕模式", 14, C_MUTED);
  u.text(232, 524, "配对方式：下屏「配对」生成 PIN，在 Sunshine Web UI 输入", 13, C_DIM);

  u.text(48, 700, "下屏触控操作  ·  实体键服务于串流", 13, C_DIM);
}

// ---------- 数字键盘 ----------
static const char* kKeyChars[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0", "⌫"};

static SDL_Rect keyRect(int i) {
  return SDL_Rect{178 + (i % 3) * 252, 290 + (i / 3) * 92, 236, 80};
}
static const SDL_Rect kKeyCancel{178, 676, 340, 56};
static const SDL_Rect kKeyOk{572, 676, 340, 56};

static void drawKeypad(App& a, Screen& s) {
  Ui& u = s.ui;
  SDL_Renderer* r = s.ren;
  SDL_SetRenderDrawColor(r, C_BG.r, C_BG.g, C_BG.b, 255);
  SDL_RenderClear(r);

  drawSidebar(a, s, 0);
  bool isHost = (a.view == V_KEYPAD_HOST);
  u.text(104, 34, isHost ? "主机地址" : "端口", 28, C_TEXT);
  u.text(104, 76, isHost ? "输入 Sunshine 所在 PC 的 IPv4 地址"
                         : "Sunshine 的 HTTP 端口，默认 47989", 13, C_MUTED);

  SDL_Rect box{104, 112, 872, 88};
  u.roundFill(box, 12, C_CARD, C_ACCENT);
  {
    const char* shown = a.editBuf.empty() ? "_" : a.editBuf.c_str();
    u.text(132, 140, shown, 30, C_TEXT);
  }
  u.text(104, 216, isHost ? "格式：192.168.1.42" : "范围：1 - 65535", 12, C_DIM);

  for (int i = 0; i < 12; ++i) {
    SDL_Rect k = keyRect(i);
    bool sel = (a.keyFocus == i);
    bool disabled = (!isHost && i == 9);
    u.roundFill(k, 10, sel ? C_CARD_HI : C_CARD, sel ? C_ACCENT : C_LINE);
    u.textCentered(k, kKeyChars[i], 26, disabled ? C_LINE : C_TEXT);
  }

  {
    SDL_Rect c = kKeyCancel;
    u.roundFill(c, 10, C_CARD, C_LINE);
    u.textCentered(c, "取消", 20, C_MUTED);
    SDL_Rect o = kKeyOk;
    u.roundFill(o, 10, C_ACCENT, C_ACCENT);
    u.textCentered(o, "确认", 20, Color{0x07, 0x11, 0x0B, 255});
  }
  u.text(104, 744, "方向键移动  ·  A 输入  ·  B 取消", 12, C_DIM);
}

// ---------- 配对页 ----------
static void drawPairing(App& a, Screen& s) {
  Ui& u = s.ui;
  SDL_Renderer* r = s.ren;
  SDL_SetRenderDrawColor(r, C_BG.r, C_BG.g, C_BG.b, 255);
  SDL_RenderClear(r);
  drawSidebar(a, s, 0);

  u.text(104, 34, "配对", 28, C_TEXT);
  u.text(104, 76, "在 PC 浏览器打开 Sunshine Web UI，输入下方 PIN", 13, C_MUTED);

  u.textCentered(SDL_Rect{72, 0, 952, 480}, a.pin.c_str(), 96, C_ACCENT);

  {
    std::lock_guard<std::mutex> lk(a.mu);
    if (!a.pairMsg.empty()) {
      int st = a.pairState.load();
      Color c = (st == JOB_OK) ? C_ACCENT : (st == JOB_FAIL) ? C_BAD : C_WARN;
      u.textCentered(SDL_Rect{72, 470, 952, 80}, a.pairMsg.c_str(), 18, c);
    }
  }

  u.textCentered(SDL_Rect{72, 556, 952, 56}, "https://" + a.cfg.host + ":47990", 17, C_MUTED);

  bool running = (a.pairState.load() == JOB_RUNNING);
  u.roundFill(kPairRetry, 12, running ? C_CARD : C_ACCENT, running ? C_LINE : C_ACCENT);
  u.textCentered(kPairRetry, running ? "配对中…" : "重新配对", 19,
                 running ? C_MUTED : Color{0x07, 0x11, 0x0B, 255});
  u.roundFill(kPairBack, 12, C_CARD_HI, C_LINE);
  u.textCentered(kPairBack, "返回设置", 19, C_TEXT);
  u.text(104, 744, "触摸下方按钮 · 返回设置可随时退出配对", 12, C_DIM);
}

// ---------- 虚拟右摇杆 ----------
static void updateStick(App& a, int x, int y) {
  // 以按下点为锚点算相对位移，避免按下瞬间跳变
  float dx = (float)(x - (int)a.stickAnchorX);
  float dy = (float)(y - (int)a.stickAnchorY) * 0.82f;  // 纵向降灵敏度
  float d = std::sqrt(dx * dx + dy * dy);
  const float lim = kStickR * 0.80f;
  if (d > lim) { dx *= lim / d; dy *= lim / d; d = lim; }
  short rx = 0, ry = 0;
  if (d > lim * 0.14f) {  // 稍大死区，减少误触
    rx = (short)(dx / lim * 32767.0f);
    ry = (short)(dy / lim * 32767.0f);
  }
  a.stickRx = rx;
  a.stickRy = ry;                        // 绘制跟手：手指往下，圆点往下
  input::setRightStick(rx, (short)-ry);  // 发给 PC 时取反（Moonlight 的 Y 轴向上为正）
}

static void drawStick(App& a, Ui& u) {
  const int cx = kStickCx, cy = kStickCy, R = kStickR;
  u.disc(cx, cy, R + 8, C_CARD, 96);
  u.circle(cx, cy, R, C_LINE);
  int bx = a.stickActive ? (int)a.stickAnchorX : cx;
  int by = a.stickActive ? (int)a.stickAnchorY : cy;
  int tx = bx + (int)((float)a.stickRx / 32767.0f * (R * 0.55f));
  int ty = by + (int)((float)a.stickRy / 32767.0f * (R * 0.55f));
  u.disc(tx, ty, 28, C_BG, 160);
  u.disc(tx, ty, 24, C_ACCENT, a.stickActive ? 230 : 140);
  u.circle(tx, ty, 24, C_ACCENT);
  u.text(cx - 30, cy + R + 8, "右摇杆", 12, C_DIM);
}

// ---------- 应用列表 ----------
static void drawApps(App& a, Screen& s) {
  Ui& u = s.ui;
  SDL_Renderer* r = s.ren;
  SDL_SetRenderDrawColor(r, C_BG.r, C_BG.g, C_BG.b, 255);
  SDL_RenderClear(r);
  drawSidebar(a, s, 0);

  u.text(104, 34, "选择应用", 28, C_TEXT);
  u.text(104, 76, "来自 Sunshine 的应用列表 · 选好后再点下方「启动」", 13, C_MUTED);
  u.roundFill(kAppsBack, 10, C_CARD, C_LINE);
  u.textCentered(kAppsBack, "← 返回设置", 16, C_TEXT);

  {
    int ss = gs::streamState();
    if (ss == 1) u.text(760, 40, "连接中…", 15, C_ACCENT);
    else if (ss == 2) u.text(760, 40, "● 串流中", 15, C_ACCENT);
    else if (ss == 4) u.text(760, 40, "串流失败", 15, C_MUTED);
  }

  std::lock_guard<std::mutex> lk(a.mu);
  if (a.appList.empty()) {
    u.text(104, 200, a.appMsg.empty() ? "没有应用" : a.appMsg.c_str(), 18, C_MUTED);
  } else {
    for (size_t i = 0; i < a.appList.size() && i < 5; ++i) {
      SDL_Rect rc{104, 130 + (int)i * 96, 872, 84};
      bool sel = ((int)i == a.appSel);
      u.roundFill(rc, 12, sel ? C_CARD_HI : C_CARD, sel ? C_ACCENT : C_LINE);
      u.text(rc.x + 28, rc.y + 30, a.appList[i].name.c_str(), 22, C_TEXT);
      if (sel) {
        u.frame(rc, C_ACCENT, 2);
        u.text(rc.x + rc.w - 92, rc.y + 32, "已选", 15, C_ACCENT);
      }
    }
  }

  if (gs::streamState() == 2 || gFakeStream) {
    u.roundFill(kBtnStop, 12, C_CARD_HI, C_ACCENT);
    u.textCentered(kBtnStop, "断开串流", 20, C_TEXT);
    drawStick(a, u);
  } else {
    bool has = !a.appList.empty();
    std::string label = "启动";
    if (has) label = "启动「" + a.appList[a.appSel].name + "」";
    u.roundFill(kAppsLaunch, 12, has ? C_ACCENT : C_CARD, has ? C_ACCENT : C_LINE);
    u.textCentered(kAppsLaunch, label.c_str(), 21, has ? C_BG : C_DIM);
    u.text(104, 744, "点选应用 · 点「启动」确认", 12, C_DIM);
  }

  // 启动确认弹窗
  if (a.confirm) {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 150);
    SDL_Rect full{0, 0, kPanelW, kPanelH};
    SDL_RenderFillRect(r, &full);
    u.roundFill(kModalBox, 16, C_CARD_HI, C_LINE);
    u.text(kModalBox.x + 36, kModalBox.y + 32, "启动应用", 24, C_TEXT);
    std::string nm = a.appList.empty() ? "" : a.appList[a.appSel].name;
    u.text(kModalBox.x + 36, kModalBox.y + 82, nm.c_str(), 20, C_ACCENT);
    u.text(kModalBox.x + 36, kModalBox.y + 128, "将通过 Sunshine 启动该应用，", 14, C_MUTED);
    u.text(kModalBox.x + 36, kModalBox.y + 152, "并切换到 PC 的 Steam 大屏模式。", 14, C_MUTED);
    u.text(kModalBox.x + 36, kModalBox.y + 184, "串流期间本机的实体按键会转发给 PC。", 14, C_DIM);
    u.roundFill(kModalCancel, 10, C_CARD, C_LINE);
    u.textCentered(kModalCancel, "取消", 18, C_TEXT);
    u.roundFill(kModalGo, 10, C_ACCENT, C_ACCENT);
    u.textCentered(kModalGo, "启动", 18, C_BG);
  }
}

// ---------- 设置页 ----------
static void drawSettings(App& a, Screen& s) {
  Ui& u = s.ui;
  SDL_Renderer* r = s.ren;
  SDL_SetRenderDrawColor(r, C_BG.r, C_BG.g, C_BG.b, 255);
  SDL_RenderClear(r);

  drawSidebar(a, s, 0);

  u.text(104, 34, "串流设置", 28, C_TEXT);
  u.text(104, 76, "SUNSHINE · 服务器与画质", 13, C_MUTED);

  const char* labels[8] = {"主机地址", "端口", "分辨率", "帧率", "码率", "音频", "A/B、X/Y 互换", "启动应用"};
  char vals[8][64];
  std::snprintf(vals[0], sizeof vals[0], "%s", a.cfg.host.c_str());
  std::snprintf(vals[1], sizeof vals[1], "%d", a.cfg.port);
  std::snprintf(vals[2], sizeof vals[2], "%s", resLabel(a.cfg));
  std::snprintf(vals[3], sizeof vals[3], "%d FPS", a.cfg.fps);
  std::snprintf(vals[4], sizeof vals[4], "%d Mbps", a.cfg.bitrateMbps);
  std::snprintf(vals[5], sizeof vals[5], "%s", a.cfg.audio ? "开" : "关");
  std::snprintf(vals[6], sizeof vals[6], "%s", a.cfg.swapAB ? "开" : "关");
  std::snprintf(vals[7], sizeof vals[7], "%s", "Steam 大屏幕");

  for (int i = 0; i < 8; ++i) {
    SDL_Rect rc = itemRect(i);
    bool sel_ = (a.focus == i);
    u.roundFill(rc, 10, sel_ ? C_CARD_HI : C_CARD, sel_ ? C_ACCENT : C_LINE);
    if (sel_) {
      SDL_Rect bar{rc.x, rc.y + 14, 4, rc.h - 28};
      u.fill(bar, C_ACCENT);
    }
    u.text(rc.x + 24, rc.y + 12, labels[i], 13, C_MUTED);
    u.text(rc.x + 24, rc.y + 30, vals[i], 18, i == 7 ? C_MUTED : C_TEXT);
    const char* hint = (i == 0 || i == 1) ? "编辑" : (i == 7 ? "" : "‹  ›");
    if (hint[0]) u.text(rc.x + rc.w - 24 - u.textW(hint, 15), rc.y + 34, hint, 15, C_DIM);
    if (sel_) u.frame(rc, C_ACCENT, 1);
  }

  {
    bool sel_ = (a.focus == F_CONNECT);
    u.roundFill(kBtnStart, 12, C_ACCENT, C_ACCENT);
    u.textCentered(kBtnStart, "开始串流", 21, Color{0x07, 0x11, 0x0B, 255});
    (void)sel_;
  }
  {
    bool sel_ = (a.focus == F_PAIR);
    u.roundFill(kBtnPair, 12, C_CARD, sel_ ? C_ACCENT : C_LINE);
    u.textCentered(kBtnPair, "配对", 19, sel_ ? C_TEXT : C_MUTED);
  }

  if (!a.toast.empty() && SDL_GetTicks() < a.toastUntil) {
    int w = u.textW(a.toast, 14) + 40;
    SDL_Rect tr{104 + (872 - w) / 2, 588, w, 36};
    u.roundFill(tr, 18, C_CARD_HI, C_LINE);
    u.textCentered(tr, a.toast, 14, C_TEXT);
  }

  u.text(104, 722, "触摸选择  ·  点地址/端口编辑  ·  点其他项换值", 12, C_DIM);
}

static void drawSpark(Ui& u, SDL_Rect rc, const std::deque<float>& v, float vmax, Color c) {
  if (v.size() < 2 || rc.w < 4 || vmax <= 0) return;
  const int n = (int)v.size();
  // 上下各留 4px，并把异常值（负数/NaN/超上限）夹进 [0, vmax]，
  // 否则谷底会画到卡片外、压到下面的卡上。
  const int yTop = rc.y + 4;
  const int yBot = rc.y + rc.h - 4;
  auto mapY = [&](float val) {
    if (!(val >= 0.0f)) val = 0.0f;  // 负数与 NaN 都归零
    if (val > vmax) val = vmax;
    int y = yBot - (int)(val / vmax * (yBot - yTop));
    if (y < yTop) y = yTop;
    if (y > yBot) y = yBot;
    return y;
  };
  for (int i = 1; i < n; ++i) {
    int x1 = rc.x + (i - 1) * rc.w / (n - 1);
    int x2 = rc.x + i * rc.w / (n - 1);
    u.line(x1, mapY(v[i - 1]), x2, mapY(v[i]), c);
  }
}

static void drawPerf(App& a, Screen& s) {
  Ui& u = s.ui;
  SDL_Renderer* r = s.ren;
  SDL_SetRenderDrawColor(r, C_BG.r, C_BG.g, C_BG.b, 255);
  SDL_RenderClear(r);
  drawSidebar(a, s, 1);

  int ss = gs::streamState();
  const char* st = (ss == 1) ? "连接中" : (ss == 2) ? "LIVE" : (ss == 4) ? "失败" : (ss == 3) ? "已结束" : "空闲";
  Color sc = (ss == 2) ? C_ACCENT : (ss == 4) ? C_BAD : (ss == 1) ? C_WARN : C_DIM;

  // 1Hz 采样
  long frames = 0, bytes = 0;
  gs::stats(frames, bytes);
  Uint32 now = SDL_GetTicks();
  if (a.lastSampleT == 0) { a.lastSampleT = now; a.lastSampleF = frames; a.lastSampleB = bytes; }
  if (now - a.lastSampleT >= 1000) {
    float dt = (now - a.lastSampleT) / 1000.0f;
    a.curFps = (frames - a.lastSampleF) / dt;
    a.curMbps = (bytes - a.lastSampleB) * 8.0f / 1e6f / dt;
    if (ss == 2) {
      a.fpsHist.push_back(a.curFps);
      a.brHist.push_back(a.curMbps);
      while (a.fpsHist.size() > 60) a.fpsHist.pop_front();
      while (a.brHist.size() > 60) a.brHist.pop_front();
      if (a.minFps <= 0 || a.curFps < a.minFps) a.minFps = a.curFps;
    }
    a.lastSampleT = now;
    a.lastSampleF = frames;
    a.lastSampleB = bytes;
  }
  if (ss == 1) { a.minFps = 0; }

  // 顶部
  u.text(104, 26, "性能", 28, C_TEXT);
  char sub[128];
  std::snprintf(sub, sizeof sub, "%s · %d×%d · %d FPS 目标", a.cfg.host.c_str(), a.cfg.width,
                a.cfg.height, a.cfg.fps);
  u.text(104, 66, sub, 12, C_MUTED);
  u.circle(856, 40, 5, sc);
  u.text(868, 32, st, 13, sc);
  int rtt = gs::rttMs();
  char rt[32];
  if (rtt >= 0) std::snprintf(rt, sizeof rt, "%d ms", rtt); else std::snprintf(rt, sizeof rt, "--");
  u.text(744, 32, rt, 13, C_DIM);

  // FPS 卡（全宽）
  SDL_Rect c1{104, 96, 872, 190};
  u.roundFill(c1, 10, C_CARD, C_LINE);
  u.text(c1.x + 24, c1.y + 16, "FPS", 12, C_MUTED);
  char big[16];
  std::snprintf(big, sizeof big, "%d", (int)(a.curFps + 0.5f));
  u.text(c1.x + 24, c1.y + 36, big, 62, C_TEXT);
  u.text(c1.x + 24 + u.textW(big, 62) + 8, c1.y + 72, "FPS", 16, C_MUTED);
  char low[96];
  std::snprintf(low, sizeof low, "最低 %d   帧时间 %.1f ms", (int)a.minFps,
                a.curFps > 0.5f ? 1000.0f / a.curFps : 0.0f);
  u.text(c1.x + 24, c1.y + 128, low, 13, C_DIM);
  u.text(c1.x + 24, c1.y + 152, "60 秒窗口 · 1Hz 采样", 11, C_DIM);
  drawSpark(u, SDL_Rect{c1.x + 356, c1.y + 48, 472, 104}, a.fpsHist, 120.0f, C_ACCENT);

  // 延迟 / 码率
  SDL_Rect c2{104, 302, 424, 148};
  u.roundFill(c2, 10, C_CARD, C_LINE);
  u.text(c2.x + 22, c2.y + 16, "延迟", 12, C_MUTED);
  char lat[32];
  if (rtt >= 0) std::snprintf(lat, sizeof lat, "%d", rtt); else std::snprintf(lat, sizeof lat, "--");
  u.text(c2.x + 22, c2.y + 34, lat, 40, C_TEXT);
  u.text(c2.x + 22 + u.textW(lat, 40) + 6, c2.y + 56, "ms", 14, C_MUTED);
  u.text(c2.x + 22, c2.y + 88, "网络 RTT", 11, C_DIM);
  {
    char dl[48], rl[48];
    int dv = gs::decodeMs(), rv = gs::renderMs();
    if (dv >= 0) std::snprintf(dl, sizeof dl, "解码队列  %d ms", dv);
    else std::snprintf(dl, sizeof dl, "解码队列  --");
    if (rv >= 0) std::snprintf(rl, sizeof rl, "渲染队列  %d ms", rv);
    else std::snprintf(rl, sizeof rl, "渲染队列  --");
    u.text(c2.x + 22, c2.y + 106, dl, 11, C_DIM);
    u.text(c2.x + 22, c2.y + 122, rl, 11, C_DIM);
  }

  SDL_Rect c3{552, 302, 424, 148};
  u.roundFill(c3, 10, C_CARD, C_LINE);
  u.text(c3.x + 22, c3.y + 16, "码率", 12, C_MUTED);
  char mb[32];
  std::snprintf(mb, sizeof mb, "%.1f", a.curMbps);
  u.text(c3.x + 22, c3.y + 34, mb, 40, C_TEXT);
  u.text(c3.x + 22 + u.textW(mb, 40) + 6, c3.y + 56, "Mbps", 14, C_MUTED);
  drawSpark(u, SDL_Rect{c3.x + 196, c3.y + 62, 190, 52}, a.brHist, 60.0f, C_ACCENT);

  // 丢包 / 主机
  SDL_Rect c4{104, 466, 424, 136};
  u.roundFill(c4, 10, C_CARD, C_LINE);
  u.text(c4.x + 22, c4.y + 16, "丢包", 12, C_MUTED);
  {
    float lr = gs::lossRate();
    char pk[32];
    if (lr >= 0) std::snprintf(pk, sizeof pk, "%.2f", lr * 100.0f);
    else std::snprintf(pk, sizeof pk, "--");
    u.text(c4.x + 22, c4.y + 34, pk, 34, C_TEXT);
    u.text(c4.x + 22 + u.textW(pk, 34) + 6, c4.y + 52, "%", 14, C_MUTED);
    u.text(c4.x + 22, c4.y + 84, "RTP 丢序 + 损坏 / 视频包", 11, C_DIM);
    u.text(c4.x + 22, c4.y + 102, "FEC 已恢复的不计入", 11, C_DIM);
  }

  SDL_Rect c5{552, 466, 424, 136};
  u.roundFill(c5, 10, C_CARD, C_LINE);
  u.text(c5.x + 22, c5.y + 16, "主机", 12, C_MUTED);
  u.text(c5.x + 22, c5.y + 34, "GPU --   CPU --", 18, C_DIM);
  u.text(c5.x + 22, c5.y + 68, "温度 --   功耗 --", 18, C_DIM);
  u.text(c5.x + 22, c5.y + 104, "需要 PC 侧 agent（RTSS/HWiNFO）", 11, C_DIM);

  if (ss == 1 || ss == 2) {
    u.roundFill(kBtnStop, 10, C_CARD_HI, C_ACCENT);
    u.textCentered(kBtnStop, "断开串流", 20, C_TEXT);
  } else {
    u.text(104, 636, "未在串流 · 回到「设置」选择应用开始", 14, C_DIM);
  }
  u.text(104, 724, "串流中可随时切回「设置」查看或退出", 11, C_DIM);
}

static void drawAbout(App& a, Screen& s) {
  Ui& u = s.ui;
  SDL_Renderer* r = s.ren;
  SDL_SetRenderDrawColor(r, C_BG.r, C_BG.g, C_BG.b, 255);
  SDL_RenderClear(r);
  drawSidebar(a, s, 2);

  u.text(104, 34, "关于", 28, C_TEXT);
  u.text(104, 76, "RG DS Plus · 双屏 Moonlight 客户端", 13, C_MUTED);

  SDL_Rect card{104, 120, 872, 280};
  u.roundFill(card, 12, C_CARD, C_LINE);
  u.text(card.x + 28, card.y + 28, "Moonlight RGDS", 24, C_TEXT);
  u.text(card.x + 28, card.y + 70, "v0.3 · 原生 SDL2 客户端", 15, C_MUTED);
  u.text(card.x + 28, card.y + 112, "协议：moonlight-common-c + libgamestream", 14, C_DIM);
  u.text(card.x + 28, card.y + 140, "视频：mpv + FFmpeg 6.1 + RKMPP 硬解（rkmpp-copy）", 14, C_DIM);
  u.text(card.x + 28, card.y + 168, "音频：Opus（当前静音）", 14, C_DIM);
  u.text(card.x + 28, card.y + 196, "输入：evdev 直读键盘/手柄 → LiSend*Event", 14, C_DIM);

  u.text(104, 440, "操作", 15, C_MUTED);
  u.text(104, 472, "下屏：全部触控操作，左侧栏切换 设置 / 性能 / 关于", 15, C_TEXT);
  u.text(104, 500, "上屏：串流画面（Steam 大屏幕模式）", 15, C_TEXT);
  u.text(104, 528, "串流中：实体键与手柄全部转发给 PC，下屏仍可切标签", 15, C_TEXT);
  u.text(104, 744, "触摸左栏「退出」结束应用", 12, C_DIM);
}

static void drawBot(App& a, Screen& s) {
  switch (a.view) {
    case V_KEYPAD_HOST:
    case V_KEYPAD_PORT: drawKeypad(a, s); break;
    case V_PAIRING: drawPairing(a, s); break;
    case V_APPS: drawApps(a, s); break;
    case V_PERF: drawPerf(a, s); break;
    case V_ABOUT: drawAbout(a, s); break;
    default: drawSettings(a, s); break;
  }
  // 音量 OSD（机身音量键触发，下屏底部居中）
  if (a.volOsdUntil && SDL_GetTicks() < a.volOsdUntil) {
    Ui& u = s.ui;
    int v = audio::volume();
    SDL_Rect box{352, 636, 320, 60};
    u.roundFill(box, 12, C_CARD, C_LINE);
    u.text(box.x + 16, box.y + 10, "音量", 12, C_MUTED);
    char vb[16];
    std::snprintf(vb, sizeof vb, "%d%%", v);
    u.text(box.x + 16 + 52, box.y + 8, vb, 16, C_TEXT);
    SDL_Rect bar{box.x + 16, box.y + 38, 288, 8};
    u.fill(bar, C_LINE);
    bar.w = 288 * v / 100;
    u.fill(bar, C_ACCENT);
  }
}

// ---------- 后台任务 ----------
static void startPairJob(App& a) {
  if (a.pairState.load() == JOB_RUNNING) return;
  a.pin = genPin();
  a.pairState = JOB_RUNNING;
  {
    std::lock_guard<std::mutex> lk(a.mu);
    a.pairMsg = "正在连接服务器…";
    a.appList.clear();
    a.appMsg.clear();
  }
  a.dirty = true;
  std::string host = a.cfg.host;
  int port = a.cfg.port;
  std::string keyDir = dataDir();
  std::string pin = a.pin;
  std::thread([&a, host, port, keyDir, pin]() {
    gs::Server srv;
    if (!gs::probe(srv, host, port, keyDir)) {
      std::lock_guard<std::mutex> lk(a.mu);
      a.pairMsg = "连接失败：" + srv.error;
      a.pairState = JOB_FAIL;
      a.dirty = true;
      return;
    }
    if (!srv.paired && !a.cfg.paired) {
      std::lock_guard<std::mutex> lk(a.mu);
      a.pairMsg = "已连接，请在 PC 输入 PIN…";
      a.dirty = true;
      if (!gs::pair(srv, pin)) {
        std::lock_guard<std::mutex> lk2(a.mu);
        a.pairMsg = "配对失败：" + srv.error;
        a.pairState = JOB_FAIL;
        a.dirty = true;
        return;
      }
    }
    std::string err;
    auto apps = gs::apps(srv, err);
    fprintf(stderr, "[mlrgds] pair job apps n=%zu err=%s\n", apps.size(), err.c_str());
    {
      std::lock_guard<std::mutex> lk(a.mu);
      a.cfg.paired = true;
      saveConfig(a.cfg);
      a.appList = apps;
      a.appMsg = err;
      a.paired = true;
      a.pairMsg = srv.paired ? "配对成功" : "已配对";
      a.pairState = JOB_OK;
      a.dirty = true;
    }
  }).detach();
}

static void startAppsJob(App& a) {
  std::string host = a.cfg.host;
  int port = a.cfg.port;
  std::string keyDir = dataDir();
  std::thread([&a, host, port, keyDir]() {
    gs::Server srv;
    std::string err;
    if (!gs::probe(srv, host, port, keyDir)) {
      std::lock_guard<std::mutex> lk(a.mu);
      a.appMsg = srv.error;
      a.dirty = true;
      return;
    }
    auto list = gs::apps(srv, err);
    std::lock_guard<std::mutex> lk(a.mu);
    a.appList = list;
    a.appMsg = list.empty() ? (err.empty() ? "没有应用" : err) : "";
    a.paired = srv.paired;
    a.dirty = true;
  }).detach();
}

static void startLaunchJob(App& a) {
  fprintf(stderr, "[mlrgds] startLaunchJob st=%d n=%zu sel=%d\n", a.launchState.load(), a.appList.size(), a.appSel);
  if (a.launchState.load() == JOB_RUNNING || a.appList.empty()) return;
  if (a.launchState.load() == JOB_OK && gs::streamState() == 2) {
    setToast(a, "串流进行中 · 点下方「断开串流」可重来");
    return;
  }
  int appId = a.appList[a.appSel].id;
  a.launchState = JOB_RUNNING;
  setToast(a, "正在启动 " + a.appList[a.appSel].name + " …");
  std::string host = a.cfg.host;
  int port = a.cfg.port;
  std::string keyDir = dataDir();
  Config cfg = a.cfg;
  std::thread([&a, host, port, keyDir, cfg, appId]() {
    gs::Server srv;
    std::string err;
    if (!gs::probe(srv, host, port, keyDir)) {
      setToast(a, "连接失败：" + srv.error);
      a.launchState = JOB_FAIL;
      return;
    }
    if (!gs::launch(srv, appId, cfg.width, cfg.height, cfg.fps, cfg.bitrateMbps, err)) {
      setToast(a, "启动失败：" + err);
      a.launchState = JOB_FAIL;
      return;
    }
    a.launchState = JOB_OK;
    setToast(a, "正在建立串流 …");
    a.dirty = true;
    std::string serr;
    gs::startStream(serr);  // 阻塞到流结束（或 stopStream）
    setToast(a, gs::streamState() == 4 ? "串流连接失败" : "串流已结束");
    a.dirty = true;
  }).detach();
}

// ---------- 输入 ----------
static void adjust(App& a, int dir) {
  switch (a.focus) {
    case F_RES:
      if (a.cfg.width == 1280) a.cfg.width = 1920, a.cfg.height = 1080;
      else a.cfg.width = 1280, a.cfg.height = 720;
      break;
    case F_FPS:
      a.cfg.fps = (a.cfg.fps == 60) ? 30 : 60;
      break;
    case F_BITRATE: {
      const int opts[] = {10, 20, 30, 50};
      int idx = 1;
      for (int i = 0; i < 4; ++i) if (opts[i] == a.cfg.bitrateMbps) idx = i;
      idx = (idx + (dir > 0 ? 1 : 3)) % 4;
      a.cfg.bitrateMbps = opts[idx];
      break;
    }
    case F_AUDIO:
      a.cfg.audio = !a.cfg.audio;
      break;
    default:
      return;
  }
  saveConfig(a.cfg);
  a.dirty = true;
}

static void keypadInput(App& a) {
  bool isHost = (a.view == V_KEYPAD_HOST);
  if (a.keyFocus == 11) {
    if (!a.editBuf.empty()) a.editBuf.pop_back();
  } else if (a.keyFocus == 9) {
    if (isHost && a.editBuf.size() < 15 && a.editBuf.find('.') == std::string::npos)
      a.editBuf += '.';
  } else {
    if (a.editBuf.size() < 16) a.editBuf += kKeyChars[a.keyFocus];
  }
  a.dirty = true;
}

static void keypadCommit(App& a) {
  bool isHost = (a.view == V_KEYPAD_HOST);
  bool ok = false;
  if (isHost) {
    // 简单 IPv4 格式校验
    int dots = 0;
    ok = !a.editBuf.empty() && a.editBuf.size() <= 15;
    for (char c : a.editBuf) {
      if (c == '.') dots++;
      else if (c < '0' || c > '9') { ok = false; break; }
    }
    if (dots != 3) ok = false;
    if (ok) a.cfg.host = a.editBuf;
  } else {
    int p = atoi(a.editBuf.c_str());
    ok = p > 0 && p < 65536;
    if (ok) a.cfg.port = p;
  }
  if (!ok) {
    setToast(a, isHost ? "地址格式不对" : "端口范围 1-65535");
    return;
  }
  saveConfig(a.cfg);
  input::startKeyboardReader("/dev/input/event5", "/dev/input/event6");
  input::setEnabled(true);
  input::setSwapAB(a.cfg.swapAB);  // 按键始终转发给 PC，不依赖串流状态
  a.probe.start(a.cfg.host, a.cfg.port);
  a.view = V_SETTINGS;
  a.dirty = true;
}

static void activate(App& a) {
  switch (a.view) {
    case V_KEYPAD_HOST:
    case V_KEYPAD_PORT:
      keypadInput(a);
      return;
    case V_PAIRING:
      if (a.pairState.load() != JOB_RUNNING) startPairJob(a);
      return;
    case V_APPS: {
      int ss = gs::streamState();
      if (a.launchState.load() != JOB_RUNNING && ss != 1 && ss != 2) startLaunchJob(a);
      return;
    }
    default:
      break;
  }

  switch (a.focus) {
    case F_HOST:
      a.editBuf = a.cfg.host;
      a.keyFocus = 0;
      a.view = V_KEYPAD_HOST;
      a.dirty = true;
      break;
    case F_PORT:
      a.editBuf = std::to_string(a.cfg.port);
      a.keyFocus = 0;
      a.view = V_KEYPAD_PORT;
      a.dirty = true;
      break;
    case F_CONNECT: {
      if (a.probe.state() != ProbeState::Online) {
        setToast(a, "无法连接 " + a.cfg.addr());
        break;
      }
      // 配过对的机器重启后靠 serverinfo 的 paired 字段恢复状态
      gs::Server srv;
      if (gs::probe(srv, a.cfg.host, a.cfg.port, dataDir())) a.paired = srv.paired;
      if (!a.paired) {
        setToast(a, "请先配对");
      } else {
        a.view = V_APPS;
        a.dirty = true;
        if (a.appList.empty()) startAppsJob(a);
      }
      break;
    }
    case F_PAIR:
      a.view = V_PAIRING;
      startPairJob(a);
      break;
    default:
      adjust(a, 1);
      break;
  }
}

static void back(App& a) {
  if (gs::streamState() == 1 || gs::streamState() == 2) {
    gs::stopStream();
    setToast(a, "已断开串流");
    a.dirty = true;
    return;
  }
  switch (a.view) {
    case V_KEYPAD_HOST:
    case V_KEYPAD_PORT:
    case V_PAIRING:
    case V_APPS:
      a.view = V_SETTINGS;
      a.dirty = true;
      break;
    default:
      a.running = false;
      break;
  }
}

static void hitTest(App& a, int x, int y) {
  // 全局侧栏：任何页面都能切标签 / 退出
  if (x >= 0 && x < 72) {
    int idx = (y - 140 + 48) / 96;
    if (idx == 0) {
      a.view = a.settingsLast;
      if (a.view == V_KEYPAD_HOST || a.view == V_KEYPAD_PORT) a.view = V_SETTINGS;
      a.dirty = true;
    } else if (idx == 1) {
      if (a.view != V_PERF && a.view != V_ABOUT) a.settingsLast = a.view;
      a.view = V_PERF;
      a.dirty = true;
    } else if (idx == 2) {
      if (a.view != V_PERF && a.view != V_ABOUT) a.settingsLast = a.view;
      a.view = V_ABOUT;
      a.dirty = true;
    }
    else if (idx == 3) {
      if (gs::streamState() == 1 || gs::streamState() == 2) gs::stopStream();
      a.running = false;
    }
    return;
  }
  if (a.view == V_SETTINGS) {
    for (int i = 0; i < 8; ++i) {
      SDL_Rect rc = itemRect(i);
      if (x >= rc.x && x < rc.x + rc.w && y >= rc.y && y < rc.y + rc.h) {
        a.focus = i;
        a.dirty = true;
        if (i == 0 || i == 1) {
          a.editBuf = (i == 0) ? a.cfg.host : std::to_string(a.cfg.port);
          a.keyFocus = 0;
          a.view = (i == 0) ? V_KEYPAD_HOST : V_KEYPAD_PORT;
        } else if (i == 6) {
          a.cfg.swapAB = !a.cfg.swapAB;
          input::setSwapAB(a.cfg.swapAB);
          saveConfig(a.cfg);
        } else if (i != 7) {
          adjust(a, 1);
          saveConfig(a.cfg);
        }
        return;
      }
    }
    if (x >= kBtnStart.x && x < kBtnStart.x + kBtnStart.w &&
        y >= kBtnStart.y && y < kBtnStart.y + kBtnStart.h) {
      a.focus = F_CONNECT;
      activate(a);
      return;
    }
    if (x >= kBtnPair.x && x < kBtnPair.x + kBtnPair.w &&
        y >= kBtnPair.y && y < kBtnPair.y + kBtnPair.h) {
      a.focus = F_PAIR;
      activate(a);
      return;
    }
  } else if (a.view == V_KEYPAD_HOST || a.view == V_KEYPAD_PORT) {
    for (int i = 0; i < 12; ++i) {
      SDL_Rect k = keyRect(i);
      if (x >= k.x && x < k.x + k.w && y >= k.y && y < k.y + k.h) {
        a.keyFocus = i;
        keypadInput(a);
        return;
      }
    }
    if (x >= kKeyOk.x && x < kKeyOk.x + kKeyOk.w && y >= kKeyOk.y && y < kKeyOk.y + kKeyOk.h) {
      keypadCommit(a);
      return;
    }
    if (x >= kKeyCancel.x && x < kKeyCancel.x + kKeyCancel.w &&
        y >= kKeyCancel.y && y < kKeyCancel.y + kKeyCancel.h) {
      back(a);
      return;
    }
  } else if (a.view == V_PAIRING) {
    fprintf(stderr, "[mlrgds] pairing hit x=%d y=%d state=%d\n", x, y, a.pairState.load());
    if (x >= kPairRetry.x && x < kPairRetry.x + kPairRetry.w &&
        y >= kPairRetry.y && y < kPairRetry.y + kPairRetry.h) {
      if (a.pairState.load() != JOB_RUNNING) startPairJob(a);
      return;
    }
    if (x >= kPairBack.x && x < kPairBack.x + kPairBack.w &&
        y >= kPairBack.y && y < kPairBack.y + kPairBack.h) {
      a.view = V_SETTINGS;
      a.dirty = true;
      return;
    }
    return;
  } else if (a.view == V_APPS) {
    fprintf(stderr, "[mlrgds] apps hit x=%d y=%d n=%zu sel=%d st=%d confirm=%d\n",
            x, y, a.appList.size(), a.appSel, a.launchState.load(), (int)a.confirm);
    if (a.confirm) {
      if (x >= kModalCancel.x && x < kModalCancel.x + kModalCancel.w &&
          y >= kModalCancel.y && y < kModalCancel.y + kModalCancel.h) {
        a.confirm = false;
        a.dirty = true;
        return;
      }
      if (x >= kModalGo.x && x < kModalGo.x + kModalGo.w &&
          y >= kModalGo.y && y < kModalGo.y + kModalGo.h) {
        a.confirm = false;
        startLaunchJob(a);
        return;
      }
      return;
    }
    if (x >= kAppsBack.x && x < kAppsBack.x + kAppsBack.w &&
        y >= kAppsBack.y && y < kAppsBack.y + kAppsBack.h) {
      a.view = V_SETTINGS;
      a.dirty = true;
      return;
    }
    if (gs::streamState() == 2) {
      if (x >= kBtnStop.x && x < kBtnStop.x + kBtnStop.w && y >= kBtnStop.y &&
          y < kBtnStop.y + kBtnStop.h) {
        gs::stopStream();
        setToast(a, "已断开串流");
        a.dirty = true;
        return;
      }
    }
    if (!a.appList.empty() && x >= kAppsLaunch.x && x < kAppsLaunch.x + kAppsLaunch.w &&
        y >= kAppsLaunch.y && y < kAppsLaunch.y + kAppsLaunch.h) {
      a.confirm = true;
      a.dirty = true;
      return;
    }
    for (size_t i = 0; i < a.appList.size() && i < 5; ++i) {
      SDL_Rect rc{104, 130 + (int)i * 96, 872, 84};
      if (x >= rc.x && x < rc.x + rc.w && y >= rc.y && y < rc.y + rc.h) {
        a.appSel = (int)i;
        a.dirty = true;
        return;
      }
    }
  } else if (a.view == V_PERF) {
    if ((gs::streamState() == 1 || gs::streamState() == 2) && x >= kBtnStop.x &&
        x < kBtnStop.x + kBtnStop.w && y >= kBtnStop.y && y < kBtnStop.y + kBtnStop.h) {
      gs::stopStream();
      setToast(a, "已断开串流");
      a.dirty = true;
    }
  }
}

static void moveFocus(App& a, int d) {
  if (a.view == V_KEYPAD_HOST || a.view == V_KEYPAD_PORT) {
    a.keyFocus = (a.keyFocus + d + 12) % 12;
  } else if (a.view == V_APPS) {
    int n = (int)a.appList.size();
    if (n > 0) a.appSel = (a.appSel + d + n) % n;
  } else if (a.view == V_SETTINGS) {
    a.focus = (a.focus + d + F_COUNT) % F_COUNT;
  }
  a.dirty = true;
}

static void keypadMove(App& a, int dx, int dy) {
  int i = a.keyFocus;
  int col = i % 3, row = i / 3;
  if (dx) col = (col + dx + 3) % 3;
  if (dy) row = (row + dy + 4) % 4;
  a.keyFocus = row * 3 + col;
  a.dirty = true;
}

static void leftRight(App& a, int dir) {
  if (a.view == V_KEYPAD_HOST || a.view == V_KEYPAD_PORT) keypadMove(a, dir, 0);
  else if (a.view == V_SETTINGS) adjust(a, dir);
}

static void upDown(App& a, int dir) {
  if (a.view == V_KEYPAD_HOST || a.view == V_KEYPAD_PORT) keypadMove(a, 0, dir);
  else moveFocus(a, dir);
}

static void dumpRm(Screen& s, const char* path) {
  const int w = kPanelW, h = kPanelH;
  std::vector<unsigned char> buf((size_t)w * h * 4);
  if (SDL_RenderReadPixels(s.ren, nullptr, SDL_PIXELFORMAT_RGBA8888, buf.data(), w * 4) != 0) {
    std::fprintf(stderr, "[mlrgds] readpixels fail: %s\n", SDL_GetError());
    return;
  }
  FILE* f = std::fopen(path, "wb");
  if (!f) return;
  std::fprintf(f, "P6\n%d %d\n255\n", w, h);
  for (size_t i = 0; i < (size_t)w * h; ++i) {
    std::fputc(buf[i * 4 + 3], f);
    std::fputc(buf[i * 4 + 2], f);
    std::fputc(buf[i * 4 + 1], f);
  }
  std::fclose(f);
  std::fprintf(stderr, "[mlrgds] dumped %s\n", path);
}

int main(int argc, char** argv) {
  bool dumpMode = (argc > 1 && std::strcmp(argv[1], "--dump") == 0);
  bool testMode = (argc > 1 && std::strcmp(argv[1], "--test") == 0);
  std::signal(SIGINT, onSig);
  std::signal(SIGTERM, onSig);

  App a;
  a.confPath = configPath();
  loadConfig(a.cfg);
  std::fprintf(stderr, "[mlrgds] config=%s host=%s port=%d\n", a.confPath.c_str(),
               a.cfg.host.c_str(), a.cfg.port);

  SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_AUDIO) != 0) {
    std::fprintf(stderr, "[mlrgds] SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }
  SDL_GameControllerEventState(SDL_ENABLE);
  audio::setVolume(a.cfg.volume);
  if (!audio::start()) std::fprintf(stderr, "[mlrgds] 音频初始化失败，串流将无声\n");

  const char* fontPath = nullptr;
  for (auto* f : kFontCandidates) {
    if (access(f, R_OK) == 0) { fontPath = f; break; }
  }
  if (!fontPath) {
    std::fprintf(stderr, "[mlrgds] no usable font\n");
    SDL_Quit();
    return 1;
  }

  int nd = SDL_GetNumVideoDisplays();
  std::fprintf(stderr, "[mlrgds] displays=%d\n", nd);

  auto makeScreen = [&](Screen& s, int display, bool full) -> bool {
    s.win = SDL_CreateWindow("Moonlight RGDS",
                             display == 0 ? SDL_WINDOWPOS_CENTERED_DISPLAY(0)
                                          : SDL_WINDOWPOS_CENTERED_DISPLAY(1),
                             0, kPanelW, kPanelH, 0);
    if (!s.win) return false;
    if (full) SDL_SetWindowFullscreen(s.win, SDL_WINDOW_FULLSCREEN);
    s.ren = SDL_CreateRenderer(s.win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!s.ren) s.ren = SDL_CreateRenderer(s.win, -1, SDL_RENDERER_SOFTWARE);
    if (!s.ren) return false;
    s.ok = s.ui.init(s.ren, fontPath);
    int w = 0, h = 0;
    SDL_GetWindowSize(s.win, &w, &h);
    SDL_RendererInfo ri{};
    SDL_GetRendererInfo(s.ren, &ri);
    std::fprintf(stderr, "[mlrgds] display%d window %dx%d renderer=%s ok=%d\n",
                 display, w, h, ri.name ? ri.name : "?", (int)s.ok);
    return s.ok;
  };

  if (!makeScreen(a.top, 0, true)) {
    std::fprintf(stderr, "[mlrgds] top screen init failed\n");
    SDL_Quit();
    return 1;
  }
  if (nd >= 2) makeScreen(a.bot, 1, true);

  SDL_GameController* gc = nullptr;
  if (SDL_NumJoysticks() > 0) {
    gc = SDL_GameControllerOpen(0);
    std::fprintf(stderr, "[mlrgds] joystick0=%s controller=%s\n",
                 SDL_JoystickNameForIndex(0), gc ? "open" : "closed");
  }

  input::startKeyboardReader("/dev/input/event5", "/dev/input/event6");
  input::setEnabled(true);
  input::setSwapAB(a.cfg.swapAB);  // 按键始终转发给 PC，不依赖串流状态
  a.probe.start(a.cfg.host, a.cfg.port);
  std::fprintf(stderr, "[mlrgds] probing %s\n", a.cfg.addr().c_str());

  if (testMode) {
    std::fprintf(stderr, "[mlrgds] test mode: auto probe/apps/launch\n");
    std::thread([&a]() {
      gs::Server srv; std::string err;
      if (!gs::probe(srv, a.cfg.host, a.cfg.port, dataDir())) {
        std::fprintf(stderr, "[test] probe fail: %s\n", srv.error.c_str()); return;
      }
      auto apps = gs::apps(srv, err);
      std::fprintf(stderr, "[test] apps=%zu err=%s\n", apps.size(), err.c_str());
      if (apps.empty()) return;
      if (!gs::launch(srv, apps[0].id, a.cfg.width, a.cfg.height, a.cfg.fps,
                      a.cfg.bitrateMbps, err)) {
        std::fprintf(stderr, "[test] launch fail: %s\n", err.c_str()); return;
      }
      std::fprintf(stderr, "[test] launched %s, streaming\n", apps[0].name.c_str());
      gs::startStream(err);
      std::fprintf(stderr, "[test] stream end state=%d\n", gs::streamState());
    }).detach();
  }

  if (dumpMode) {
    SDL_Delay(300);
    const char* dv = getenv("MLRGDS_DUMP_VIEW");
    if (dv && !std::strcmp(dv, "perf")) {
      a.view = V_PERF;
      // 仅用于看版式：造一段历史曲线
      for (int i = 0; i < 60; ++i) a.fpsHist.push_back(57 + (i % 7) - 3);
      for (int i = 0; i < 60; ++i) a.brHist.push_back(21 + (i % 5) * 0.6f);
      a.curFps = 59; a.minFps = 48; a.curMbps = 22.4f;
    } else if (dv && !std::strcmp(dv, "apps")) {
      a.view = V_APPS;
      gFakeStream = true;
      a.appList.push_back({0, "Steam Big Picture"});
      a.appList.push_back({1, "Desktop"});
      a.stickRx = 14000; a.stickRy = -7000;
      a.stickActive = true;
    }
    drawTop(a, a.top);
    dumpRm(a.top, "/tmp/dump_top.ppm");
    if (a.bot.ok) { drawBot(a, a.bot); dumpRm(a.bot, "/tmp/dump_bot.ppm"); }
    a.probe.stop();
    input::stopKeyboardReader();
    if (a.bot.ok) { a.bot.ui.shutdown(); SDL_DestroyRenderer(a.bot.ren); SDL_DestroyWindow(a.bot.win); }
    a.top.ui.shutdown();
    SDL_DestroyRenderer(a.top.ren);
    SDL_DestroyWindow(a.top.win);
    SDL_Quit();
    return 0;
  }

  while (a.running && !g_sig) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      switch (e.type) {
        case SDL_QUIT:
          a.running = false;
          break;
        case SDL_KEYDOWN:
        case SDL_KEYUP:
          // 下屏纯触控：实体键全部服务串流；键盘由 evdev 线程直读转发
          break;
        case SDL_CONTROLLERBUTTONDOWN:
          if (input::enabled()) input::controllerButton(e.cbutton.button, true);
          break;
        case SDL_CONTROLLERBUTTONUP:
          if (input::enabled()) input::controllerButton(e.cbutton.button, false);
          break;
        case SDL_CONTROLLERAXISMOTION:
          if (input::enabled()) input::controllerAxis(e.caxis.axis, e.caxis.value);
          break;
        case SDL_FINGERDOWN: {
          // Weston 把触摸设备关联在 DSI-1 上，事件总是落到上屏窗口；
          // 两屏同尺寸，坐标即下屏内坐标，由 mouse 事件统一处理，这里只记日志。
          fprintf(stderr, "[mlrgds] finger down f=%d x=%.3f y=%.3f win=%u\n",
                  (int)e.tfinger.fingerId, e.tfinger.x, e.tfinger.y,
                  (unsigned)e.tfinger.windowID);
          break;
        }
        case SDL_MOUSEBUTTONDOWN: {
          fprintf(stderr, "[mlrgds] mouse down x=%d y=%d win=%u\n",
                  e.button.x, e.button.y, (unsigned)e.button.windowID);
          if (a.bot.ok && a.bot.win && gs::streamState() == 2) {
            float dx = (float)(e.button.x - kStickCx), dy = (float)(e.button.y - kStickCy);
            if (dx * dx + dy * dy <= (kStickR + 16) * (kStickR + 16)) {
              a.stickActive = true;
              a.stickAnchorX = (float)e.button.x;
              a.stickAnchorY = (float)e.button.y;
              updateStick(a, e.button.x, e.button.y);
              a.dirty = true;
              break;
            }
          }
          if (a.bot.ok && a.bot.win) hitTest(a, e.button.x, e.button.y);
          break;
        }
        case SDL_MOUSEMOTION: {
          if (a.stickActive) {
            updateStick(a, e.motion.x, e.motion.y);
            a.dirty = true;
          }
          break;
        }
        case SDL_MOUSEBUTTONUP: {
          if (a.stickActive) {
            a.stickActive = false;
            a.stickRx = a.stickRy = 0;
            input::setRightStick(0, 0);
            a.dirty = true;
          }
          break;
        }
        default:
          break;
      }
    }

    if (a.view == V_PAIRING && a.pairState.load() == JOB_OK) {
      a.view = V_APPS;
      a.pairState = JOB_IDLE;
      a.dirty = true;
    }
    int st = (int)a.probe.state();
    if (st != a.lastProbe) { a.lastProbe = st; a.dirty = true; }
    int ss = gs::streamState();
    {
      static int lastVol = -1;
      int v = audio::volume();
      if (v != lastVol) {
        if (lastVol >= 0) {
          a.cfg.volume = v;
          saveConfig(a.cfg);
          a.volOsdUntil = SDL_GetTicks() + 1500;
        }
        lastVol = v;
      }
      if (a.volOsdUntil && SDL_GetTicks() < a.volOsdUntil) a.dirty = true;
    }
    if (ss != a.lastStream) {
      if (ss != 2 && a.stickActive) {
        a.stickActive = false;
        a.stickRx = a.stickRy = 0;
        input::setRightStick(0, 0);
      }
      a.lastStream = ss;
      a.dirty = true;
    }
    if (SDL_GetTicks() >= a.toastUntil && !a.toast.empty()) { a.toast.clear(); a.dirty = true; }

    if (a.dirty) {
      // 串流中上屏交给 mpv 的 dmabuf-wayland 全屏窗口，SDL 不再覆盖它
      bool streaming = (gs::streamState() == 1 || gs::streamState() == 2);
      if (!streaming) {
        drawTop(a, a.top);
        SDL_RenderPresent(a.top.ren);
      }
      if (a.bot.ok) {
        drawBot(a, a.bot);
        SDL_RenderPresent(a.bot.ren);
      }
      a.dirty = false;
    }
    SDL_Delay(16);
  }

  a.probe.stop();
  if (gc) SDL_GameControllerClose(gc);
  if (a.bot.ok) { a.bot.ui.shutdown(); SDL_DestroyRenderer(a.bot.ren); SDL_DestroyWindow(a.bot.win); }
  a.top.ui.shutdown();
  SDL_DestroyRenderer(a.top.ren);
  SDL_DestroyWindow(a.top.win);
  SDL_Quit();
  std::fprintf(stderr, "[mlrgds] exit\n");
  return 0;
}
