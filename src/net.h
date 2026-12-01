// Moonlight RGDS — 连通性探测
#pragma once

#include "common.h"
#include <atomic>
#include <string>
#include <thread>

class Probe {
public:
  void start(const std::string& host, int port);
  void stop();
  ProbeState state() const;
  int lastMs() const;

private:
  void loop();

  std::string host_;
  int port_ = 0;
  std::atomic<int> state_{0};  // 0 unknown, 1 probing, 2 online, 3 offline
  std::atomic<int> ms_{-1};
  std::atomic<bool> quit_{false};
  std::thread th_;
};
