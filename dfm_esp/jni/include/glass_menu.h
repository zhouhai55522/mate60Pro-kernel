#pragma once

// LiquidGlass 原生菜单：把千痕工程的内核 UI 架构移植到本工程后，按本工程的
// ESP 功能重排的界面层。全部绘制走 lgx::Canvas（→ ImGui draw list），不建
// ImGui 窗口。
namespace GlassMenu {

    // ImGui 上下文与中文字体就绪后调用一次。
    void Init();

    // 渲染链换窗口 / 换设备后调用：让菜单丢弃旧纹理句柄。
    // 纹理 ID 绑在旧描述符池上，旋转后继续用就是野引用。
    void OnRenderContextChanged();

    // 每帧调用一次（ImGui::NewFrame 之后、EndFrame 之前）。
    void Draw(bool* main_thread_flag);

    // 菜单显示 / 收起。收起走 Draw 里的时间轴，调用后需要继续出帧。
    void SetVisible(bool visible);
    bool Visible();

    // 当前是否停在「绘制」分区的「设置」子页。
    // 主循环据此决定要不要额外画摆放预览窗。
    bool OnDrawSettingsTab();

    // ---------------- 启动提示窗 ----------------
    // 未检测到游戏数据时，在屏幕正中偏下（全屏手势条上方）画一个小胶囊，
    // 显示当前握手进度与失败原因。数据就绪后再延迟一段时间自动淡出。
    struct StartupHint {
        bool dataReady = false;          // Game::DataReady()
        // silent: 连续检测失败太久 → 不再显示这个提示窗，后台继续检测。
        // 和 dataReady 一样走透明度过渡，所以是「淡出」而不是「瞬消」。
        bool silent = false;
        const char* stateText = "";      // 主状态文字，如「正在检测游戏」
        const char* detailText = "";     // 次要文字：失败原因 / 进度
        int attempt = 0;
        int maxAttempts = 0;
    };

    // 独立绘制，不依赖菜单是否可见。每帧 NewFrame 之后调用。
    void DrawStartupHint(const StartupHint& hint);

    // 数据就绪后延迟多久隐藏提示（毫秒）。默认 1000。
    void SetHintDelayMs(int delayMs);

    // ---------------- 摆放预览窗 ----------------
    // 独立悬浮窗，不嵌在菜单里：菜单打开且停在「绘制/设置」子页时，
    // 出现在菜单左侧，中间留一段空隙。可以单独拖动。
    //
    // 返回 true 表示本帧预览窗处于显示状态（主循环据此判断是否要吃掉触摸）。
    // 位置自动贴到菜单左侧：菜单矩形由 Draw() 内部记录，不需调用方传参。
    bool DrawPreviewWindow(bool menuVisible, bool onSettingsTab);

#ifdef DFM_ANIM_PROBE
    // 仅开发期探针使用：导出动画内部状态，供离线测试量化开合与切页曲线。
    struct AnimProbe {
        float appear;      // 开合视觉进度 0..1
        float appearLinear;// 开合线性时间轴 0..1
        float pageP;       // 切页弹簧位置 0..1
        float liftY;       // 导航高亮块在侧栏内的纵向偏移（像素）
        float navY0;       // 第一个导航项纵向起点，用于换算
        float lift;        // 导航高亮弹簧位置 0..3
    };
    void ProbeAnim(AnimProbe* out);
#endif

}