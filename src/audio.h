#pragma once
// 音频输出：moonlight 传来的是 Opus 包，这里用 libopus 解成 PCM，
// 再经 SDL2 audio（设备上是 alsa 驱动）排队播放。音量在软件侧做增益，
// 机身音量键由 input 层截获后调这里。
namespace audio {

bool start();   // 打开 SDL 音频设备 + 创建 Opus 解码器
void stop();
void feed(const void* opusData, int len);  // 一个 Opus 包
void shutdown();                            // 与 stop 同义，供退出时调用

void setVolume(int v);  // 0..100
int volume();
void adjust(int delta);

}  // namespace audio
