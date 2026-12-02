// Moonlight RGDS — 共用常量与配置结构
#pragma once

#include <SDL2/SDL.h>
#include <string>
#include <cstdint>

constexpr int kPanelW = 1024;
constexpr int kPanelH = 768;

struct Color {
  Uint8 r, g, b, a;
};

// 深色主题（与 perf-hub / bili 风格一致）
constexpr Color C_BG        {0x0B, 0x0F, 0x14, 255};
constexpr Color C_PANEL     {0x0F, 0x14, 0x1A, 255};
constexpr Color C_CARD      {0x15, 0x1B, 0x23, 255};
constexpr Color C_CARD_HI   {0x1B, 0x23, 0x2D, 255};
constexpr Color C_LINE      {0x25, 0x2E, 0x3A, 255};
constexpr Color C_TEXT      {0xE6, 0xED, 0xF3, 255};
constexpr Color C_MUTED     {0x8A, 0x94, 0xA6, 255};
constexpr Color C_DIM       {0x5A, 0x64, 0x74, 255};
constexpr Color C_ACCENT    {0x3D, 0xDC, 0x97, 255};
constexpr Color C_ACCENT_DK {0x1F, 0x7A, 0x55, 255};
constexpr Color C_WARN      {0xF2, 0xB8, 0x4B, 255};
constexpr Color C_BAD       {0xE8, 0x5D, 0x5D, 255};

struct Config {
  std::string host = "192.168.1.100";
  int port = 47989;        // Sunshine HTTP 控制端口
  int width = 1280;
  int height = 720;
  int fps = 60;
  int bitrateMbps = 20;    // 10 / 20 / 30 / 50
  bool audio = true;
  bool swapAB = false;  // A/B、X/Y 互换
  bool paired = false;   // 已成功配对（持久化，避免重复配对）
  int volume = 80;       // 软件音量 0..100

  // 只读派生
  std::string addr() const { return host + ":" + std::to_string(port); }
};

enum class ProbeState { Unknown, Probing, Online, Offline };

// 返回配置目录（无尾斜杠）
std::string dataDir();
std::string configPath();
void loadConfig(Config& c);
void saveConfig(const Config& c);
