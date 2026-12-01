#include "common.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

std::string dataDir() {
  if (const char* e = std::getenv("MOONLIGHT_RGDS_HOME")) return std::string(e);
  const char* def = "/mnt/mmc/Roms/APPS/MoonlightRGDS";
  if (access(def, F_OK) == 0) return std::string(def);
  return std::string(".");
}

std::string configPath() { return dataDir() + "/config.conf"; }

void loadConfig(Config& c) {
  std::ifstream in(configPath());
  if (!in) return;
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = line.substr(0, eq);
    std::string v = line.substr(eq + 1);
    // 去首尾空白
    auto trim = [](std::string& s) {
      size_t a = s.find_first_not_of(" \t\r\n");
      size_t b = s.find_last_not_of(" \t\r\n");
      s = (a == std::string::npos) ? "" : s.substr(a, b - a + 1);
    };
    trim(k); trim(v);
    if (k == "host") c.host = v;
    else if (k == "port") c.port = std::atoi(v.c_str());
    else if (k == "width") c.width = std::atoi(v.c_str());
    else if (k == "height") c.height = std::atoi(v.c_str());
    else if (k == "fps") c.fps = std::atoi(v.c_str());
    else if (k == "bitrate_mbps") c.bitrateMbps = std::atoi(v.c_str());
    else if (k == "audio") c.audio = (v == "1" || v == "true");
    else if (k == "paired") c.paired = (v == "1" || v == "true");
    else if (k == "volume") c.volume = std::atoi(v.c_str());
  }
}

void saveConfig(const Config& c) {
  std::string path = configPath();
  std::string tmp = path + ".tmp";
  std::ofstream out(tmp, std::ios::trunc);
  if (!out) return;
  out << "# Moonlight RGDS 配置文件\n";
  out << "host=" << c.host << "\n";
  out << "port=" << c.port << "\n";
  out << "width=" << c.width << "\n";
  out << "height=" << c.height << "\n";
  out << "fps=" << c.fps << "\n";
  out << "bitrate_mbps=" << c.bitrateMbps << "\n";
  out << "audio=" << (c.audio ? 1 : 0) << "\n";
  out << "paired=" << (c.paired ? 1 : 0) << "\n";
  out << "volume=" << c.volume << "\n";
  out.close();
  std::rename(tmp.c_str(), path.c_str());
}
