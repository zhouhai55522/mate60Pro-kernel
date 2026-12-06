#pragma once

// 音量键监听：overlay 是独立可执行，收不到系统按键事件，只能直接读
// /dev/input 里带 KEY_VOLUMEUP / KEY_VOLUMEDOWN 的输入设备。
// 只读、不独占（不用 EVIOCGRAB），系统音量调节照常工作。
namespace VolumeKeys {

// 回调参数：
//   up   = true 是音量加，false 是音量减
//   down = true 是按下沿，false 是抬起沿（抬起沿只用于手势判定，不重复触发单击）
using KeyHandler = void (*)(bool up, bool down);

// 打开所有支持音量键的设备；没有可用设备时返回 false（不影响其它功能）。
bool Init();

void Close();

// 每帧调用一次，非阻塞读取。
// 音量加的单击立即回调；音量减的单击会延后 maxDelayMs（默认 300ms）再发出，
// 这样连续两次音量减才能被判成双击走 onDoubleDown，而不是先吃掉一次单击。
void Poll(KeyHandler onKey, void (*onDoubleDown)() = nullptr,
          int maxDelayMs = 300);

// 退出前把还在待判定的单击补发出去，不吞用户按键。
void Flush(KeyHandler onKey);

}  // namespace VolumeKeys