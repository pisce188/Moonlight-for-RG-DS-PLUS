#pragma once

#include <string>
#include <vector>

namespace gs {

struct App {
  int id = 0;
  std::string name;
};

struct Server {
  std::string host;
  int port = 47989;
  bool paired = false;
  std::string version;
  std::string gpu;
  std::string error;
};

// 连接并读取 serverinfo（gs_init）。证书/uniqueid 落在 keyDir。
bool probe(Server& srv, const std::string& host, int port, const std::string& keyDir);

// 4 位 PIN 配对，阻塞调用，请在后台线程里跑。
bool pair(Server& srv, const std::string& pin);

std::vector<App> apps(Server& srv, std::string& err);

// 启动应用并填充流配置，返回 false 时 err 有原因。
bool launch(Server& srv, int appId, int width, int height, int fps, int bitrateMbps,
            std::string& err);

// 串流状态：0 空闲 1 连接中 2 串流中 3 已结束 4 失败
int streamState();

// 串流累计统计：已提交帧数、累计字节
void stats(long& frames, long& bytes);

// 解码队列：待解码帧数 × 帧间隔（ms）；未串流返回 -1
int decodeMs();
// 渲染队列：FIFO 积压字节 / 码率（ms）；未串流返回 -1
int renderMs();
// RTP 丢序+损坏占视频包的比例；拿不到返回 -1
float lossRate();
// 待解码帧数
int pendingFrames();

// 估计 RTT（毫秒），拿不到返回 -1
int rttMs();

// 阻塞：启动 mpv 视频 sink 并 LiStartConnection，直到断开或 stopStream 才返回。
bool startStream(std::string& err);
void stopStream();

}  // namespace gs
