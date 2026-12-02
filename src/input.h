#pragma once
// 串流输入转发：把掌机实体键送进 Steam 大屏，下屏 UI 不参与按键导航。
// 键盘走 evdev（/dev/input/event5）直读，避开 mpv 抢焦点后 SDL 收不到键的问题；
// 手柄走 SDL GameController 事件。
namespace input {

void setEnabled(bool on);  // 仅在串流中为 true
bool enabled();

void startKeyboardReader(const char* devPath, const char* dirPath = nullptr);  // 后台线程；dirPath 用于方向键设备
void stopKeyboardReader();

void controllerButton(int sdlButton, bool down);
void controllerAxis(int sdlAxis, int value);
void setRightStick(short rx, short ry);  // 下屏虚拟右摇杆
void setSwapAB(bool on);  // A/B、X/Y 互换
void reset();  // 断开流时清空按键/摇杆状态

}  // namespace input
