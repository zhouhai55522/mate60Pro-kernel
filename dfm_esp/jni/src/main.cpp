#include "globals.h"
#include "memory.h"
#include "platform.h"
#include "game.h"
#include "camera.h"
#include "esp.h"
#include "aim_bridge.h"
#include "ui.h"
#include "config.h"
#include "glass_menu.h"
#include "volume_keys.h"

#include "GraphicsManager.h"
#include "TouchHelperA.h"

#include <android/log.h>

#include <chrono>
#include <algorithm>
#include <cstdio>
#include <unistd.h>

Reader *dr = nullptr;

// 主循环运行标志。提到文件作用域，双击退出的回调才能直接改它。
static bool g_running = true;

static void HandleVolumeKey(bool up, bool down) {
    if (!down) return;  // 抬起沿不触发动作
    // 音量加：打开菜单。音量减：收起菜单（单击由 VolumeKeys 延迟判定，
    // 这样连续两次音量减才能走双击退出，而不会先吃掉一次单击）。
    GlassMenu::SetVisible(up);
}

// ---- 输出静默 ----
// 启动过程原来会往终端和 logcat 打一堆东西(阶段、参数、驱动状态)。
// 现在全部吞掉, 只保留行为本身, 不产生任何可见输出。
// 想恢复排查的话把 QUIET 改成 0 即可。
#define DFM_QUIET_OUTPUT 1

#if DFM_QUIET_OUTPUT
#define DFM_PRINTF(...) ((void)0)
#define DFM_LOG(prio, tag, ...) ((void)0)
// 兜底: 本文件里所有直接 printf / __android_log_print 也一并吞掉。
// 这两个是不可变参宏, 用可变参形式重定义即可, 调用点一个字都不用改。
#define printf(...) ((void)0)
#define __android_log_print(...) ((void)0)
#else
#define DFM_PRINTF(...) printf(__VA_ARGS__)
#define DFM_LOG(prio, tag, ...) __android_log_print(prio, tag, __VA_ARGS__)
#endif

// 音量减双击 → 退出程序。做成普通函数（不是捕获 lambda），
// 才能直接作为函数指针交给 VolumeKeys::Poll。
static void HandleVolumeDoubleDown() {
    DFM_LOG(ANDROID_LOG_INFO, "DFM_KERNEL",
            "[keys] double volume-down, exiting");
    g_running = false;
}

std::unique_ptr<AndroidImgui> graphics = nullptr;
ANativeWindow *window = nullptr;
android::ANativeWindowCreator::DisplayInfo displayInfo;
ImGuiWindow *g_window = nullptr;
ImFont *zh_font = nullptr;

int abs_ScreenX = 0;
int abs_ScreenY = 0;
int native_window_screen_x = 0;
int native_window_screen_y = 0;
float px = 0.0f;
float py = 0.0f;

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

// 未刷驱动时的可视提示: 建一个黑色悬浮窗, 显示 3 秒后退出。
// 任何一步失败都直接回退到仅 printf/logcat, 不影响退出流程。
static void ShowDriverMissingScreen(const char *line1, const char *line2) {
    auto gfx = GraphicsManager::getGraphicsInterface();
    if (!gfx) return;

    Platform::RefreshDisplay();

    const int width = displayInfo.width;
    const int height = displayInfo.height;
    if (width <= 0 || height <= 0) return;

    ANativeWindow *promptWindow = android::ANativeWindowCreator::Create(
        "dfm_driver_missing", width, height, false);
    if (promptWindow == nullptr) return;

    if (!gfx->Init_Render(promptWindow, static_cast<float>(width),
                          static_cast<float>(height))) {
        // 关键：Init_Render 失败时 ImGui context 根本没建出来，GImGui 是 NULL。
        // 这里只要继续往下走一步（InitRenderEnv 第一行就是 ImGui::GetStyle()）
        // 就会解引用空指针 —— 而 -DNDEBUG 把 IM_ASSERT 全剥光了，没有任何东西拦。
        // 所以必须原地退回，只留 printf/logcat。
        __android_log_print(ANDROID_LOG_WARN, "DFM_KERNEL",
                            "driver-missing screen: renderer init failed, "
                            "fall back to console output");
        android::ANativeWindowCreator::Destroy(promptWindow);
        return;
    }
    Platform::InitRenderEnv();

    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start <
           std::chrono::seconds(3)) {
        gfx->NewFrame(true);

        if (ImGui::GetCurrentContext() == nullptr) break;

        ImDrawList *canvas = ImGui::GetForegroundDrawList();
        canvas->AddRectFilled(ImVec2(0.0f, 0.0f),
                              ImVec2(static_cast<float>(width),
                                     static_cast<float>(height)),
                              IM_COL32(0, 0, 0, 235));

        canvas->AddText(ImGui::GetFont(), 52.0f,
                        ImVec2(static_cast<float>(width) * 0.06f,
                               static_cast<float>(height) * 0.42f),
                        IM_COL32(255, 80, 80, 255), line1);

        canvas->AddText(ImGui::GetFont(), 36.0f,
                        ImVec2(static_cast<float>(width) * 0.06f,
                               static_cast<float>(height) * 0.53f),
                        IM_COL32(235, 235, 235, 255), line2);

        gfx->EndFrame();
        usleep(16000);
    }

    gfx->Shutdown();
    android::ANativeWindowCreator::Destroy(promptWindow);
}

// 启动阶段埋点：段错误发生在哪一步，靠这行日志定位。
// 输出同时走 printf（终端）和 logcat（tag DFM_STAGE），崩溃后看最后一条即可。
// 启动过程的各种 [stage] / 参数输出，全部静默。
// 函数体保留，只是不再往 stdout / logcat 写任何东西。
#define DFM_QUIET_OUTPUT 1

static void Stage(const char *what) {
#if !DFM_QUIET_OUTPUT
    printf("[stage] %s\n", what);
    fflush(stdout);
    __android_log_print(ANDROID_LOG_INFO, "DFM_STAGE", "%s", what);
#else
    (void)what;
#endif
}

static uint64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
        .count();
}

// ---------------- 免责声明 ----------------
// 每次启动都必须重新同意, 不写盘、不记忆。
// 返回值: true = 本次已同意(可以继续), false = 还没同意(本帧只画免责页)。
static bool s_disclaimerAccepted = false;
static bool s_disclaimerLogged = false;

static bool DrawDisclaimerGate() {
    if (s_disclaimerAccepted) return true;

    const ImGuiIO &io = ImGui::GetIO();
    const float sw = io.DisplaySize.x;
    const float sh = io.DisplaySize.y;
    if (sw < 4.0f || sh < 4.0f) return false;

    const float scale = std::clamp(std::min(sw, sh) / 1080.0f, 0.75f, 1.5f);
    const float pad = 26.0f * scale;

    // 铺满全屏的遮罩, 挡住下面所有内容
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.03f, 0.04f, 0.06f, 0.97f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##dfm_disclaimer", nullptr, flags);
    ImGui::PopStyleVar();

    ImDrawList *dl = ImGui::GetWindowDrawList();

    const float boxW = std::min(sw * 0.86f, 760.0f * scale);
    const float boxH = std::min(sh * 0.80f, 640.0f * scale);
    const float bx = (sw - boxW) * 0.5f;
    const float by = (sh - boxH) * 0.5f;

    dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + boxW, by + boxH),
                      IM_COL32(16, 19, 26, 250), 18.0f * scale);
    dl->AddRect(ImVec2(bx, by), ImVec2(bx + boxW, by + boxH),
                IM_COL32(255, 255, 255, 70), 18.0f * scale, 0, 1.4f * scale);

    float x = bx + pad;
    float y = by + pad;

    ImFont *font = ImGui::GetFont();
    auto line = [&](const char *text, float size, ImU32 color, float gap) {
        dl->AddText(font, size, ImVec2(x, y), color, text);
        y += size + gap;
    };

    line("免责声明", 26.0f * scale, IM_COL32(255, 255, 255, 255), 16.0f * scale);

    const ImU32 body = IM_COL32(200, 206, 218, 255);
    const ImU32 weak = IM_COL32(150, 158, 172, 255);
    const float bs = 15.0f * scale;
    const float bg = 10.0f * scale;

    line("本程序仅为个人技术学习与研究用途发布，用于了解 Android", bs, body, bg);
    line("平台内存读取、图形渲染与数据可视化的实现原理。", bs, body, bg);
    y += 8.0f * scale;

    line("1. 本程序不包含、不修改、不替换任何游戏文件或游戏资源，", bs, body, bg);
    line("   不拦截、不篡改与游戏服务器之间的任何网络数据。", bs, body, bg);
    line("2. 本程序由使用者自行部署与运行。使用者在任何设备上运行本", bs, body, bg);
    line("   程序所产生的一切后果，均由使用者本人承担。", bs, body, bg);
    line("3. 作者从未要求、也未授权任何人将本程序用于任何商业用途，", bs, body, bg);
    line("   或用于任何违反平台规定的行为。", bs, body, bg);
    line("4. 使用者应当自行确认其所在地区与所处平台的相关约定，并", bs, body, bg);
    line("   自行承担因使用本程序而产生的全部责任。", bs, body, bg);
    line("5. 作者与任何游戏开发商、发行商、平台运营方均无任何隶属、", bs, body, bg);
    line("   合作、赞助或授权关系。", bs, body, bg);
    line("6. 本程序按现状提供，不附带任何明示或暗示的担保，包括但", bs, body, bg);
    line("   不限于对特定用途适用性的担保。", bs, body, bg);
    y += 8.0f * scale;

    line("继续使用即表示：你已完整阅读、理解并自愿接受上述全部内容。", bs,
         IM_COL32(255, 210, 120, 255), bg);

    // 按钮
    const float btnH = 52.0f * scale;
    const float btnW = boxW - pad * 2.0f;
    const float btnX = bx + pad;
    const float btnY = by + boxH - pad - btnH;

    ImGui::SetCursorScreenPos(ImVec2(btnX, btnY));
    ImGui::InvisibleButton("##disclaimerAgree", ImVec2(btnW, btnH));
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    const bool clicked = ImGui::IsItemDeactivated() && hovered;

    dl->AddRectFilled(ImVec2(btnX, btnY), ImVec2(btnX + btnW, btnY + btnH),
                      hovered ? IM_COL32(255, 255, 255, 235)
                              : IM_COL32(255, 255, 255, 200),
                      btnH * 0.5f);
    {
        const char *label = "我已阅读并同意以上全部内容";
        const float lw = font->CalcTextSizeA(16.0f * scale, FLT_MAX, 0.0f, label).x;
        dl->AddText(font, 16.0f * scale,
                    ImVec2(btnX + (btnW - lw) * 0.5f,
                           btnY + (btnH - 16.0f * scale) * 0.5f),
                    held ? IM_COL32(20, 22, 28, 255) : IM_COL32(24, 26, 32, 255),
                    label);
    }

    if (clicked) {
        // 只记内存, 不写盘: 每次启动都要重新确认。
        s_disclaimerAccepted = true;
    }

    ImGui::End();
    ImGui::PopStyleColor();

    if (!s_disclaimerLogged) {
        s_disclaimerLogged = true;
        Stage("disclaimer shown, waiting for consent");
    }
    return s_disclaimerAccepted;
}

// ---------------- 渲染链按需初始化 ----------------
// 关键点：整个 overlay 窗口 + Vulkan 渲染链只在「确认检测到游戏进程」之后才建。
// 游戏没启动时进程完全静默：不建窗、不占 SurfaceFlinger 图层、屏幕上一个像素
// 都不出现。退出时 sOverlayAlive 置 false，主循环回到静默等待。
static bool sOverlayAlive = false;

// 建窗 + 初始化渲染 + 触摸 + 菜单。返回 false 表示本轮失败，下轮再试。
static bool BringUpOverlay() {
    Stage("creating graphics interface");
    if (!::graphics) {
        ::graphics = GraphicsManager::getGraphicsInterface();
    }
    if (!::graphics) {
        printf("renderer creation failed\n");
        return false;
    }

    Platform::RefreshDisplay();

    ::native_window_screen_x = ::displayInfo.width;
    ::native_window_screen_y = ::displayInfo.height;
    ::abs_ScreenX = ::displayInfo.width;
    ::abs_ScreenY = ::displayInfo.height;
    if (::native_window_screen_x <= 0 || ::native_window_screen_y <= 0) {
        return false;
    }

    Stage("creating overlay window");
    ::window = android::ANativeWindowCreator::Create(
        "test", native_window_screen_x, native_window_screen_y,
        ConfigManager::Current.HideFromCapture);

    if (::window == nullptr) {
        printf("[错误] 悬浮窗创建失败\n");
        return false;
    }

    Stage("initializing renderer");
    if (!::graphics->Init_Render(::window, native_window_screen_x,
                                 native_window_screen_y)) {
        printf("[错误] Vulkan 渲染链初始化失败\n");
        __android_log_print(ANDROID_LOG_ERROR, "DFM_KERNEL",
                            "renderer init failed");
        android::ANativeWindowCreator::Destroy(::window);
        ::window = nullptr;
        return false;
    }

    Stage("renderer ready");
    Touch::Init({static_cast<float>(::abs_ScreenX),
                 static_cast<float>(::abs_ScreenY)},
                true);
    Touch::setOrientation(displayInfo.orientation);

    Platform::InitRenderEnv();

    // 液态玻璃菜单：中文字体与 ImGui 上下文就绪后再挂画布后端
    Stage("menu init");
    GlassMenu::Init();

    // 音量加打开菜单，音量减收起菜单（overlay 收不到系统按键，直接读 /dev/input）
    VolumeKeys::Init();

    sOverlayAlive = true;
    Stage("overlay ready");
    return true;
}

// 拆掉渲染链，回到静默等待状态（游戏退出后走这条路）。
static void TearDownOverlay() {
    if (!sOverlayAlive) return;
    Stage("tearing down overlay");

    VolumeKeys::Flush(&HandleVolumeKey);
    VolumeKeys::Close();
    Touch::Close();
    if (graphics) graphics->Shutdown();
    ::graphics = nullptr;
    if (::window != nullptr) {
        android::ANativeWindowCreator::Destroy(::window);
        ::window = nullptr;
    }
    // 顺手清掉类名缓存：下次重连时偏移可能已变，缓存会读到旧地址。
    UObject::ClearClassNameCache();
    Initialized = false;
    sOverlayAlive = false;
}

int main(int argc, char *argv[]) {
    (void) argc;
    (void) argv;

    printf("=== 三角洲行动 内核模块 ===\n");
    Stage("main enter");

    // 驱动检测: 没刷入直接提示退出
    if (!Game::InitDriver()) {
        const char *message = "未检测到 Paradise 内核驱动, 请先刷入驱动再启动";
        printf("[错误] %s\n", message);
        fflush(stdout);
        __android_log_print(ANDROID_LOG_ERROR, "DFM_KERNEL", "%s", message);

        FILE *log = fopen("/data/dfm_kernel.log", "a");
        if (log != nullptr) {
            fprintf(log, "[launch] %s\n", message);
            fclose(log);
        }

        ShowDriverMissingScreen("未检测到 Paradise 内核驱动",
                                "请先刷入驱动, 程序即将退出");

        sleep(2);
        return 1;
    }
    printf("[OK] Paradise 内核驱动已连接\n");
    Stage("driver ok");

    Stage("loading config");
    ConfigManager::Load();
    Stage("config loaded");

    // ---------------- 静默等待游戏 ----------------
    // 先建窗：用户要的是「游戏没开也能看到正在检测」。
    // 窗口是全屏透明的，但画面里只画一个胶囊，其余地方不画任何东西，
    // 所以视觉上只有中间一个小提示，不会挡住桌面或其它应用。
    Stage("bringing up overlay for waiting");
    {
        uint64_t lastLog = 0;
        uint64_t lastBringUp = 0;
        while (g_running) {
            if (!sOverlayAlive) {
                if (NowMs() - lastBringUp > 1000) {
                    lastBringUp = NowMs();
                    if (!BringUpOverlay()) {
                        usleep(500000);
                        continue;
                    }
                } else {
                    usleep(200000);
                    continue;
                }
            }

            // 已经建好窗：跑一帧，只画「正在检测游戏」胶囊
            if (!::graphics || !::graphics->Healthy()) {
                usleep(200000);
                continue;
            }

            Platform::BeginFrame();
            if (::graphics && ::graphics->Healthy()) {
                Touch::UpdateImGuiInput();
                VolumeKeys::Poll(&HandleVolumeKey, &HandleVolumeDoubleDown);
                graphics->NewFrame(true);

                // 免责声明确认前, 等待阶段也只画这一页。
                // 之前只把它加在游戏进程出现之后的那个循环里, 结果没开游戏就
                // 永远弹不出来。
                if (!DrawDisclaimerGate()) {
                    graphics->EndFrame();
                    Platform::LimitFrameRate();
                    usleep(50000);
                    continue;
                }

                GlassMenu::StartupHint hint;
                hint.dataReady = false;
                hint.silent = Game::Probe().Silent;
                hint.stateText = "正在检测游戏";
                const bool present = Game::ProcessPresent();
                if (present) {
                    hint.stateText = "正在加载游戏数据";
                    hint.detailText = "已找到进程, 等待 libUE4.so";
                } else {
                    hint.detailText = "等待 com.tencent.tmgp.dfm 启动";
                }
                hint.attempt = 0;
                hint.maxAttempts = 0;
                GlassMenu::DrawStartupHint(hint);

                graphics->EndFrame();
                Platform::LimitFrameRate();
            }

            if (NowMs() - lastLog > 10000) {
                lastLog = NowMs();
                __android_log_print(
                    ANDROID_LOG_INFO, "DFM_INIT",
                    "等待游戏进程: driver=%d present=%d", 
                    Memory::DriverReady() ? 1 : 0,
                    Game::ProcessPresent() ? 1 : 0);
            }

            if (Game::ProcessPresent()) break;
            usleep(100000);
        }
    }
    if (!g_running) return 0;

    printf("[OK] 检测到游戏进程\n");
    Stage("game process found");

    uint64_t lastAliveCheck = 0;
    uint64_t lastLootScan = 0;

    Stage("entering main loop");
    // 音量键手势：音量加=开菜单，音量减单击=收菜单，音量减双击=退出程序。
    // 双击回调只置 g_running=false，清理由主循环尾部统一做。
    while (g_running) {
        // 游戏进程没了：不再拆窗（等待阶段也要显示「正在检测」），
// 只清掉附加状态，让 TickAutoInit 重新走一遍。
        {
            static uint64_t lastProcessCheck = 0;
            const uint64_t nowMs = NowMs();
            if (nowMs - lastProcessCheck > 1000) {
                lastProcessCheck = nowMs;
                if (!Game::ProcessPresent()) {
                    if (Initialized) {
                        __android_log_print(ANDROID_LOG_INFO, "DFM_KERNEL",
                                            "game process gone, waiting again");
                    }
                    Initialized = false;
                    UObject::ClearClassNameCache();
                    Game::RestartAutoInit();
                }
            }
        }

        // 图层还没建起来（刚检测到进程 / 刚被拆掉）：尝试拉起渲染链。
        if (!sOverlayAlive) {
            if (!BringUpOverlay()) {
                usleep(200000);
                continue;
            }
        }

        // 渲染链已经废了（旋转/切后台后 surface 被回收，或设备丢失）：
        // 置标志让 Platform::BeginFrame 重建窗口与交换链，本帧不出画。
        // 绝不在这里退出进程——这正是「旋转后内核没了」的根因。
        if (!::graphics || !::graphics->Healthy()) {
            NeedRecreateOverlay = true;
        }

        Platform::BeginFrame();

        // 重建后依然不可用：降级为只跑逻辑，不碰 ImGui，下一轮再试。
        if (!::graphics || !::graphics->Healthy()) {
            usleep(30000);
            VolumeKeys::Poll(&HandleVolumeKey, &HandleVolumeDoubleDown);
            continue;
        }

        Touch::UpdateImGuiInput();
        VolumeKeys::Poll(&HandleVolumeKey, &HandleVolumeDoubleDown);
        graphics->NewFrame(true);

        // 免责声明确认前, 只画这一页, 后面所有逻辑都不跑。
        if (!DrawDisclaimerGate()) {
            graphics->EndFrame();
            Platform::LimitFrameRate();
            continue;
        }

        UI::Layout_tick_UI(&g_running);

        const uint64_t now = NowMs();

        // 自动附加 / 校验统一由 Game::TickAutoInit 负责（下面调用），
        // 这里不再单独重试 Attach，避免两套节奏互相抢。

        // 已附加时每 5 秒确认驱动与进程还在
        if (Game::IsAttached() && now - lastAliveCheck > 5000) {
            lastAliveCheck = now;

            DriverReady = Memory::DriverReady();

            int alive = 0;
            if (!Memory::Driver()->is_process_alive(dr->Pid(), &alive) ||
                alive != 1) {
                Initialized = false;
                snprintf(StatusText, sizeof(StatusText), "游戏进程已退出");
            }
        }

        Game::Update();
        Game::LogState();

        // 自动初始化：内部节流。
        // 上限给到 120 次 × 500ms ≈ 60 秒：游戏从点图标到 libUE4.so 加载完、
        // 再到进入对局，经常要 20~40 秒，太短会在正常启动过程中就放弃。
        // 调试页的「重新初始化」按钮会调用 RestartAutoInit 重置计数。
        Game::TickAutoInit(120, 500);
        // 静默策略：连续失败超过 24 次（约 12 秒）就不再弹提示窗，
        // 但 TickAutoInit 仍在后台继续跑，数据一到就恢复显示。
        Game::ApplySilentPolicy(24);
        const Game::ProbeReport &probe = Game::Probe();
        const bool dataReady = (probe.State == Game::ProbeState::Ready);

        // 数据没就绪：不出 ESP，只画启动提示窗。
        // 就绪后正常出画；提示窗自己会延迟 1 秒再淡出。
        if (dataReady && Game::IsAttached() && !CameraLocation.IsZero()) {
            // FOV 读不到/读残时退回 90, 保证 ESP 至少能出图
            float fov = CameraFov;
            if (!(fov > 1.0f && fov < 179.0f)) fov = 90.0f;

            Camera::Setup({CameraLocation,
                           Rotator{CameraRotation.x, CameraRotation.y,
                                   CameraRotation.z},
                           fov},
                          static_cast<float>(abs_ScreenX),
                          static_cast<float>(abs_ScreenY));
        } else {
            Camera::Setup({}, 0.0f, 0.0f);
        }

        // 自瞄: 在相机数据刷新之后跑。内部会自己判断开关和数据可用性。
        AimBridge::Tick();

        // 物资扫描节流
        if (now - lastLootScan > 800) {
            lastLootScan = now;
            ESP::ScanLoot();
        }

        ImDrawList *canvas = ImGui::GetForegroundDrawList();
        if (dataReady && Game::IsAttached() && Camera::IsReady()) {
            ESP::DrawPlayers(canvas);
            ESP::DrawLoot(canvas);
        }

        // 灵动岛必须脱离 ESP 单独绘制。
        // DrawPlayers 有三道早退(数据没就绪 / 没附加 / 相机没就绪),
        // 加载页和主页那些状态下一帧都不会走到, 灵动岛就永远不出现。
        // 这里独立调用, 它只依赖"有没有读到人", 不依赖相机。
        ESP::DrawIsland(canvas);


        // 启动提示：数据没就绪时说明卡在哪一步
        {
            static char hintDetail[192];
            const char *stateText = nullptr;
            switch (probe.State) {
                case Game::ProbeState::Idle:
                case Game::ProbeState::Searching:
                    stateText = "正在检测游戏";
                    break;
                case Game::ProbeState::Verifying:
                    // Verifying 里最常见的停留在「等对局」，
                    // 这时说「正在校验数据」会让人以为出错了。
                    // 已经确认过 Pawn，但坐标为空 → 大概率在加载/大厅。
                    if (probe.SelfPawn && !probe.SelfLocation) {
                        stateText = "等待进入对局";
                    } else {
                        stateText = "正在校验数据";
                    }
                    break;
                case Game::ProbeState::Ready:
                    stateText = "数据已就绪";
                    break;
                case Game::ProbeState::GaveUp:
                    stateText = "初始化失败";
                    break;
            }
            // 副标题永远优先显示「卡在哪一步」，而不是空泛的进度文字
            if (probe.State == Game::ProbeState::GaveUp) {
                snprintf(hintDetail, sizeof(hintDetail), "%s · 调试页可重试",
                         probe.FailReason[0] != '\0' ? probe.FailReason
                                                     : "连续校验失败");
            } else if (probe.State == Game::ProbeState::Ready) {
                snprintf(hintDetail, sizeof(hintDetail), "Actor %d · 玩家 %d",
                         probe.ActorsCount, probe.PlayerCount);
            } else if (probe.Silent) {
                // 静默模式：窗口还在，只是不画。这里不再刷新文案。
                hintDetail[0] = '\0';
            } else if (probe.FailReason[0] != '\0') {
                snprintf(hintDetail, sizeof(hintDetail), "%s  (%d/%d)",
                         probe.FailReason, probe.Attempt,
                         probe.MaxAttempts > 0 ? probe.MaxAttempts : 0);
            } else {
                snprintf(hintDetail, sizeof(hintDetail), "第 %d 次尝试",
                         probe.Attempt);
            }

            GlassMenu::StartupHint hint;
            hint.dataReady = dataReady;
            hint.silent = probe.Silent;
            hint.stateText = stateText;
            hint.detailText = hintDetail;
            hint.attempt = probe.Attempt;
            hint.maxAttempts = probe.MaxAttempts;
            GlassMenu::DrawStartupHint(hint);
        }

        graphics->EndFrame();

        Platform::LimitFrameRate();
    }

    VolumeKeys::Flush(&HandleVolumeKey);
    VolumeKeys::Close();
    Touch::Close();
    if (graphics) graphics->Shutdown();
    if (::window != nullptr) {
        android::ANativeWindowCreator::Destroy(::window);
        ::window = nullptr;
    }

    return 0;
}