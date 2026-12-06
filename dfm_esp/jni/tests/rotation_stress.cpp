// 旋转压测：反复在横竖屏之间切换，验证菜单布局与触摸映射不崩。
// 不参与正式构建，仅开发期用。
#include "globals.h"
#include "glass_menu.h"
#include "config.h"
#include "imgui.h"
#include <cstdio>
#include <memory>
#include <cmath>

std::unique_ptr<AndroidImgui> graphics;
ANativeWindow *window = nullptr;
android::ANativeWindowCreator::DisplayInfo displayInfo;
ImGuiWindow *g_window = nullptr;
ImFont *zh_font = nullptr;

int abs_ScreenX = 2400;
int abs_ScreenY = 1080;
int native_window_screen_x = 2400;
int native_window_screen_y = 1080;
float px = 1200.0f;
float py = 540.0f;

long int libUE4=0,Uworld=0,Uleve=0,Arrayaddr=0,MySelf=0,Gname=0;
long int PlayerController=0,CameraManagerPtr=0,GameStatePtr=0,PlayerArrayPtr=0;
int Count=0,PlayerCount=0;
Vec3 CameraLocation; Vec3 CameraRotation; float CameraFov=0.0f;
bool Initialized=false, DriverReady=false, NeedRecreateOverlay=false, NeedRestoreWindow=false;
int VisiblePlayers=0, VisibleLoots=0; float FrameRate=120.0f;
WindowRect LastWindow; AimedBone AimedBonePoint;
char StatusText[256]="未初始化";
ImColor BoxColor=ImColor(255,60,60,255), SnaplineColor=ImColor(255,60,60,200),
        BoneColor=ImColor(255,255,255,255), OccludedBoxColor=ImColor(0,255,0,255),
        OccludedLineColor=ImColor(0,255,0,255), LootColor=ImColor(80,220,255,255),
        EnemyColor=IM_COL32(255,70,70,255), TeamColor=IM_COL32(70,255,120,255);

int main() {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr; io.LogFilename = nullptr;
    io.DisplaySize = ImVec2((float)abs_ScreenX, (float)abs_ScreenY);
    ImFont *font = io.Fonts->AddFontFromFileTTF("/system/fonts/SysSans-Hans-Regular.ttf",
                                                25.0f, nullptr,
                                                io.Fonts->GetGlyphRangesChineseFull());
    if (!font) io.Fonts->AddFontDefault();
    io.Fonts->Build();
    GlassMenu::Init();

    const int sizes[][2] = {{2400,1080},{1080,2400},{1920,1080},{1080,1920},{2400,1080}};
    int frames = 0;
    for (int round = 0; round < 5; ++round) {
        int w = sizes[round][0], h = sizes[round][1];
        for (int settle = 0; settle < 3; ++settle) {
            io.DisplaySize = ImVec2((float)w, (float)h);
            GlassMenu::OnRenderContextChanged();
            for (int f = 0; f < 40; ++f) {
                io.DeltaTime = 1.0f/60.0f;
                float cx = w * 0.5f, cy = h * 0.5f;
                if (f % 8 == 0) io.AddMousePosEvent(cx, cy);
                if (f % 8 == 1) io.AddMouseButtonEvent(0, true);
                if (f % 8 == 3) io.AddMouseButtonEvent(0, false);

                ImGui::NewFrame();
                GlassMenu::Draw(nullptr);
                ImGui::Render();
                ImDrawData *d = ImGui::GetDrawData();
                if (d && d->TotalVtxCount < 0) { printf("[FAIL] 负顶点数\n"); return 1; }
                ++frames;
            }
            printf("round %d  %4dx%-4d  vtx %d\n", round, w, h,
                   ImGui::GetDrawData() ? ImGui::GetDrawData()->TotalVtxCount : -1);
        }
    }
    printf("[OK] 旋转压测 %d 帧完成\n", frames);
    return 0;
}
