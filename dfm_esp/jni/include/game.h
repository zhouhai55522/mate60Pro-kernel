#pragma once

#include <cstdint>
#include <vector>

#include "types.h"
#include "globals.h"

namespace Game {

    struct Context {
        uintptr_t Module = 0;
        uintptr_t World = 0;
        uintptr_t Level = 0;
        uintptr_t GameState = 0;
        uintptr_t PlayerArray = 0;
        uintptr_t Actors = 0;
        int ActorCount = 0;
        int PlayerStateCount = 0;

        uintptr_t PlayerController = 0;
        uintptr_t Self = 0;
        uintptr_t CameraManager = 0;

        Vec3 CameraLocation{};
        Rotator CameraRotation{};
        float Fov = 0.0f;
    };

    extern Context Current;

    // ---- 初始化握手：自动循环尝试直到数据校验通过 ----
    enum class ProbeState {
        Idle = 0,      // 还没开始
        Searching,     // 驱动 / 进程 / 模块 还没齐
        Verifying,     // 模块已拿到，正在校验世界链
        Ready,         // 全部校验通过
        GaveUp,        // 连续失败次数超限，停止自动重试
    };

    struct ProbeReport {
        ProbeState State = ProbeState::Idle;
        int Attempt = 0;          // 已尝试次数
        int MaxAttempts = 0;      // 上限（0 = 不限）
        bool Driver = false;      // 驱动通道
        bool Process = false;     // 游戏进程
        bool Module = false;      // libUE4.so 基址
        bool World = false;       // GWorld
        bool Level = false;       // PersistentLevel
        bool Actors = false;      // Actors 数组
        bool GameState = false;   // GameState
        bool Controller = false;  // PlayerController 链
        bool SelfPawn = false;    // 自身 Pawn
        bool Camera = false;      // 相机位置 / 朝向可用
        bool SelfLocation = false;// 自身坐标可读
        int  ActorsCount = 0;
        int  PlayerCount = 0;
        float SelfToCamera = 0.0f;// 自身到相机距离（UE 单位）
        // 连续失败太久 → 静默模式：不再弹启动提示窗，但在后台继续检测。
        // 一旦校验通过会自动解除。
        bool Silent = false;
        int  SilentAfter = 24;    // 连续失败多少次进入静默
        char FailReason[128] = {};
    };

    // 驱动通道自检, 未刷入返回 false
    bool InitDriver();

    bool Attach(const char *package = nullptr);

    bool IsAttached();

    void Update();

    // 每 2 秒往 logcat 打一行状态, 便于远程诊断
    void LogState();

    // ---- 自动初始化 ----
    // 每帧调用一次。内部节流（默认 500ms 一次尝试），
    // 连续 maxAttempts 次校验失败后进入 GaveUp 并停止重试。
    // maxAttempts <= 0 表示无限重试。
    void TickAutoInit(int maxAttempts = 20, int intervalMs = 500);

    // 手动重新开始一轮自动初始化（调试页「重试初始化」按钮用）。
    void RestartAutoInit();

    // 读取当前握手状态（绘制启动提示 / 调试页用）。
    const ProbeReport &Probe();

    // 根据连续失败次数更新静默标志。silentAfter: 连续失败多少次进入静默。
    // 静默期间不再弹启动提示窗，但后台仍然按节奏重试；数据就绪后自动解除。
    void ApplySilentPolicy(int silentAfter = 24);

    // 数据是否已完全就绪（等价于 Probe().State == Ready）。
    bool DataReady();

    // 游戏进程是否活着（只查进程，不碰模块/世界）。
    // 用来决定「该不该建悬浮窗」：没有进程就完全静默。
    bool ProcessPresent();

    // PlayerState -> Pawn 列表
    const std::vector<uint64_t> &Players();

    // ULevel::Actors 原始列表 (物资扫描用)
    const std::vector<uint64_t> &Actors();
}