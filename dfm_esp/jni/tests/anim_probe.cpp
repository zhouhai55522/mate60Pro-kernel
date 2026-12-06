// 开合 / 切页动画曲线探针：不依赖窗口与 Vulkan，只跑 ImGui 帧循环，
// 逐帧打印菜单窗口的几何与导航高亮块位置的下确差分，用来确认
//   1) 收起与展开形状一致（同一条曲线，方向相反）；
//   2) 单调、无跳帧（二阶差分不炸）；
//   3) 切页位移与导航块滑移是弹簧收敛，不是线性硬切。
// 开发期工具，不参与正式构建。
#include "globals.h"

#include "glass_menu.h"
#include "config.h"
#include "memory.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <cmath>
#include <cstring>
#include <cstdio>
#include <memory>
#include <vector>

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
bool DriverReady = true;
bool NeedRecreateOverlay = false;
bool NeedRestoreWindow = false;
int VisiblePlayers = 7;
int VisibleLoots = 23;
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

// dr 由 tests/smoke_stubs.cpp 定义，这里只引用，不重复定义。

namespace {

// 每个测量点单独记一条轨道，帧间差分与二阶差分都在这里算。
struct Track {
    const char *name = "";
    std::vector<float> v;
    void push(float x) { v.push_back(x); }
    // 报告：单调性、最大速度、最大加速度（二阶差分）。
    void report() const {
        if (v.size() < 3) return;
        float minD = 1e9f, maxD = -1e9f, maxDD = 0.0f;
        int reversals = 0;
        float lastSign = 0.0f;
        for (size_t i = 1; i < v.size(); ++i) {
            const float d = v[i] - v[i - 1];
            minD = std::fmin(minD, d);
            maxD = std::fmax(maxD, d);
            if (d > 0.01f) {
                if (lastSign < -1) ++reversals;
                lastSign = 1.0f;
            } else if (d < -0.01f) {
                if (lastSign > 1) ++reversals;
                lastSign = -1.0f;
            }
            if (i >= 2) maxDD = std::fmax(maxDD, std::fabs(d - (v[i - 1] - v[i - 2])));
        }
        printf("  %-14s 首 %.2f  末 %.2f  Δ[%.2f,%.2f]  max|ΔΔ| %.2f  方向反转 %d\n", name,
               v.front(), v.back(), minD, maxD, maxDD, reversals);
    }
};

float g_winW = 0.0f;
float g_winH = 0.0f;
float g_winX = 0.0f;
float g_winY = 0.0f;
bool g_winFound = false;
float g_sampleW = 0.0f, g_sampleH = 0.0f, g_sampleX = 0.0f, g_sampleY = 0.0f;

// 从当前帧的窗口表里读出菜单窗口几何（Draw 里 Begin 的 "##dfm_menu"）。
// ImGui 内部窗口对测试可见，取不到就保持上一帧。
void SampleWindow() {
    ImGuiContext *ctx = ImGui::GetCurrentContext();
    for (ImGuiWindow *w : ctx->Windows) {
        if (w == nullptr || w->Name == nullptr) continue;
        if (strcmp(w->Name, "##dfm_menu") != 0) continue;
        g_winW = w->Size.x;
        g_winH = w->Size.y;
        g_winX = w->Pos.x;
        g_winY = w->Pos.y;
        g_winFound = w->Active || w->WasActive;
        if (g_winFound) {
            g_sampleW = g_winW;
            g_sampleH = g_winH;
            g_sampleX = g_winX;
            g_sampleY = g_winY;
        }
        return;
    }
}

}  // namespace

int main() {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2((float)abs_ScreenX, (float)abs_ScreenY);
    // .ttc 是字体集合，stb 那层只吃单面 TTF/OTF，这里直接用系统 DroidSans。
    // 探针只看几何与时间曲线，字形无所谓。
    ImFont *font = io.Fonts->AddFontFromFileTTF("/system/fonts/DroidSans.ttf", 26.0f);
    if (font == nullptr) io.Fonts->AddFontDefault();
    io.Fonts->Build();

    GlassMenu::Init();

    Track tW, tH, tX, tY;
    // 收起动画期间 GlassMenu::Visible() 已经是 false，但窗口还要画到推进结束，
    // 探针用窗口表是否出现过判断，这里补一个“是否动画中”的判定。
    int g_pendingFrames = 0;  // >0 表示还在动画里：沿用上一帧采样
    if (getenv("DFM_PROBE_DEBUG") != nullptr) {
        for (int i = 0; i < 6; ++i) {
            ImGui::NewFrame();
            GlassMenu::Draw(nullptr);
            ImGui::Render();
            ImGuiContext *ctx = ImGui::GetCurrentContext();
            printf("dbg frame %d windows=%d  vis=%d  appear=%.3f\n", i, ctx->Windows.Size,
                   (int)GlassMenu::Visible(), 0.0f);
            for (ImGuiWindow *w : ctx->Windows) {
                printf("   win '%s' active=%d was=%d size=%.1fx%.1f pos=%.1f,%.1f\n",
                       w->Name ? w->Name : "?", (int)w->Active, (int)w->WasActive, w->Size.x,
                       w->Size.y, w->Pos.x, w->Pos.y);
            }
        }
        return 0;
    }
    auto tick = [&]() {
        ImGui::NewFrame();
        GlassMenu::Draw(nullptr);
        SampleWindow();  // 必须在 Render 之前取：Render 会把未用的窗口移出表
        ImGui::Render();
        if (g_winFound) {
            tW.push(g_winW);
            tH.push(g_winH);
            tX.push(g_winX);
            tY.push(g_winY);
        } else if (g_pendingFrames > 0) {
            // 窗口本帧没进表（被裁掉/未重算），沿用上一帧采样，序列不断档。
            tW.push(g_sampleW);
            tH.push(g_sampleH);
            tX.push(g_sampleX);
            tY.push(g_sampleY);
        } else {
            // 已收完：菜单不再绘制，直接结束采样，不把“消失”当成一帧动画。
            tW.push(g_sampleW);
            tH.push(g_sampleH);
        }
        if (g_pendingFrames > 0) --g_pendingFrames;
    };

    const float dt = 1.0f / 60.0f;
    io.DeltaTime = dt;
    if (getenv("DFM_PROBE_POP") != nullptr) {
        // 逐个阶段打印顶点数，找出 11 万顶点那一下是谁贡献的。
        for (int i = 0; i < 40; ++i) tick();
        auto vtx = []() {
            ImDrawData *d = ImGui::GetDrawData();
            return d ? d->TotalVtxCount : -1;
        };
        printf("展开后 vtx=%d win=%.0fx%.0f 缩放=%.2f\n", vtx(), g_winW, g_winH, 0.0f);
        const float navX = 615.0f + 16.0f + 60.0f;
        const float y0 = 115.0f + 100.0f + 24.0f + 10.0f + 22.0f + 23.0f;
        printf("导航点 (%.0f,%.0f)\n", navX, y0 + 50.0f);
        io.AddMousePosEvent(navX, y0 + 50.0f + 0.0f);
        io.AddMouseButtonEvent(0, true);
        for (int f = 0; f < 12; ++f) {
            ImGui::NewFrame();
            GlassMenu::Draw(nullptr);
            ImGui::Render();
            const ImGuiContext *c = ImGui::GetCurrentContext();
            const ImDrawData *dd = ImGui::GetDrawData();
            printf("点绘制 f%2d vtx=%d win=%.0fx%.0f 列表=%d 窗口=%d\n", f, vtx(), g_winW,
                   g_winH, dd ? dd->CmdListsCount : -1, c ? c->Windows.Size : -1);

            if (f == 0) io.AddMouseButtonEvent(0, false);
        }
        return 0;
    }

    if (getenv("DFM_PROBE_TABS") != nullptr) {
        for (int i = 0; i < 40; ++i) tick();
        // 导航项：x 取侧栏中部，y 由窗口顶边推出（topH=100,S=1，1200x900 屏）
        const float navX = 615.0f + 16.0f + 60.0f;
        const float ys[4] = {115.0f + 100.0f + 24.0f + 10.0f + 22.0f + 23.0f,
                             115.0f + 100.0f + 24.0f + 10.0f + 22.0f + 50.0f + 23.0f,
                             115.0f + 100.0f + 24.0f + 10.0f + 22.0f + 100.0f + 23.0f,
                             115.0f + 100.0f + 24.0f + 10.0f + 22.0f + 150.0f + 23.0f};
        for (int k = 0; k < 4; ++k) {
            ImGui::NewFrame();
            GlassMenu::Draw(nullptr);
            ImGui::Render();
            io.AddMousePosEvent(navX, ys[k]);
            io.AddMouseButtonEvent(0, true);
            for (int f = 0; f < 14; ++f) {
                ImGui::NewFrame();
                GlassMenu::Draw(nullptr);
                ImGui::Render();
                ImGui::NewFrame();
                GlassMenu::Draw(nullptr);
                printf("tab%d f%2d size=%.0fx%.0f pos=%.0f,%.0f\n", k, f, g_winW, g_winH,
                       g_winX, g_winY);
                ImGui::Render();
                io.AddMouseButtonEvent(0, false);
            }
        }
        return 0;
    }

    if (getenv("DFM_PROBE_OPENAFTERCLOSE") != nullptr) {
        for (int i = 0; i < 40; ++i) tick();
        GlassMenu::SetVisible(false);
        for (int i = 0; i < 30; ++i) tick();
        printf("[状态] 收起后 visible=%d\n", (int)GlassMenu::Visible());
        GlassMenu::SetVisible(true);
        const float navX = 615.0f + 1170.0f * 0.2479f * 0.5f;
        for (int step = 0; step < 3; ++step) {
            const float navY = 294.0f + step * 50.0f;
            io.AddMousePosEvent(step == 0 ? 900.0f : navX + 120.0f,
                                step == 0 ? 700.0f : navY);
            ImGui::NewFrame();
            GlassMenu::Draw(nullptr);
            SampleWindow();
            printf("open %2d size=%.1fx%.1f pos=%.1f,%.1f\n", step, g_winW, g_winH, g_winX,
                   g_winY);
            ImGui::Render();
            io.DeltaTime = dt;
        }
        for (int i = 0; i < 40; ++i) {
            ImGui::NewFrame();
            GlassMenu::Draw(nullptr);
            SampleWindow();
            if (i % 4 == 0)
                printf("open2 %2d size=%.1fx%.1f pos=%.1f,%.1f\n", i, g_winW, g_winH, g_winX,
                       g_winY);
            ImGui::Render();
        }
        return 0;
    }
    if (getenv("DFM_PROBE_CLOSE") != nullptr) {
        for (int i = 0; i < 40; ++i) tick();
        printf("-- 收起前 size=%.1fx%.1f pos=%.1f,%.1f\n", g_winW, g_winH, g_winX, g_winY);
        GlassMenu::SetVisible(false);
        for (int i = 0; i < 30; ++i) {
            ImGui::NewFrame();
            GlassMenu::Draw(nullptr);
            SampleWindow();
            printf("close %2d found=%d size=%.1fx%.1f pos=%.1f,%.1f\n", i, (int)g_winFound,
                   g_winW, g_winH, g_winX, g_winY);
            ImGui::Render();
        }
        return 0;
    }


    // ---- 阶段 1：展开（初始可见，appear 从 0 起 30 帧后落定）----
    for (int i = 0; i < 40; ++i) tick();
    printf("[展开] 40 帧\n");
    tW.report();
    tH.report();
    tX.report();
    tY.report();

    // ---- 阶段 2：点 × 收起 ----
    tW.v.clear(); tH.v.clear(); tX.v.clear(); tY.v.clear();
    // 直接走接口收起，与点 × 同一条路径。收起内部有 0.30s 的时间轴，
    // 期间 Visible() 已是 false，探针按预计帧数继续采样。
    g_pendingFrames = 30;
    GlassMenu::SetVisible(false);
    for (int i = 0; i < 40; ++i) tick();
    printf("[收起] 40 帧  末 visible=%d\n", (int)GlassMenu::Visible());
    tW.report();
    tH.report();
    tX.report();
    tY.report();

    // ---- 阶段 3：再展开，同样的曲线应复现 ----
    tW.v.clear(); tH.v.clear(); tX.v.clear(); tY.v.clear();
    GlassMenu::SetVisible(true);
    for (int i = 0; i < 40; ++i) tick();
    printf("[再展开] 40 帧\n");
    tW.report();
    tH.report();

    printf("[OK] 动画探针结束\n");
    return 0;
}
