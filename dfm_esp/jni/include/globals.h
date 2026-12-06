#pragma once

#include <cstdint>
#include <memory>

#include "imgui.h"
#include "ANativeWindowCreator.h"
#include "AndroidImgui.h"

#include "types.h"

struct ImFont;
struct ImGuiWindow;
struct ANativeWindow;

struct WindowRect {
    float PosX = 0.0f;
    float PosY = 0.0f;
    float Width = 0.0f;
    float Height = 0.0f;
};

struct AimedBone {
    bool Valid = false;
    int Index = -1;
    float Distance = 0.0f;
    Vec2 Screen{};
    char Name[64] = {};
};

extern AimedBone AimedBonePoint;

extern std::unique_ptr<AndroidImgui> graphics;
extern ANativeWindow *window;
extern android::ANativeWindowCreator::DisplayInfo displayInfo;
extern ImGuiWindow *g_window;
extern ImFont *zh_font;

extern int abs_ScreenX;
extern int abs_ScreenY;
extern int native_window_screen_x;
extern int native_window_screen_y;
extern float px;
extern float py;

extern long int libUE4;
extern long int Uworld;
extern long int Uleve;
extern long int Arrayaddr;
extern long int MySelf;
extern long int Gname;
extern long int PlayerController;
extern long int CameraManagerPtr;
extern long int GameStatePtr;
extern long int PlayerArrayPtr;
extern int Count;        // 世界 Actor 数量
extern int PlayerCount;  // PlayerArray 数量

extern Vec3 CameraLocation;
extern Vec3 CameraRotation;
extern float CameraFov;

extern bool Initialized;      // 已 attach 到游戏
extern bool DriverReady;      // 内核驱动通道可用
extern bool NeedRecreateOverlay;
extern bool NeedRestoreWindow;
extern int VisiblePlayers;    // 本帧画出的玩家数
extern int VisibleLoots;      // 本帧画出的物资数
extern float FrameRate;
extern WindowRect LastWindow;

extern char StatusText[256];

extern ImColor BoxColor;
extern ImColor SnaplineColor;
extern ImColor BoneColor;
extern ImColor OccludedBoxColor;
extern ImColor OccludedLineColor;
extern ImColor LootColor;
extern ImColor EnemyColor;
extern ImColor TeamColor;
