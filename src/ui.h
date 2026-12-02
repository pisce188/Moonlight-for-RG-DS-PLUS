// Moonlight RGDS — 极简 2D 绘制层（SDL2 + SDL_ttf）
#pragma once

#include "common.h"
#include <SDL_ttf.h>
#include <map>
#include <string>

class Ui {
public:
  bool init(SDL_Renderer* r, const char* fontPath);
  void shutdown();

  SDL_Renderer* renderer() const { return r_; }
  int textW(const std::string& s, int px);
  void text(int x, int y, const std::string& s, int px, Color c);
  void textCentered(const SDL_Rect& rc, const std::string& s, int px, Color c);

  void fill(const SDL_Rect& rc, Color c);
  void frame(const SDL_Rect& rc, Color c, int t = 1);
  void roundFill(const SDL_Rect& rc, int radius, Color fillC, Color borderC);
  void hline(int x, int y, int w, Color c);
  void line(int x1, int y1, int x2, int y2, Color c);
  void circle(int cx, int cy, int rad, Color c);
  void disc(int cx, int cy, int rad, Color c, int alpha = 255);  // 半透明填充圆

private:
  SDL_Texture* textureFor(const std::string& s, int px, Color c);

  SDL_Renderer* r_ = nullptr;
  TTF_Font* font_ = nullptr;
  std::map<std::string, SDL_Texture*> cache_;
};
