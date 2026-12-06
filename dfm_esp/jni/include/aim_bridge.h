#pragma once

// 自瞄集成层: 把游戏数据喂给 aimcore::Engine, 再把输出应用到视角上。
//
// 分工:
//   AimCore  (src/game/aim/AimCore.cpp)  —— 纯算法, 不认识这个工程的任何类型
//   aim_bridge (本文件)                  —— 唯一知道 Player::Entity / Camera /
//                                           Reader 的地方
//
// 这样做的好处是算法可以独立单测, 而集成层很薄, 出问题容易定位。

#include <cstdint>

#include "player.h"
#include "types.h"

namespace AimBridge {

    // 自瞄可调参数。菜单直接改这里的字段, 下一帧生效。
    struct Settings {
        bool Master = false;          // 总开关
        int AimPart = 0;              // 0 智能 / 1 头 / 2 胸 / 3 骨盆
        bool IgnoreAI = true;
        bool IgnoreDowned = true;

        float FovRadiusPx = 260.0f;   // 自瞄圈半径 (物理像素)
        float HipfireDistance = 25.0f; // 腰射距离内不要求开镜
        float AdsDistance = 300.0f;    // 开镜最大交战距离

        float AimSpeed = 240.0f;      // 最大视角角速度 deg/s
        float Deadzone = 0.08f;       // 死区 deg
        float Prediction = 1.0f;      // 预判强度 0..1.5
        float LatencyMs = 30.0f;

        bool Humanize = true;
        float HumanizeStrength = 65.0f;
        float ReactionMs = 150.0f;

        bool Recoil = false;          // 压枪
        float RecoilStrength = 1.0f;

        bool DrawFov = true;          // 画自瞄圈
        bool DrawTarget = true;       // 画锁定目标

        // 应用方式: 0 = 直接改视角内存 (立即, 无平滑), 1 = 平滑步进
        int ApplyMode = 1;
    };

    // 运行状态, 供菜单/绘制读取。
    struct Status {
        bool Engaged = false;
        bool Calibrated = false;
        bool Calibrating = false;
        uint64_t TargetId = 0;
        int Part = 0;
        float DistM = 0.0f;
        float ErrYaw = 0.0f;
        float ErrPitch = 0.0f;
        float AimYaw = 0.0f;
        float AimPitch = 0.0f;
        float FovAngleDeg = 0.0f;
        int Candidates = 0;
        int TargetsTotal = 0;
        float NearestDistM = 0.0f;
        float NearestAngleDeg = 0.0f;
        char State[32] = "idle";
    };

    extern Settings Current;
    extern Status LastStatus;

    // 每帧调用一次 (主循环里, Game::Update 之后)。
    // 内部会读当前相机/自身/目标列表, 跑一次 aimcore::Tick,
    // 然后按 ApplyMode 把结果写回视角。
    void Tick();

    void Reset();

    // 目标到相机(自身)的距离, 单位米。供 ESP 与自瞄共用。
    float DistanceToSelf(const Player::Entity &e);

    // 自身队伍号, 读不到返回 -1。带缓存, 换 Pawn 时重读。
    int32_t SelfTeam();

}  // namespace AimBridge