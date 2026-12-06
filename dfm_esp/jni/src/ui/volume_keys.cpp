#include "volume_keys.h"

#include <android/log.h>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <vector>

namespace {

std::vector<int> g_fds;

// ---- 双击判定状态 ----
// 音量减不吃「按下就立刻执行」：先存着，等 maxDelay 到点还没看到第二次，
// 才当成单击发出去。这样单击/双击共用同一个键，不会互相抢事件。
bool g_volDownPending = false;       // 有一次音量减按下在等判定
uint64_t g_volDownPendingMs = 0;     // 那次按下的时刻
int g_volDownPendingDelay = 300;     // 本次等待窗口（毫秒）
bool g_volDownHeld = false;          // 音量减当前是否按着（防重复按下沿）

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
            .count());
}

bool bitSet(const unsigned long* bits, int index) {
    return (bits[index / (int)(8 * sizeof(unsigned long))]
            >> (index % (int)(8 * sizeof(unsigned long))))
           & 1UL;
}

bool supportsVolumeKeys(int fd) {
    unsigned long eventBits[(EV_MAX / (int)(8 * sizeof(unsigned long))) + 1] = {};
    if (ioctl(fd, EVIOCGBIT(0, sizeof(eventBits)), eventBits) < 0) return false;
    if (!bitSet(eventBits, EV_KEY)) return false;

    unsigned long keyBits[(KEY_MAX / (int)(8 * sizeof(unsigned long))) + 1] = {};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits) < 0) return false;
    return bitSet(keyBits, KEY_VOLUMEUP) || bitSet(keyBits, KEY_VOLUMEDOWN);
}

// 把一次音量键事件收下来。value: 1=按下 0=抬起 2=长按重复
void handleEvent(int code, int value, VolumeKeys::KeyHandler onKey,
                 void (*onDoubleDown)()) {
    if (onKey == nullptr) return;

    if (code == KEY_VOLUMEUP) {
        // 音量加：行为完全不变，按下沿立刻开菜单。
        if (value == 1) onKey(true, true);
        else if (value == 0) onKey(true, false);
        return;
    }

    if (code != KEY_VOLUMEDOWN) return;

    if (value == 1) {
        if (g_volDownHeld) return;  // 同一按住的重复按下沿，忽略
        g_volDownHeld = true;

        const uint64_t now = NowMs();
        if (g_volDownPending &&
            now - g_volDownPendingMs <= (uint64_t)g_volDownPendingDelay) {
            // 结算成双击：取消待发的单击，走退出。
            g_volDownPending = false;
            __android_log_print(ANDROID_LOG_INFO, "DFM_KERNEL",
                                "[keys] 音量减双击 → 退出");
            if (onDoubleDown != nullptr) onDoubleDown();
        } else {
            // 第一次按下：先记着，等窗口结束再决定是单击。
            g_volDownPending = true;
            g_volDownPendingMs = now;
        }
        onKey(false, true);
    } else if (value == 0) {
        g_volDownHeld = false;
        onKey(false, false);
    }
}

void drainDevice(int fd, VolumeKeys::KeyHandler onKey,
                 void (*onDoubleDown)()) {
    input_event events[32];
    for (;;) {
        const ssize_t bytes = read(fd, events, sizeof(events));
        if (bytes == (ssize_t)sizeof(events)) {
            // 缓冲可能正好装满，说明还有积压，继续读。
        } else if (bytes <= 0) {
            break;
        }
        const int count = (int)(bytes / (ssize_t)sizeof(input_event));
        for (int i = 0; i < count; ++i) {
            if (events[i].type != EV_KEY) continue;
            handleEvent(events[i].code, events[i].value, onKey, onDoubleDown);
        }
        if (bytes < (ssize_t)sizeof(events)) break;
    }
}

}  // namespace

namespace VolumeKeys {

bool Init() {
    Close();
    for (int i = 0; i < 32; ++i) {
        char path[64];
        std::snprintf(path, sizeof(path), "/dev/input/event%d", i);
        const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (supportsVolumeKeys(fd)) {
            g_fds.push_back(fd);
        } else {
            close(fd);
        }
    }
    g_volDownPending = false;
    g_volDownHeld = false;
    __android_log_print(ANDROID_LOG_INFO, "DFM_KERNEL", "[keys] volume devices=%zu",
                        g_fds.size());
    return !g_fds.empty();
}

void Close() {
    for (int fd : g_fds) close(fd);
    g_fds.clear();
    g_volDownPending = false;
    g_volDownHeld = false;
}

void Poll(KeyHandler onKey, void (*onDoubleDown)(), int maxDelayMs) {
    if (onKey == nullptr) return;

    if (maxDelayMs < 80) maxDelayMs = 80;
    g_volDownPendingDelay = maxDelayMs;

    for (int fd : g_fds) {
        drainDevice(fd, onKey, onDoubleDown);
    }

    // 等待窗口过了还没有第二次按下 → 这就是单击，补发出去。
    if (g_volDownPending) {
        const uint64_t now = NowMs();
        if (now - g_volDownPendingMs >= (uint64_t)g_volDownPendingDelay) {
            g_volDownPending = false;
            onKey(false, true);  // 单击：收菜单 / 原有行为
        }
    }
}

void Flush(KeyHandler onKey) {
    if (g_volDownPending && onKey != nullptr) {
        g_volDownPending = false;
        onKey(false, true);
    }
}

}  // namespace VolumeKeys