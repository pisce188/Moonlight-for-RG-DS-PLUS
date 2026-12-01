#pragma once
// mpv 子进程视频 sink：moonlight 的 Annex-B 码流经管道喂给 mpv，
// 由 mpv 用 rkmpp 硬解 + dmabuf-wayland 零拷贝直接把帧交给 Weston（上屏）。
// 复用 bili-rg-ds-plus 已验证的播放器组合，不自建解码器。
#include <cstddef>
#include <string>

namespace stream {

// bin/libDir 指向包内 mpv/bin/mpv 与 mpv/lib（含 libavcodec 60 / libmpv / librockchip_mpp）。
bool startMpv(const std::string& bin, const std::string& libDir, int width, int height, int fps);
void submit(const void* data, std::size_t len);  // 非阻塞写，管道满则丢帧
void stopMpv();
bool running();
// FIFO 里还没被 mpv 读走的字节数（背压指标）
int backlogBytes();

}  // namespace stream
