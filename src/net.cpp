#include "net.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <chrono>
#include <cerrno>
#include <cstring>

static int tcpProbe(const std::string& host, int port, int timeoutMs) {
  struct addrinfo hints;
  std::memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;

  struct addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res)
    return -1;

  int fd = socket(res->ai_family, res->ai_socktype, 0);
  if (fd < 0) { freeaddrinfo(res); return -1; }

  int flags = fcntl(fd, F_GETFL, 0);
  fcntl(fd, F_SETFL, flags | O_NONBLOCK);

  auto t0 = std::chrono::steady_clock::now();
  int rc = ::connect(fd, res->ai_addr, res->ai_addrlen);
  freeaddrinfo(res);
  if (rc != 0 && errno != EINPROGRESS) { close(fd); return -1; }

  if (rc != 0) {
    fd_set wset, eset;
    FD_ZERO(&wset); FD_SET(fd, &wset);
    FD_ZERO(&eset); FD_SET(fd, &eset);
    struct timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    rc = select(fd + 1, nullptr, &wset, &eset, &tv);
    if (rc <= 0) { close(fd); return -1; }
    int err = 0;
    socklen_t len = sizeof err;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
      close(fd);
      return -1;
    }
  }
  auto t1 = std::chrono::steady_clock::now();
  close(fd);
  return (int)std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
}

void Probe::start(const std::string& host, int port) {
  stop();
  host_ = host;
  port_ = port;
  quit_ = false;
  state_ = 0;
  ms_ = -1;
  th_ = std::thread([this] { loop(); });
}

void Probe::stop() {
  quit_ = true;
  if (th_.joinable()) th_.join();
}

void Probe::loop() {
  while (!quit_) {
    state_ = 1;
    int ms = tcpProbe(host_, port_, 800);
    if (quit_) break;
    if (ms >= 0) {
      ms_ = ms;
      state_ = 2;
    } else {
      ms_ = -1;
      state_ = 3;
    }
    // 分段 sleep，便于快速退出
    for (int i = 0; i < 20 && !quit_; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  }
}

ProbeState Probe::state() const { return (ProbeState)state_.load(); }
int Probe::lastMs() const { return ms_.load(); }
