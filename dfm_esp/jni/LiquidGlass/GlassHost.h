#pragma once

#include "GlassUI.h"

// 把 LiquidGlass 画布接到宿主 ImGui 上的粘合层。
namespace glass_host {

// 绑定画布后端、初始化运行时。重复调用安全。
bool attach();

// 运行时是否可用。
bool ready();

// 每帧在 ImGui::NewFrame() 之后、EndFrame() 之前调用一次。
void beginFrame(float deltaSeconds, float screenWidth, float screenHeight);

}
