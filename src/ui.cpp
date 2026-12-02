#include "ui.h"
#include <cmath>
#include <cstdio>

static std::string texKey(const std::string& s, int px, Color c) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "|%d|%d|%d|%d|%d", px, (int)c.r, (int)c.g, (int)c.b, (int)c.a);
  return s + buf;
}

static void fillCircle(SDL_Renderer* r, int cx, int cy, int rad, Color c) {
  SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
  for (int dy = -rad; dy <= rad; ++dy) {
    int dx = (int)std::sqrt((double)(rad * rad - dy * dy));
    SDL_RenderDrawLine(r, cx - dx, cy + dy, cx + dx, cy + dy);
  }
}

bool Ui::init(SDL_Renderer* r, const char* fontPath) {
  r_ = r;
  if (TTF_Init() != 0) return false;
  font_ = TTF_OpenFont(fontPath, 18);
  return font_ != nullptr;
}

void Ui::shutdown() {
  for (auto& kv : cache_) SDL_DestroyTexture(kv.second);
  cache_.clear();
  if (font_) { TTF_CloseFont(font_); font_ = nullptr; }
  TTF_Quit();
}

SDL_Texture* Ui::textureFor(const std::string& s, int px, Color c) {
  std::string key = texKey(s, px, c);
  auto it = cache_.find(key);
  if (it != cache_.end()) return it->second;

  TTF_SetFontSize(font_, px);
  SDL_Color sc{c.r, c.g, c.b, c.a};
  SDL_Surface* surf = TTF_RenderUTF8_Blended(font_, s.c_str(), sc);
  if (!surf) return nullptr;
  SDL_Texture* t = SDL_CreateTextureFromSurface(r_, surf);
  SDL_FreeSurface(surf);
  if (!t) return nullptr;
  SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
  cache_[key] = t;
  return t;
}

int Ui::textW(const std::string& s, int px) {
  TTF_SetFontSize(font_, px);
  int w = 0, h = 0;
  if (TTF_SizeUTF8(font_, s.c_str(), &w, &h) != 0) return 0;
  return w;
}

void Ui::text(int x, int y, const std::string& s, int px, Color c) {
  SDL_Texture* t = textureFor(s, px, c);
  if (!t) return;
  int w = 0, h = 0;
  SDL_QueryTexture(t, nullptr, nullptr, &w, &h);
  SDL_Rect dst{x, y, w, h};
  SDL_RenderCopy(r_, t, nullptr, &dst);
}

void Ui::textCentered(const SDL_Rect& rc, const std::string& s, int px, Color c) {
  int w = textW(s, px);
  text(rc.x + (rc.w - w) / 2, rc.y + (rc.h - px) / 2, s, px, c);
}

void Ui::fill(const SDL_Rect& rc, Color c) {
  SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
  SDL_RenderFillRect(r_, &rc);
}

void Ui::frame(const SDL_Rect& rc, Color c, int t) {
  SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
  for (int i = 0; i < t; ++i) {
    SDL_Rect rr{rc.x + i, rc.y + i, rc.w - 2 * i, rc.h - 2 * i};
    SDL_RenderDrawRect(r_, &rr);
  }
}

void Ui::line(int x1, int y1, int x2, int y2, Color c) {
  SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
  SDL_RenderDrawLine(r_, x1, y1, x2, y2);
}

void Ui::hline(int x, int y, int w, Color c) {
  SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, c.a);
  SDL_RenderDrawLine(r_, x, y, x + w, y);
}

void Ui::roundFill(const SDL_Rect& rc, int radius, Color fillC, Color borderC) {
  if (radius < 1) radius = 1;
  if (radius * 2 > rc.h) radius = rc.h / 2;
  if (radius * 2 > rc.w) radius = rc.w / 2;

  // 外框（border 色整块）
  fill(SDL_Rect{rc.x + radius, rc.y, rc.w - 2 * radius, rc.h}, borderC);
  fill(SDL_Rect{rc.x, rc.y + radius, radius, rc.h - 2 * radius}, borderC);
  fill(SDL_Rect{rc.x + rc.w - radius, rc.y + radius, radius, rc.h - 2 * radius}, borderC);
  fillCircle(r_, rc.x + radius, rc.y + radius, radius, borderC);
  fillCircle(r_, rc.x + rc.w - radius - 1, rc.y + radius, radius, borderC);
  fillCircle(r_, rc.x + radius, rc.y + rc.h - radius - 1, radius, borderC);
  fillCircle(r_, rc.x + rc.w - radius - 1, rc.y + rc.h - radius - 1, radius, borderC);

  // 内填充
  SDL_Rect in{rc.x + 1, rc.y + 1, rc.w - 2, rc.h - 2};
  int r2 = radius - 1;
  if (r2 < 1) { fill(in, fillC); return; }
  fill(SDL_Rect{in.x + r2, in.y, in.w - 2 * r2, in.h}, fillC);
  fill(SDL_Rect{in.x, in.y + r2, r2, in.h - 2 * r2}, fillC);
  fill(SDL_Rect{in.x + in.w - r2, in.y + r2, r2, in.h - 2 * r2}, fillC);
  fillCircle(r_, in.x + r2, in.y + r2, r2, fillC);
  fillCircle(r_, in.x + in.w - r2 - 1, in.y + r2, r2, fillC);
  fillCircle(r_, in.x + r2, in.y + in.h - r2 - 1, r2, fillC);
  fillCircle(r_, in.x + in.w - r2 - 1, in.y + in.h - r2 - 1, r2, fillC);
}

void Ui::circle(int cx, int cy, int rad, Color c) {
  fillCircle(r_, cx, cy, rad, c);
}

void Ui::disc(int cx, int cy, int rad, Color c, int alpha) {
  SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
  SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, (Uint8)alpha);
  for (int dy = -rad; dy <= rad; ++dy) {
    int dx = (int)std::sqrt((double)(rad * rad - dy * dy));
    SDL_RenderDrawLine(r_, cx - dx, cy + dy, cx + dx, cy + dy);
  }
  SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_NONE);
}
