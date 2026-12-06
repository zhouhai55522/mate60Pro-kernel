// 开合 / 切页动画的确定性验证：不开真窗口，直接跑 ImGui 帧循环，
// 每帧从窗口表里读菜单窗口几何，断言曲线属性——不是看截图，是量数字。
//   1) 展开全程单调放大，到点收敛到基准尺寸；
//   2) 收起全程单调缩小，右上角锚点固定，收完菜单不再绘制；
//   3) 收起后重新展开，曲线原样复现（可逆）；
//   4) 切页时导航高亮块在弹簧里连续滑动，不瞬移。
// 开发期工具，不参与正式构建。
#include "globals.h"

#define DFM_ANIM_PROBE 1
#include "glass_menu.h"
#include "config.h"
#include "memory.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <memory>
#include <vector>

// ---- 取代 main.cpp 的全局定义 ----
std::unique_ptr<AndroidImgui> graphics;
ANativeWindow *window = nullptr;
android::ANativeWindowCreator::DisplayInfo displayInfo;
ImGuiWindow *g_window = nullptr;
ImFont *zh_font = nullptr;

int abs_ScreenX = 2400;
int abs_ScreenY = 1600;
int native_window_screen_x = 2400;
int native_window_screen_y = 1600;
float px = 1200.0f;
float py = 800.0f;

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
ImColor OccludedLineColor = IM_COL32(0, 255, 0, 255);
ImColor LootColor = IM_COL32(80, 220, 255, 255);
ImColor EnemyColor = IM_COL32(255, 70, 70, 255);
ImColor TeamColor = IM_COL32(70, 255, 120, 255);

namespace {

struct Geom {
    bool present = false;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
};

float g_scaleNow = 1.0f;
Geom g_last;

// 采样必须在 ImGui::Render() 之前：Render 会把没进用窗口表的窗口顺手清掉，
// 收起末帧窗口不再 Begin，表里就只剩上上帧的位置。
Geom Sample() {
    Geom g;
    ImGuiContext *ctx = ImGui::GetCurrentContext();
    for (ImGuiWindow *win : ctx->Windows) {
        if (win == nullptr || win->Name == nullptr) continue;
        if (strcmp(win->Name, "##dfm_menu") != 0) continue;
        // 收起后窗口对象仍留在窗口表里（inactive），只有本帧被 Begin 过的
        // 才算真的画出来了。
        if (!win->Active) return g;
        g.present = true;
        g.x = win->Pos.x;
        g.y = win->Pos.y;
        g.w = win->Size.x;
        g.h = win->Size.y;
        return g;
    }
    return g;
}

int g_fail = 0;

void Check(bool ok, const char *what, const char *detail = "") {
    if (!ok) {
        ++g_fail;
        printf("  [FAIL] %s %s\n", what, detail);
    } else {
        printf("  [ok]   %s\n", what);
    }
}

}  // namespace

int main() {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2((float)abs_ScreenX, (float)abs_ScreenY);
    // 探针只验证帧与时间，字体用单面 TTF（.ttc 字体集合 stb 那层不认）。
    if (io.Fonts->AddFontFromFileTTF("/system/fonts/DroidSans.ttf", 26.0f) == nullptr) {
        io.Fonts->AddFontDefault();
    }
    io.Fonts->Build();
    GlassMenu::Init();

    const float dt = 1.0f / 60.0f;
    io.DeltaTime = dt;

    // 单帧推进：NewFrame → Draw → 采样 → Render。
    auto step = [&]() {
        ImGui::NewFrame();
        GlassMenu::Draw(nullptr);
        Geom g = Sample();
        ImGui::Render();
        // 收起末帧窗口不再 Begin，沿用最后一次可见几何。
        if (g.present) g_last = g;
        return g.present ? g : Geom{};
    };

    // 基准尺寸跟着屏走：S(1170) 与屏宽 94% 取小，S(850) 与屏高 92% 取小。
    const float gs = std::clamp(std::min((float)abs_ScreenX, (float)abs_ScreenY) / 1080.0f,
                                0.75f, 1.6f);
    const float baseW = std::min(1170.0f * gs, abs_ScreenX * 0.94f);
    const float baseH = std::min(850.0f * gs, abs_ScreenY * 0.92f);
    printf("       基准 %.1f x %.1f（屏 %dx%d, 密度 %.3f）\n", baseW, baseH, abs_ScreenX,
           abs_ScreenY, gs);

    // ---------------- 1. 展开 ----------------
    printf("[1] 展开\n");
    std::vector<Geom> openSeq;
    std::vector<std::pair<float, float>> openPairs;
    for (int i = 0; i < 48; ++i) {
        openSeq.push_back(step());
        GlassMenu::AnimProbe pr{};
        GlassMenu::ProbeAnim(&pr);
        openPairs.emplace_back(pr.appearLinear, pr.appear);
    }

    bool monotonic = true;
    for (size_t i = 1; i < openSeq.size(); ++i) {
        if (openSeq[i].present && openSeq[i - 1].present
            && openSeq[i].w + 0.01f < openSeq[i - 1].w) {
            monotonic = false;
        }
    }
    Check(monotonic, "宽度全程单调不减");
    Check(openSeq.front().present && openSeq.front().w < 400.0f, "起始尺寸小（从角落展开）");
    const Geom &lastOpen = openSeq.back();
    printf("       展开后 %.1f x %.1f @ (%.1f, %.1f)\n", lastOpen.w, lastOpen.h, lastOpen.x,
           lastOpen.y);
    Check(std::fabs(lastOpen.w - baseW) < 1.5f, "宽度收敛到基准");
    Check(std::fabs(lastOpen.h - baseH) < 1.5f, "高度收敛到基准");
    // 右上角锚点：x+w 恒定
    float anchorMax = 0.0f, anchorMin = 1e9f;
    for (const Geom &g : openSeq) {
        if (!g.present) continue;
        anchorMax = std::fmax(anchorMax, g.x + g.w);
        anchorMin = std::fmin(anchorMin, g.x + g.w);
    }
    char buf[160];
    snprintf(buf, sizeof(buf), "右上角锚点漂移 %.3f px", anchorMax - anchorMin);
    Check(anchorMax - anchorMin <= 1.05f, "展开时右上角固定", buf);

    // ---------------- 2. 收起 ----------------
    printf("[2] 收起\n");
    GlassMenu::SetVisible(false);
    std::vector<Geom> closeSeq;
    std::vector<std::pair<float, float>> closePairs;
    for (int i = 0; i < 48; ++i) {
        closeSeq.push_back(step());
        GlassMenu::AnimProbe pr{};
        GlassMenu::ProbeAnim(&pr);
        if (pr.appearLinear > 0.0005f) closePairs.emplace_back(pr.appearLinear, pr.appear);
    }

    // 曲线带一次过冲：宽度先微微涨（弹一下）再持续收到最小，
    // 所以判据是「方向只反转一次、且最终收干净」，不是全程单调。
    int dirFlips = 0;
    float prevDir = 0.0f, wPeak = 0.0f;
    for (size_t i = 1; i < closeSeq.size(); ++i) {
        if (!closeSeq[i].present || !closeSeq[i - 1].present) continue;
        const float d = closeSeq[i].w - closeSeq[i - 1].w;
        wPeak = std::fmax(wPeak, closeSeq[i].w);
        if (std::fabs(d) < 0.5f) continue;
        const float dir = d > 0.0f ? 1.0f : -1.0f;
        if (prevDir != 0.0f && dir != prevDir) ++dirFlips;
        prevDir = dir;
    }
    snprintf(buf, sizeof(buf), "方向反转 %d 次，峰值 %.0f px（基准 %.0f，过冲 %.1f%%）", dirFlips,
             wPeak, baseW, (wPeak - baseW) / baseW * 100.0f);
    Check(dirFlips <= 1, "宽度只反转一次（弹一下随即收干净）", buf);
    Check(wPeak > baseW + 1.0f, "过冲真的落到尺寸上（不是被钳平）", buf);
    // 锚点统一为右上角：x+w 与 y 全程不动，收起就是展开的倒放。
    float caXMax = 0.0f, caXMin = 1e9f, caYMax = 0.0f, caYMin = 1e9f;
    for (const Geom &g : closeSeq) {
        if (!g.present) continue;
        caXMax = std::fmax(caXMax, g.x + g.w);
        caXMin = std::fmin(caXMin, g.x + g.w);
        caYMax = std::fmax(caYMax, g.y);
        caYMin = std::fmin(caYMin, g.y);
    }
    snprintf(buf, sizeof(buf), "锚点漂移 x %.3f / y %.3f px", caXMax - caXMin, caYMax - caYMin);
    Check(caXMax - caXMin <= 1.05f && caYMax - caYMin <= 1.05f, "收起时右上角固定", buf);
    // 关键：过冲段不能被钳成同一个尺寸。原先 appear 上限钳到 1.0，
    // 曲线里 t∈[0.5,1] 那段全被压平，收起的前 1/4 时长画面一动不动，
    // 手感就是「点了 × 没反应」。这里直接量前几帧有没有变化。
    if (getenv("DFM_VERIFY_DEBUG") != nullptr) {
        for (size_t i = 0; i < closeSeq.size() && i < 12; ++i)
            printf("        close[%2zu] present=%d w=%.2f appear=%.4f lin=%.4f\n", i,
                   (int)closeSeq[i].present, closeSeq[i].w,
                   i < closePairs.size() ? closePairs[i].second : -1.0f,
                   i < closePairs.size() ? closePairs[i].first : -1.0f);
    }
    float headDelta = 0.0f;
    for (size_t i = 1; i < closeSeq.size() && i <= 6; ++i) {
        if (closeSeq[i].present && closeSeq[i - 1].present)
            headDelta += std::fabs(closeSeq[i].w - closeSeq[i - 1].w);
    }
    snprintf(buf, sizeof(buf), "前 6 帧宽度累计变化 %.2f px", headDelta);
    Check(headDelta > 2.0f, "收起一开始就有可见变化（不会点了没反应）", buf);

    int drawnClose = 0;
    for (size_t i = 0; i < closeSeq.size(); ++i)
        if (closeSeq[i].present) drawnClose = (int)i + 1;
    snprintf(buf, sizeof(buf), "画了 %d 帧", drawnClose);
    printf("       收起过程 %s，末帧可见=%d\n", buf, (int)GlassMenu::Visible());
    Check(drawnClose >= 12 && drawnClose <= 40, "收起是逐帧动画（18 帧量级），不是一帧消失", buf);

    // ---------------- 3. 可逆 ----------------
    printf("[3] 收起后重新展开\n");
    for (int i = 0; i < 8; ++i) step();
    GlassMenu::SetVisible(true);
    std::vector<Geom> reopen;
    for (int i = 0; i < 48; ++i) reopen.push_back(step());
    const Geom &lastReopen = reopen.back();
    snprintf(buf, sizeof(buf), "%.1fx%.1f", lastReopen.w, lastReopen.h);
    Check(std::fabs(lastReopen.w - baseW) < 1.5f && std::fabs(lastReopen.h - baseH) < 1.5f,
          "重开后仍是基准尺寸", buf);
    double diff = 0.0;
    for (size_t i = 0; i < openSeq.size() && i < reopen.size(); ++i) {
        if (!openSeq[i].present || !reopen[i].present) continue;
        diff += std::fabs(openSeq[i].w - reopen[i].w);
    }
    snprintf(buf, sizeof(buf), "逐帧宽度差累计 %.2f px", diff);
    Check(diff < 2.0, "开合曲线可复现（同一条曲线）", buf);

    // 开与关形状一致：直接验证映射关系——同一个线性时间点必须给出同一个视觉比例。
    // 展开时 linear 递增、关闭时 linear 递减，两边都记录 (linear, appear)，
    // 再按 linear 做插值比对。这比按帧号或按宽度归一化都严格，因为宽度还叠了基准尺寸。
    std::vector<std::pair<float, float>> openMap, closeMap;
    for (const std::pair<float, float> &pr : openPairs) openMap.push_back(pr);
    for (const std::pair<float, float> &pr : closePairs) closeMap.push_back(pr);

    auto lookup = [](const std::vector<std::pair<float, float>> &map, float key) {
        // 按 linear 排序后线性插值
        std::vector<std::pair<float, float>> m = map;
        std::sort(m.begin(), m.end(),
                  [](const std::pair<float, float> &a, const std::pair<float, float> &b) {
                      return a.first < b.first;
                  });
        if (m.empty()) return -1.0f;
        if (key <= m.front().first) return m.front().second;
        if (key >= m.back().first) return m.back().second;
        for (size_t i = 1; i < m.size(); ++i) {
            if (key <= m[i].first) {
                const float t = (key - m[i - 1].first) / std::max(1e-6f, m[i].first - m[i - 1].first);
                return m[i - 1].second + (m[i].second - m[i - 1].second) * t;
            }
        }
        return m.back().second;
    };

    double maxPair = 0.0;
    int pairN = 0;
    for (const std::pair<float, float> &pr : closeMap) {
        if (pr.first < 0.05f || pr.first > 0.95f) continue;  // 两端采样密度低，避开
        const float ref = lookup(openMap, pr.first);
        if (ref < 0.0f) continue;
        maxPair = std::fmax(maxPair, std::fabs(pr.second - ref));
        ++pairN;
    }
    snprintf(buf, sizeof(buf), "%d 个时间点，同名 linear 下 appear 最大差 %.4f", pairN, maxPair);
    Check(pairN >= 5 && maxPair < 0.02, "开与关共用同一条曲线", buf);

    // 再验一次方向：展开 linear 单调增、关闭单调减，两者都覆盖 0..1。
    bool openInc = true, closeDec = true;
    for (size_t i = 1; i < openPairs.size(); ++i)
        if (openPairs[i].first + 1e-4f < openPairs[i - 1].first) openInc = false;
    for (size_t i = 1; i < closePairs.size(); ++i)
        if (closePairs[i].first > closePairs[i - 1].first + 1e-4f) closeDec = false;
    Check(openInc && closeDec, "展开时间轴递增、关闭递减（互为反演）");

    // ---------------- 4. 导航高亮滑动 ----------------
    printf("[4] 切换导航\n");
    GlassMenu::AnimProbe p0{};
    GlassMenu::ProbeAnim(&p0);
    // 导航项有 4 个。依次切到「物资」「设置」，观察高亮块是滑过去还是一次到顶。
    // 用内部状态直接驱动页面切换不方便，这里点导航条：坐标由窗口几何推出。
    // 侧栏宽 = 窗口宽 * 0.2479，项高 S(46)，项间距 S(4)。
    const Geom gOpen = step();
    const float gsNow = g_scaleNow;
    const float sideW = gOpen.w * 0.2479f;
    const float itemH = 46.0f;
    const float itemGap = 4.0f;
    const float navTop = gOpen.y + 100.0f;
    // navY 起点：S(24) + 组标题 S(10)+S(22)
    const float firstY = navTop + (24.0f + 10.0f + 22.0f);
    auto navCenterY = [&](int idx) {
        float y = firstY;
        if (idx >= 3) y += 10.0f + 22.0f;  // 跨过「系统」分组标题
        y += (float)idx * (itemH + itemGap);
        return y + itemH * 0.5f;
    };
    const float navClickX = gOpen.x + 16.0f + sideW * 0.4f;

    // 从「主页」跳到「设置」（最远一跳，中间夹一个分组标题）
    std::vector<float> liftSeq;
    std::vector<float> pageSeq;
    io.AddMousePosEvent(navClickX, navCenterY(3));
    io.AddMouseButtonEvent(0, true);
    for (int i = 0; i < 30; ++i) {
        ImGui::NewFrame();
        GlassMenu::Draw(nullptr);
        GlassMenu::AnimProbe pr{};
        GlassMenu::ProbeAnim(&pr);
        liftSeq.push_back(pr.lift);
        pageSeq.push_back(pr.pageP);
        ImGui::Render();
        if (i == 0) io.AddMouseButtonEvent(0, false);
        io.DeltaTime = dt;
    }

    float liftMin = 1e9f, liftMax = -1e9f, maxLiftStep = 0.0f;
    int liftTurn = 0;
    for (size_t i = 0; i < liftSeq.size(); ++i) {
        liftMin = std::fmin(liftMin, liftSeq[i]);
        liftMax = std::fmax(liftMax, liftSeq[i]);
        if (i > 0) {
            maxLiftStep = std::fmax(maxLiftStep, std::fabs(liftSeq[i] - liftSeq[i - 1]));
            if (i > 1) {
                const float d0 = liftSeq[i - 1] - liftSeq[i - 2];
                const float d1 = liftSeq[i] - liftSeq[i - 1];
                if (d0 * d1 < 0.0f && std::fabs(d0) > 0.002f) ++liftTurn;
            }
        }
    }
    snprintf(buf, sizeof(buf), "起点 %.2f → 终点 %.2f，单帧最大位移 %.2f 项，过冲回摆 %d 次",
             liftSeq.front(), liftSeq.back(), maxLiftStep, liftTurn);
    printf("       高亮块 %s\n", buf);
    Check(std::fabs(liftSeq.back() - 3.0f) < 0.02f, "高亮块落在「设置」");
    Check(maxLiftStep < 1.2f, "高亮块是滑过去而不是瞬移", buf);
    Check(liftMin >= -0.02f && liftMax <= 3.02f, "高亮块不越过首尾项");

    float pageMin = 1e9f, pageMax = -1e9f;
    for (float v : pageSeq) {
        pageMin = std::fmin(pageMin, v);
        pageMax = std::fmax(pageMax, v);
    }
    snprintf(buf, sizeof(buf), "切页进度 [%.2f, %.2f]", pageMin, pageMax);
    Check(pageMin >= -0.01f && pageMax <= 1.01f, "切页进度夹在 0..1", buf);
    Check(pageSeq.back() > 0.98f, "切页收敛到就位");
    int pageFrames = 0;
    for (size_t i = 0; i < pageSeq.size(); ++i)
        if (pageSeq[i] < 0.999f) pageFrames = (int)i + 1;
    snprintf(buf, sizeof(buf), "%d 帧", pageFrames);
    Check(pageFrames >= 6 && pageFrames <= 30, "切页有过渡帧，不是硬切", buf);

    // ---------------- 5. 点 × 按钮收起 ----------------
    printf("[5] 点右上角 ×\n");
    // 按实测窗口几何反推按钮中心，不硬编码坐标。
    const Geom gNow = step();
    const float closeW = 40.0f;
    const float btnH = 40.0f;
    const float rightEdge = gNow.x + gNow.w - 26.0f;
    const float closeCX = rightEdge - closeW * 0.5f;
    const float closeCY = gNow.y + 30.0f + btnH * 0.5f;
    printf("       按钮中心 (%.1f, %.1f)，窗口 %.1fx%.1f @ (%.1f, %.1f)\n", closeCX, closeCY,
           gNow.w, gNow.h, gNow.x, gNow.y);

    io.AddMousePosEvent(closeCX, closeCY);
    io.AddMouseButtonEvent(0, true);
    int closeFramesByClick = -1;
    for (int i = 0; i < 40; ++i) {
        ImGui::NewFrame();
        GlassMenu::Draw(nullptr);
        const Geom g = Sample();
        ImGui::Render();
        if (i == 0) io.AddMouseButtonEvent(0, false);
        if (g.present) closeFramesByClick = i;
    }
    snprintf(buf, sizeof(buf), "%d 帧后消失", closeFramesByClick + 1);
    Check(closeFramesByClick >= 0 && !GlassMenu::Visible(), "点 × 后菜单收起", buf);
    Check(closeFramesByClick >= 10, "点 × 也是逐帧收起，不是瞬间没了", buf);

    printf(g_fail == 0 ? "[OK] 动画验证全部通过\n" : "[NG] %d 项失败\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
