// 无窗口冒烟测试：只验证移植后的菜单在 ImGui 帧循环里能稳定出图。
// 不参与正式构建，仅开发期用。
#include "globals.h"

#include "memory.h"
#include "glass_menu.h"

#include "config.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <cstdio>
#include <cstring>
#include <memory>

// ---- 取代 main.cpp 的全局定义 ----
std::unique_ptr<AndroidImgui> graphics;
ANativeWindow *window = nullptr;
android::ANativeWindowCreator::DisplayInfo displayInfo;
ImGuiWindow *g_window = nullptr;
ImFont *zh_font = nullptr;

int abs_ScreenX = 1080;
int abs_ScreenY = 2400;
int native_window_screen_x = 1080;
int native_window_screen_y = 2400;
float px = 540.0f;
float py = 1200.0f;

long int libUE4 = 0;
long int Uworld = 0;
long int Uleve = 0;
long int Arrayaddr = 0;
long int MySelf = 0;
long int Gname = 0;
long int PlayerController = 0;
long int CameraManagerPtr = 0;
long int GameStatePtr = 0;
long int PlayerArrayPtr = 0;
int Count = 0;
int PlayerCount = 0;

Vec3 CameraLocation;
Vec3 CameraRotation;
float CameraFov = 0.0f;

bool Initialized = false;
bool DriverReady = false;
bool NeedRecreateOverlay = false;
bool NeedRestoreWindow = false;
int VisiblePlayers = 0;
int VisibleLoots = 0;
float FrameRate = 120.0f;
WindowRect LastWindow;
AimedBone AimedBonePoint;

char StatusText[256] = "未初始化";

ImColor BoxColor = ImColor(255, 60, 60, 255);
ImColor SnaplineColor = ImColor(255, 60, 60, 200);
ImColor BoneColor = ImColor(255, 255, 255, 255);
ImColor OccludedBoxColor = ImColor(0, 255, 0, 255);
ImColor OccludedLineColor = ImColor(0, 255, 0, 255);
ImColor LootColor = ImColor(80, 220, 255, 255);
ImColor EnemyColor = IM_COL32(255, 70, 70, 255);
ImColor TeamColor = IM_COL32(70, 255, 120, 255);

Reader *dr = nullptr;

int main() {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2((float)abs_ScreenX, (float)abs_ScreenY);
    // 无窗口测试也走中文字形，保证文本测量与真机一致。
    ImFont *font = io.Fonts->AddFontFromFileTTF("/system/fonts/SysSans-Hans-Regular.ttf",
                                                25.0f, nullptr,
                                                io.Fonts->GetGlyphRangesChineseFull());
    if (font == nullptr) io.Fonts->AddFontDefault();
    io.Fonts->Build();

    GlassMenu::Init();

    // 输入脚本：每一步只发一组事件，下一帧负责释放。
    auto tap = [&](float x, float y) {
        io.AddMousePosEvent(x, y);
        io.AddMouseButtonEvent(0, true);
    };
    auto lift = [&]() { io.AddMouseButtonEvent(0, false); };

    struct Step {
        int frame;
        float x;
        float y;
        bool release;
    };
    const Step script[] = {
        {24, 158.0f, 1004.0f, false},  // 展开动画结束后切「绘制」
        {25, 158.0f, 1004.0f, true},
        {46, 487.0f, 954.0f, false},   // 切页动画结束后点「真人盒子」
        {47, 487.0f, 954.0f, true},
        {54, 158.0f, 1054.0f, false},  // 切到「物资」
        {55, 158.0f, 1054.0f, true},
        {74, 500.0f, 1025.0f, false},  // 拖扫描范围滑条
        {75, 700.0f, 1025.0f, false},
        {76, 700.0f, 1025.0f, true},
        {84, 158.0f, 1136.0f, false},  // 切到「设置」
        {85, 158.0f, 1136.0f, true},
        {96, -1.0f, -1.0f, false},     // 关闭：坐标运行时按窗口几何算
        {97, -1.0f, -1.0f, true},
        {130, 158.0f, 1004.0f, false}, // 关闭后点击无效
        {131, 158.0f, 1004.0f, true},
    };

    // 关闭按钮位置随窗口变化，运行时反推：右上角往左 26 再让半个按钮宽。
    auto closeButtonCenter = [&]() {
        ImGuiContext *ctx = ImGui::GetCurrentContext();
        for (ImGuiWindow *w : ctx->Windows) {
            if (w == nullptr || w->Name == nullptr) continue;
            if (strcmp(w->Name, "##dfm_menu") != 0 || !w->Active) continue;
            return ImVec2(w->Pos.x + w->Size.x - 26.0f - 20.0f, w->Pos.y + 30.0f + 20.0f);
        }
        return ImVec2(1002.0f, 825.0f);
    };

    int lastVtx = -1;
    // 开合各 0.38s（23 帧）+ 切页 0.26s，150 帧留足余量。
    for (int frame = 0; frame < 150; ++frame) {
        io.DeltaTime = 1.0f / 60.0f;
        for (const Step &step : script) {
            if (step.frame != frame) continue;
            ImVec2 pos(step.x, step.y);
            if (pos.x < 0.0f) pos = closeButtonCenter();
            if (step.release) {
                lift();
            } else {
                io.AddMousePosEvent(pos.x, pos.y);
                io.AddMouseButtonEvent(0, true);
            }
        }

        ImGui::NewFrame();
        GlassMenu::Draw(nullptr);
        ImGui::Render();

        ImDrawData *data = ImGui::GetDrawData();
        if (data != nullptr) {
            const Config &cfg = ConfigManager::Current;
            printf("frame %2d  vtx %6d  idx %6d  visible %d  Box %d  Range %d\n", frame,
                   data->TotalVtxCount, data->TotalIdxCount, (int)GlassMenu::Visible(),
                   (int)cfg.Box, cfg.LootRange);
            lastVtx = data->TotalVtxCount;
        }
    }

    printf("[OK] 150 帧完成，末帧顶点 %d\n", lastVtx);
    return 0;
}
