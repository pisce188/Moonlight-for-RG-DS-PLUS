#include "stream.h"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace stream {

static int g_fd = -1;
static pid_t g_pid = -1;
static const char* kFifo = "/tmp/mlrgds-mpv.fifo";

bool running() { return g_fd >= 0; }

int backlogBytes() {
  if (g_fd < 0) return 0;
  int n = 0;
  if (ioctl(g_fd, FIONREAD, &n) == 0 && n > 0) return n;
  return 0;
}

bool startMpv(const std::string& bin, const std::string& libDir, int width, int height, int fps) {
  if (g_fd >= 0) return true;
  if (access(bin.c_str(), X_OK) != 0) {
    std::fprintf(stderr, "[stream] mpv 不可执行：%s\n", bin.c_str());
    return false;
  }
  signal(SIGPIPE, SIG_IGN);  // mpv 退出后写 FIFO 返回 EPIPE，不要杀掉主进程
  (void)width;
  (void)height;

  // 不用 stdin 管道：mpv 对 "-" 走 pipe:// 协议，读不到数据会当成 EOF，
  // 表现为只播一两秒就停。改用 FIFO 路径，mpv 走 file:// 语义会阻塞等数据。
  // O_RDWR 打开：进程自己持有写端，避免 mpv 读端看到 EOF。
  unlink(kFifo);
  if (mkfifo(kFifo, 0600) != 0 && errno != EEXIST) {
    std::fprintf(stderr, "[stream] mkfifo 失败: %s\n", std::strerror(errno));
    return false;
  }
  int fd = open(kFifo, O_RDWR);  // 阻塞写：宁可拖慢取流也不丢帧（丢一帧会断 H264 参考链）
  if (fd < 0) {
    std::fprintf(stderr, "[stream] open fifo 失败: %s\n", std::strerror(errno));
    return false;
  }

  const std::string fpsArg = "--container-fps-override=" + std::to_string(fps > 0 ? fps : 60);

  pid_t pid = fork();
  if (pid < 0) {
    close(fd);
    return false;
  }
  if (pid == 0) {
    close(fd);
    if (!libDir.empty()) setenv("LD_LIBRARY_PATH", libDir.c_str(), 1);
    setenv("XDG_RUNTIME_DIR", "/var/run", 1);
    setenv("WAYLAND_DISPLAY", "wayland-0", 1);
    setenv("HOME", "/tmp", 1);
    // 参数对齐 bili-rg-ds-plus 的直播分支（已验证）：低延迟缓存 + rkmpp-copy + 全屏到上屏。
    // 设备上 dmabuf-wayland + hwdec=rkmpp upload 失败，只能用 gpu(wayland) 回拷路径。
    execl(bin.c_str(), "mpv", "--no-config", "--input-ipc-server=/tmp/mlrgds-mpv.sock",
          "--input-vo-keyboard=no", "--input-terminal=no",
          "--vo=gpu", "--gpu-context=wayland", "--opengl-es=yes", "--hwdec=rkmpp-copy",
          "--fs", "--fs-screen=1",
          "--demuxer=lavf", "--demuxer-lavf-format=h264",
          "--no-correct-pts", fpsArg.c_str(),
          "--cache=yes", "--cache-secs=3", "--demuxer-max-bytes=16MiB",
          "--demuxer-readahead-secs=1",
          "--ao=null", "--no-input-default-bindings", "--keep-open=no",
          "--log-file=/tmp/mpv.log", "--msg-level=all=warn",
          kFifo, static_cast<char*>(nullptr));
    _exit(127);
  }
  g_fd = fd;
  g_pid = pid;
  return true;
}

void submit(const void* data, std::size_t len) {
  if (g_fd < 0) return;
  const char* p = static_cast<const char*>(data);
  std::size_t off = 0;
  while (off < len) {
    ssize_t n = write(g_fd, p + off, len - off);
    if (n > 0) {
      off += static_cast<std::size_t>(n);
      continue;
    }
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) { usleep(500); continue; }
    return;
  }
}

void stopMpv() {
  if (g_fd >= 0) {
    close(g_fd);
    g_fd = -1;
  }
  if (g_pid > 0) {
    kill(g_pid, SIGTERM);
    waitpid(g_pid, nullptr, 0);
    g_pid = -1;
  }
  unlink(kFifo);
}

}  // namespace stream
