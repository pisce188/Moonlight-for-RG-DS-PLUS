#include "input.h"

#include "audio.h"

#include <SDL.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/input.h>
#include <map>
#include <mutex>
#include <thread>
#include <sys/ioctl.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <thread>

extern "C" {
#include <Limelight.h>
}

namespace input {

static std::atomic<bool> g_on{false};
static std::atomic<bool> g_run{false};
static std::thread g_thr;
static int g_kbdFd = -1;
static int g_dirFd = -1;
static std::thread g_dirThr;

static int g_flags = 0;
static int g_lt = 0, g_rt = 0;
static short g_lx = 0, g_ly = 0, g_rx = 0, g_ry = 0;
static std::atomic<bool> g_swapAB{false};
static std::mutex g_mu;

void setSwapAB(bool on) { g_swapAB = on; }

void setEnabled(bool on) {
  g_on = on;
  if (!on) reset();
}
bool enabled() { return g_on; }

static int vkFromKeyCode(unsigned short code) {
  switch (code) {
    case KEY_UP: return 0x26;
    case KEY_DOWN: return 0x28;
    case KEY_LEFT: return 0x25;
    case KEY_RIGHT: return 0x27;
    case KEY_ENTER: return 0x0D;
    case KEY_ESC: return 0x1B;
    case KEY_TAB: return 0x09;
    case KEY_SPACE: return 0x20;
    case KEY_BACKSPACE: return 0x08;
    case KEY_LEFTSHIFT: return 0xA0;
    case KEY_LEFTCTRL: return 0xA2;
    case KEY_LEFTALT: return 0xA4;
    case KEY_F1: return 0x70;
    case KEY_F2: return 0x71;
    case KEY_F3: return 0x72;
    case KEY_F4: return 0x73;
    case KEY_F5: return 0x74;
    case KEY_F6: return 0x75;
    case KEY_F7: return 0x76;
    case KEY_F8: return 0x77;
    case KEY_F9: return 0x78;
    case KEY_F10: return 0x79;
    case KEY_F11: return 0x7A;
    case KEY_F12: return 0x7B;
    default: break;
  }
  if (code >= KEY_A && code <= KEY_Z) return 'A' + (code - KEY_A);
  if (code >= KEY_1 && code <= KEY_9) return '1' + (code - KEY_1);
  if (code == KEY_0) return '0';
  return 0;
}

static void emitKey(int vk, bool down) {
  if (!g_on || vk == 0) return;
  LiSendKeyboardEvent((short)vk, down ? KEY_ACTION_DOWN : KEY_ACTION_UP, 0);
}

// 设备 "ANBERNIC-rk3568-keys" 同时是 kbd/js0（gpio-keys-polled），
// SDL2 在 Buildroot 上枚举不到它，所以手柄也走这条 evdev 通道。
static void sendController();

// 实测布局（2026-12-01 用户逐个键确认）：
// 304 A / 305 B / 306 Y / 307 X / 308 L1 / 309 R1 /
// 310 select(+) / 311 start(-) / 312 菜单 / 314 L2 / 315 R2
static int flagFromBtn(unsigned short code) {
  switch (code) {
    case BTN_SOUTH: return g_swapAB ? B_FLAG : A_FLAG;  // 304
    case BTN_EAST:  return g_swapAB ? A_FLAG : B_FLAG;  // 305
    case BTN_C:     return g_swapAB ? X_FLAG : Y_FLAG;  // 306
    case BTN_NORTH: return g_swapAB ? Y_FLAG : X_FLAG;  // 307
    case BTN_WEST:  return LB_FLAG;       // 308 L1
    case BTN_Z:     return RB_FLAG;       // 309 R1
    case BTN_TL:    return PLAY_FLAG;     // 310 select -> "+"
    case BTN_TR:    return BACK_FLAG;     // 311 start -> "-"
    case BTN_TL2:   return SPECIAL_FLAG;  // 312 菜单
    case BTN_MODE:  return SPECIAL_FLAG;  // 316
    case BTN_THUMBL: return LS_CLK_FLAG;
    case BTN_THUMBR: return RS_CLK_FLAG;
    default: return 0;
  }
}

static std::map<int, struct input_absinfo> g_abs;

static short absNorm(int code, int val) {
  auto it = g_abs.find(code);
  if (it == g_abs.end()) return 0;
  const auto& a = it->second;
  int center = (a.minimum + a.maximum) / 2;
  int range = (a.maximum - a.minimum) / 2;
  if (range <= 0) return 0;
  long v = (long)(val - center) * 32767 / range;
  if (v > 32767) v = 32767;
  if (v < -32767) v = -32767;
  return (short)v;
}

static void handleAbs(unsigned short code, int val) {
  std::lock_guard<std::mutex> lk(g_mu);
  switch (code) {
    // 方向键实测就在 event5 的 HAT 轴上（值 -1/0/1），absinfo 报 0..1 是驱动写错了
    case ABS_HAT0X:
      g_flags &= ~(LEFT_FLAG | RIGHT_FLAG);
      if (val < 0) g_flags |= LEFT_FLAG;
      else if (val > 0) g_flags |= RIGHT_FLAG;
      break;
    case ABS_HAT0Y:
      g_flags &= ~(UP_FLAG | DOWN_FLAG);
      if (val < 0) g_flags |= UP_FLAG;
      else if (val > 0) g_flags |= DOWN_FLAG;
      break;
    case ABS_Z: g_lx = absNorm(code, val); break;   // 左摇杆左右
    case ABS_RX: g_ly = (short)-absNorm(code, val); break;  // 左摇杆上下（实测在 RX，方向相反）
    case ABS_RZ:
    case ABS_RY: break;                             // 本机无右摇杆
    default: return;
  }
  sendController();
}

static void readerLoop(int fd) {
  struct input_event ev;
  while (g_run.load()) {
    ssize_t n = read(fd, &ev, sizeof(ev));
    if (n != (ssize_t)sizeof(ev)) {
      if (!g_run.load()) break;
      usleep(2000);
      continue;
    }
    if (ev.type == EV_ABS) {
      static int na = 0;
      if ((na++ % 40) == 0) std::fprintf(stderr, "[input] abs code=%d val=%d\n", ev.code, ev.value);
      handleAbs(ev.code, ev.value);
      continue;
    }
    if (ev.type != EV_KEY) continue;
    // 手柄区：BTN_SOUTH..BTN_THUMBR
    {
      static int nk = 0;
      if ((nk++ % 12) == 0) std::fprintf(stderr, "[input] key code=%d val=%d\n", ev.code, ev.value);
    }
    // 机身音量键：不进串流键盘转发，直接调软件音量
    if (ev.code == KEY_VOLUMEUP || ev.code == KEY_VOLUMEDOWN) {
      if (ev.value) audio::adjust(ev.code == KEY_VOLUMEUP ? 5 : -5);
      continue;
    }
    int flag = flagFromBtn(ev.code);
    if (flag) {
      std::lock_guard<std::mutex> lk(g_mu);
      if (ev.value) g_flags |= flag; else g_flags &= ~flag;
      sendController();
      continue;
    }
    if (ev.code == BTN_SELECT || ev.code == BTN_START) {
      std::lock_guard<std::mutex> lk(g_mu);
      if (ev.code == BTN_SELECT) g_lt = ev.value ? 255 : 0;  // 314 L2
      else g_rt = ev.value ? 255 : 0;                         // 315 R2
      sendController();
      continue;
    }
    const int vk = vkFromKeyCode(ev.code);
    if (vk) emitKey(vk, ev.value != 0);
  }
}

// 方向键在独立设备 "dierct-keys-polled"(event6)：KEY_UP/DOWN/LEFT/RIGHT
static void dirLoop(int fd) {
  struct input_event ev;
  while (g_run) {
    ssize_t n = read(fd, &ev, sizeof ev);
    if (n == (ssize_t)sizeof ev) {
      if (ev.type != EV_KEY) continue;
      int flag = 0;
      switch (ev.code) {
        case KEY_UP: flag = UP_FLAG; break;
        case KEY_DOWN: flag = DOWN_FLAG; break;
        case KEY_LEFT: flag = LEFT_FLAG; break;
        case KEY_RIGHT: flag = RIGHT_FLAG; break;
        default: continue;
      }
      std::lock_guard<std::mutex> lk(g_mu);
      if (ev.value) g_flags |= flag; else g_flags &= ~flag;
      sendController();
    } else if (n < 0 && errno != EAGAIN && errno != EINTR) {
      break;
    } else {
      std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
  }
}

void startKeyboardReader(const char* devPath, const char* dirPath) {
  if (!devPath || g_kbdFd >= 0) return;
  int fd = open(devPath, O_RDONLY | O_NONBLOCK);
  if (fd < 0) {
    std::fprintf(stderr, "[input] 打不开 %s\n", devPath);
    return;
  }
  for (int code : {ABS_X, ABS_Y, ABS_Z, ABS_RX, ABS_RY, ABS_RZ, ABS_HAT0X, ABS_HAT0Y}) {
    struct input_absinfo ai{};
    if (ioctl(fd, EVIOCGABS(code), &ai) == 0) g_abs[code] = ai;
  }
  std::fprintf(stderr, "[input] abs axes=%zu\n", g_abs.size());
  g_kbdFd = fd;
  g_run = true;
  g_thr = std::thread([fd]() { readerLoop(fd); });

  if (dirPath) {
    int dfd = open(dirPath, O_RDONLY | O_NONBLOCK);
    if (dfd >= 0) {
      g_dirFd = dfd;
      g_dirThr = std::thread([dfd]() { dirLoop(dfd); });
      std::fprintf(stderr, "[input] d-pad device=%s\n", dirPath);
    } else {
      std::fprintf(stderr, "[input] 打不开方向键设备 %s\n", dirPath);
    }
  }
}

void stopKeyboardReader() {
  if (g_kbdFd < 0 && g_dirFd < 0) return;
  g_run = false;
  if (g_thr.joinable()) g_thr.join();
  if (g_dirThr.joinable()) g_dirThr.join();
  if (g_kbdFd >= 0) { close(g_kbdFd); g_kbdFd = -1; }
  if (g_dirFd >= 0) { close(g_dirFd); g_dirFd = -1; }
}

static void sendController() {
  static int ns = 0;
  if ((ns++ % 20) == 0)
    std::fprintf(stderr, "[input] send flags=0x%x lt=%d rt=%d lx=%d ly=%d rx=%d ry=%d on=%d\n",
                 g_flags, g_lt, g_rt, g_lx, g_ly, g_rx, g_ry, (int)g_on.load());
  if (!g_on) return;
  LiSendControllerEvent(g_flags, (unsigned char)g_lt, (unsigned char)g_rt, g_lx, g_ly, g_rx, g_ry);
}

void controllerButton(int sdlButton, bool down) {
  int flag = 0;
  switch (sdlButton) {
    case SDL_CONTROLLER_BUTTON_A: flag = A_FLAG; break;
    case SDL_CONTROLLER_BUTTON_B: flag = B_FLAG; break;
    case SDL_CONTROLLER_BUTTON_X: flag = X_FLAG; break;
    case SDL_CONTROLLER_BUTTON_Y: flag = Y_FLAG; break;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: flag = UP_FLAG; break;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: flag = DOWN_FLAG; break;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: flag = LEFT_FLAG; break;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: flag = RIGHT_FLAG; break;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: flag = LB_FLAG; break;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: flag = RB_FLAG; break;
    case SDL_CONTROLLER_BUTTON_BACK: flag = BACK_FLAG; break;
    case SDL_CONTROLLER_BUTTON_START: flag = PLAY_FLAG; break;
    case SDL_CONTROLLER_BUTTON_LEFTSTICK: flag = LS_CLK_FLAG; break;
    case SDL_CONTROLLER_BUTTON_RIGHTSTICK: flag = RS_CLK_FLAG; break;
    case SDL_CONTROLLER_BUTTON_GUIDE: flag = SPECIAL_FLAG; break;
    default: return;
  }
  std::lock_guard<std::mutex> lk(g_mu);
  if (down) g_flags |= flag;
  else g_flags &= ~flag;
  sendController();
}

void controllerAxis(int sdlAxis, int value) {
  std::lock_guard<std::mutex> lk(g_mu);
  switch (sdlAxis) {
    case SDL_CONTROLLER_AXIS_LEFTX: g_lx = (short)value; break;
    case SDL_CONTROLLER_AXIS_LEFTY: g_ly = (short)value; break;
    case SDL_CONTROLLER_AXIS_RIGHTX: g_rx = (short)value; break;
    case SDL_CONTROLLER_AXIS_RIGHTY: g_ry = (short)value; break;
    case SDL_CONTROLLER_AXIS_TRIGGERLEFT: g_lt = value * 255 / 32767; break;
    case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: g_rt = value * 255 / 32767; break;
    default: return;
  }
  sendController();
}

void setRightStick(short rx, short ry) {
  g_rx = rx;
  g_ry = ry;
  sendController();
}

void reset() {
  std::lock_guard<std::mutex> lk(g_mu);
  g_flags = 0;
  g_lt = g_rt = 0;
  g_lx = g_ly = g_rx = g_ry = 0;
}

}  // namespace input
