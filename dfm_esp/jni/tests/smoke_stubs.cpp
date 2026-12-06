// 开发期冒烟测试的链接桩：真实工程的平台层需要 Android 窗口/输入，
// 这里只提供符号，避免把整条渲染链拖进无窗口测试。
#include "AndroidImgui.h"
#include "TouchHelperA.h"
#include "embedded_assets.h"

bool AndroidImgui::Init_Render(ANativeWindow *, float, float) { return false; }
void AndroidImgui::Shutdown() {}

// 无头测试没有 Vulkan 后端：纹理加载返回空，glass_menu 会回退到程序化角色。
TextureInfo AndroidImgui::LoadTextureFromMemory(void *, int) { return TextureInfo{0, 0, 0}; }

const unsigned char g_heiti_ttf_data[1] = {0};
const unsigned int g_heiti_ttf_size = 0;

void Touch::setOrientation(int) {}
void Touch::UpdateDisplaySize(const My_Vector2 &) {}

// liblog 的最小替身：Termux 运行期直接链系统 liblog 会把它依赖的
// libunwindstack 带进来，冒烟测试只需要符号存在。
extern "C" int __android_log_print(int, const char *, const char *, ...) { return 0; }
extern "C" int __android_log_write(int, const char *, const char *) { return 0; }
extern "C" void __android_log_assert(const char *, const char *, const char *, ...) {}

// ---- 旋转压测补充桩：菜单只读这几处状态，不触发真实扫描 ----
#include "camera.h"
#include "esp.h"
#include "game.h"
#include "memory.h"
#include "config.h"

namespace ESP {
    std::vector<LootItem> LootItems;
    uint64_t LootScanTimeMs = 0;
}

namespace Game {
    bool Attach(const char *) { return false; }
}

namespace Camera {
    Projection Current;
}

namespace ConfigManager {
    Config Current;
    bool Save() { return true; }
    bool Load() { return true; }
}

Reader *dr = nullptr;
