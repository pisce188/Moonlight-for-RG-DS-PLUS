#include "gs.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

#include "common.h"
#include "stream.h"
#include "audio.h"

extern "C" {
#include "client.h"
#include "errors.h"
#include "xml.h"
#include <Limelight.h>
}

namespace gs {

static SERVER_DATA s_server;
static std::string s_addr;
static STREAM_CONFIGURATION s_cfg;
static bool s_cfg_ready = false;

static const char* safe(const char* s) { return s ? s : ""; }

static FILE* s_dump = nullptr;
static int s_dumpFrames = 0;

bool probe(Server& out, const std::string& host, int port, const std::string& keyDir) {
  std::memset(&s_server, 0, sizeof(s_server));
  s_addr = host;
  s_cfg_ready = false;

  // 最后参数 unsupported=true：现代 Sunshine 的 serverinfo 不返回 DisplayMode 列表，
  // 传 false 会让 gs_start_app 因 modes 为空直接返回 GS_NOT_SUPPORTED_MODE（不发 /launch）
  int r = gs_init(&s_server, &s_addr[0], (unsigned short)port, keyDir.c_str(), 2, true);

  out.host = host;
  out.port = port;
  out.paired = s_server.paired;
  out.version = safe(s_server.serverInfo.serverInfoAppVersion);
  out.gpu = safe(s_server.gpuType);
  out.error.clear();

  if (r != GS_OK) {
    out.error = gs_error ? gs_error : "无法读取服务器信息";
    return false;
  }
  return true;
}

bool pair(Server& srv, const std::string& pin) {
  char buf[8] = {0};
  std::strncpy(buf, pin.c_str(), 4);
  srv.error.clear();
  std::fprintf(stderr, "[mlrgds] pair start pin=%s ver=%s\n", buf,
               s_server.serverInfo.serverInfoAppVersion ? s_server.serverInfo.serverInfoAppVersion : "(none)");
  int r = gs_pair(&s_server, buf);
  std::fprintf(stderr, "[mlrgds] pair result=%d gs_error=%s\n", r, gs_error ? gs_error : "(null)");
  if (r != GS_OK) {
    srv.error = gs_error ? gs_error : "配对失败";
    return false;
  }
  srv.paired = true;
  return true;
}

std::vector<App> apps(Server& srv, std::string& err) {
  std::vector<App> out;
  PAPP_LIST list = nullptr;
  int r = gs_applist(&s_server, &list);
  if (r != GS_OK) {
    err = gs_error ? gs_error : "获取应用列表失败";
    return out;
  }
  for (PAPP_LIST it = list; it; it = it->next) out.push_back(App{it->id, safe(it->name)});
  return out;
}

bool launch(Server& srv, int appId, int width, int height, int fps, int bitrateMbps,
            std::string& err) {
  std::memset(&s_cfg, 0, sizeof(s_cfg));
  LiInitializeStreamConfiguration(&s_cfg);
  s_cfg.width = width;
  s_cfg.height = height;
  s_cfg.fps = fps;
  s_cfg.bitrate = bitrateMbps * 1000;
  s_cfg.audioConfiguration = AUDIO_CONFIGURATION_STEREO;
  s_cfg.packetSize = 1024;  // LiInitializeStreamConfiguration 只做 memset，必须显式设置
  s_cfg.supportedVideoFormats = VIDEO_FORMAT_H264;
  s_cfg.streamingRemotely = STREAM_CFG_AUTO;

  // 强制走 /launch（而不是 /resume）：Sunshine 的 currentgame 可能残留，
  // 用 resume 会碰到一个已经不存在的会话，表现为 RTSP 连上但收不到视频数据。
  s_server.currentGame = 0;
  int r = gs_start_app(&s_server, &s_cfg, appId, false, false, 0);
  if (r != GS_OK) {
    // Sunshine 有时会认为上一个会话还在跑（Steam 后台进程残留），
    // /launch 返回 "An app is already running"；先 /cancel 再重试一次。
    fprintf(stderr, "[gs] start_app failed (%d), quit + retry\n", r);
    gs_quit_app(&s_server);
    usleep(600 * 1000);
    s_server.currentGame = 0;
    r = gs_start_app(&s_server, &s_cfg, appId, false, false, 0);
  }
  if (r != GS_OK) {
    err = gs_error ? gs_error : "启动应用失败";
    return false;
  }
  s_cfg_ready = true;
  return true;
}


// ---------- 串流：mpv 管道 sink + LiStartConnection ----------
static std::atomic<int> s_stream{0};

int streamState() { return s_stream.load(); }

static std::atomic<long> s_frames{0};
static std::atomic<long> s_bytes{0};
void stats(long& frames, long& bytes) { frames = s_frames.load(); bytes = s_bytes.load(); }

int rttMs() {
  uint32_t rtt = 0, var = 0;
  if (!LiGetEstimatedRttInfo(&rtt, &var)) return -1;
  return (int)rtt;
}

int pendingFrames() {
  if (s_stream.load() != 2) return 0;
  int p = LiGetPendingVideoFrames();
  return p < 0 ? 0 : p;
}

int decodeMs() {
  if (s_stream.load() != 2) return -1;
  int p = LiGetPendingVideoFrames();
  if (p < 0) return -1;
  int fps = s_cfg.fps > 0 ? s_cfg.fps : 60;
  return p * 1000 / fps;
}

int renderMs() {
  if (s_stream.load() != 2) return -1;
  int kbps = s_cfg.bitrate;
  if (kbps <= 0) return -1;
  int backlog = stream::backlogBytes();
  return (int)((long long)backlog * 8 / kbps);
}

float lossRate() {
  const RTP_VIDEO_STATS* st = LiGetRTPVideoStats();
  if (!st || st->packetCountVideo == 0) return -1.0f;
  uint32_t bad = st->packetCountOOS + st->packetCountInvalid;
  return (float)bad / (float)st->packetCountVideo;
}

static int decSetup(int videoFormat, int width, int height, int redrawRate, void* context,
                    int drFlags) {
  (void)videoFormat;
  (void)context;
  (void)drFlags;
  const std::string dir = dataDir();
  if (stream::running()) return 0;
  if (!stream::startMpv(dir + "/mpv/bin/mpv", dir + "/mpv/lib", width, height, redrawRate)) {
    std::fprintf(stderr, "[stream] 无法启动 mpv（%s/mpv/bin/mpv）\n", dir.c_str());
    return -1;
  }
  return 0;
}

static void decStart(void) {}
static void decStop(void) {}
static void decCleanup(void) { stream::stopMpv(); }

static int decSubmit(PDECODE_UNIT du) {
  if (!stream::running() || !du) return DR_OK;
  s_frames.fetch_add(1);
  s_bytes.fetch_add(du->fullLength);
  static int nSub = 0;
  if ((nSub++ % 20) == 0) {
    fprintf(stderr, "[gs] decSubmit #%d bytes=%d frame=%d\n", nSub, du->fullLength, du->frameNumber);
  }
  static std::vector<char> buf;
  buf.clear();
  for (PLENTRY e = du->bufferList; e; e = e->next) {
    if (e->data && e->length > 0) buf.insert(buf.end(), e->data, e->data + e->length);
  }
  if (!buf.empty()) {
    stream::submit(buf.data(), buf.size());
    if (s_dump && s_dumpFrames < 900) {
      fwrite(buf.data(), 1, buf.size(), s_dump);
      s_dumpFrames++;
      if (s_dumpFrames == 900) { fclose(s_dump); s_dump = nullptr; fprintf(stderr, "[gs] dump done 900 frames\n"); }
    }
  }
  return DR_OK;
}

static int audInit(int audioConfiguration, POPUS_MULTISTREAM_CONFIGURATION opusConfig,
                   void* context, int arFlags) {
  (void)audioConfiguration;
  (void)opusConfig;
  (void)context;
  (void)arFlags;
  return audio::start() ? 0 : -1;
}
static void audStart(void) {}
static void audStop(void) {}
static void audCleanup(void) { audio::stop(); }
static void audSubmit(char* sampleData, int sampleLength) {
  audio::feed(sampleData, sampleLength);
}

static void clStageStarting(int stage) {
  std::fprintf(stderr, "[conn] %s …\n", LiGetStageName(stage));
}
static void clStageComplete(int stage) {
  std::fprintf(stderr, "[conn] %s ok\n", LiGetStageName(stage));
}
static void clStageFailed(int stage, int errorCode) {
  std::fprintf(stderr, "[conn] %s failed: %d\n", LiGetStageName(stage), errorCode);
  s_stream = 4;
}
static void clConnectionStarted(void) { s_stream = 2; }
static void clConnectionTerminated(int errorCode) {
  std::fprintf(stderr, "[conn] terminated: %d\n", errorCode);
  s_stream = 3;
}

bool startStream(std::string& err) {
  s_frames = 0;
  s_bytes = 0;
  const char* dp = getenv("MLRGDS_DUMP");
  if (dp && *dp) { s_dump = fopen(dp, "wb"); s_dumpFrames = 0; fprintf(stderr, "[gs] dump to %s\n", dp); }
  if (!s_cfg_ready) {
    err = "尚未启动应用";
    return false;
  }
  const std::string dir = dataDir();
  if (!stream::running()) {
    stream::startMpv(dir + "/mpv/bin/mpv", dir + "/mpv/lib", s_cfg.width, s_cfg.height, s_cfg.fps);
  }
  s_stream = 1;

  DECODER_RENDERER_CALLBACKS dr;
  LiInitializeVideoCallbacks(&dr);
  dr.setup = decSetup;
  dr.start = decStart;
  dr.stop = decStop;
  dr.cleanup = decCleanup;
  dr.submitDecodeUnit = decSubmit;
  dr.capabilities = 0;

  AUDIO_RENDERER_CALLBACKS ar;
  LiInitializeAudioCallbacks(&ar);
  ar.init = audInit;
  ar.start = audStart;
  ar.stop = audStop;
  ar.cleanup = audCleanup;
  ar.decodeAndPlaySample = audSubmit;
  ar.capabilities = 0;

  CONNECTION_LISTENER_CALLBACKS cl;
  LiInitializeConnectionCallbacks(&cl);
  cl.stageStarting = clStageStarting;
  cl.stageComplete = clStageComplete;
  cl.stageFailed = clStageFailed;
  cl.connectionStarted = clConnectionStarted;
  cl.connectionTerminated = clConnectionTerminated;

  fprintf(stderr, "[gs] startStream scms=%d ver=%s audio=0x%x pkt=%d rtsp=%s\n",
          s_server.serverInfo.serverCodecModeSupport,
          s_server.serverInfo.serverInfoAppVersion ? s_server.serverInfo.serverInfoAppVersion : "(null)",
          (unsigned)s_cfg.audioConfiguration, s_cfg.packetSize,
          s_server.serverInfo.rtspSessionUrl ? s_server.serverInfo.rtspSessionUrl : "(null)");
  int lret = LiStartConnection(&s_server.serverInfo, &s_cfg, &cl, &dr, &ar, nullptr, 0, nullptr, 0);
  fprintf(stderr, "[gs] LiStartConnection ret=%d\n", lret);
  if (lret != 0) {
    s_stream = 4;
  } else {
    // 告诉 Sunshine 手柄到了（Steam 大屏靠这个把输入映射到虚拟 X360 手柄）
    int aerr = LiSendControllerArrivalEvent(
        0, 0x1, LI_CTYPE_XBOX,
        A_FLAG | B_FLAG | X_FLAG | Y_FLAG | UP_FLAG | DOWN_FLAG | LEFT_FLAG | RIGHT_FLAG |
            LB_FLAG | RB_FLAG | PLAY_FLAG | BACK_FLAG | LS_CLK_FLAG | RS_CLK_FLAG,
        LI_CCAP_ANALOG_TRIGGERS);
    fprintf(stderr, "[gs] controller arrival ret=%d\n", aerr);

    // LiStartConnection 是异步的：它返回时收流线程还在跑。
    // 必须等 clConnectionTerminated 把 s_stream 改成 3/4，否则会立刻杀掉 mpv。
    while (s_stream.load() == 1 || s_stream.load() == 2) {
      usleep(200 * 1000);
    }
  }
  fprintf(stderr, "[gs] stream ended state=%d\n", s_stream.load());
  fprintf(stderr, "[gs] stopping mpv\n");
  stream::stopMpv();
  fprintf(stderr, "[gs] mpv stopped\n");
  return true;
}

void stopStream(void) {
  LiStopConnection();
  stream::stopMpv();
  s_stream = 3;
}

}  // namespace gs
