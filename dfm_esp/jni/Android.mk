LOCAL_PATH := $(call my-dir)

# ---- 主模块 ----
include $(CLEAR_VARS)
LOCAL_MODULE := hack

LOCAL_CFLAGS := -std=gnu17
LOCAL_CPPFLAGS := -std=gnu++20
LOCAL_CPPFLAGS += -fexceptions
LOCAL_CPPFLAGS += -frtti
LOCAL_CPPFLAGS += -fvisibility=hidden
LOCAL_CPPFLAGS += -fdata-sections
LOCAL_CPPFLAGS += -ffunction-sections
LOCAL_CPPFLAGS += -funwind-tables
LOCAL_CPPFLAGS += -fstack-protector-strong
LOCAL_CPPFLAGS += -DNDEBUG

LOCAL_CPPFLAGS += -DVK_USE_PLATFORM_ANDROID_KHR
LOCAL_CPPFLAGS += -DIMGUI_IMPL_VULKAN_NO_PROTOTYPES
LOCAL_CPPFLAGS += -DIMGUI_DISABLE_DEBUG_TOOLS

LOCAL_C_INCLUDES += $(LOCAL_PATH)/include
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/ImGui
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/Vulkan
LOCAL_C_INCLUDES += $(LOCAL_PATH)/include/paradise
LOCAL_C_INCLUDES += $(LOCAL_PATH)/LiquidGlass

LOCAL_SRC_FILES := src/main.cpp
LOCAL_SRC_FILES += src/core.cpp
LOCAL_SRC_FILES += src/draw.cpp
# 自瞄算法核心(移植自另一套工程): 纯算法, 无平台依赖。
# 卡尔曼跟踪 / 弹道解算 / 命中盒 / 人类化 / 伺服闭环 / 压枪 / 陀螺仪映射。
LOCAL_SRC_FILES += src/game/aim/AimCore.cpp
# 自瞄集成层: 把游戏数据喂给 AimCore, 再把输出应用到视角。
LOCAL_SRC_FILES += src/aim_bridge.cpp
LOCAL_SRC_FILES += src/ui/glass_menu.cpp
LOCAL_SRC_FILES += src/ui/volume_keys.cpp
# ---- 旧版 LiquidGlass 菜单已停用（界面换成「黑色透明 UI」）----
# 目录保留，需要回滚时取消下面注释并恢复 src/ui/glass_menu.cpp 的液态玻璃实现。
# LOCAL_SRC_FILES += LiquidGlass/ImGuiCanvas.cpp
# LOCAL_SRC_FILES += LiquidGlass/SoftGlass.cpp
# LOCAL_SRC_FILES += LiquidGlass/Runtime.cpp
# LOCAL_SRC_FILES += LiquidGlass/ColorAdapter.cpp
# LOCAL_SRC_FILES += LiquidGlass/SpringSim.cpp
# LOCAL_SRC_FILES += LiquidGlass/SpineSolver.cpp
# LOCAL_SRC_FILES += LiquidGlass/BezierPath.cpp
# LOCAL_SRC_FILES += LiquidGlass/Icons.cpp
# LOCAL_SRC_FILES += LiquidGlass/TabBar.cpp
# LOCAL_SRC_FILES += LiquidGlass/Toggle.cpp
# LOCAL_SRC_FILES += LiquidGlass/Slider.cpp
# LOCAL_SRC_FILES += LiquidGlass/PillButton.cpp
# LOCAL_SRC_FILES += LiquidGlass/PopupMenu.cpp
# LOCAL_SRC_FILES += LiquidGlass/Dialog.cpp
LOCAL_SRC_FILES += src/ImGui/imgui.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_draw.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_tables.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_widgets.cpp
LOCAL_SRC_FILES += src/ImGui/imgui_impl_vulkan.cpp
LOCAL_SRC_FILES += src/ImGui/AndroidImgui.cpp
LOCAL_SRC_FILES += src/ImGui/my_imgui_impl_android.cpp
LOCAL_SRC_FILES += src/ImGui/TouchHelperA.cpp
LOCAL_SRC_FILES += src/ImGui/stb_image.cpp
LOCAL_SRC_FILES += src/ImGui/heiti_ttf.cpp
LOCAL_SRC_FILES += src/Vulkan/GraphicsManager.cpp
LOCAL_SRC_FILES += src/Vulkan/VulkanGraphics.cpp
LOCAL_SRC_FILES += src/Vulkan/vulkan_wrapper.cpp


# NDK r23 起 iostream/fstream 的实现被拆进 libc++_static.a,
# 只写 -static-libstdc++ 时 ndk-build 不会自动把 libc++ 带进链接,
# ItemDB::Load 里的 ifstream / istringstream 就会报 undefined symbol
# (VTT / vtable for basic_ifstream / basic_filebuf 等)。
# 用 LOCAL_STATIC_LIBRARIES 声明, 而不是塞进 LOCAL_LDLIBS,
# 这样 ndk-build 会正确处理顺序与 --exclude-libs。
LOCAL_STATIC_LIBRARIES += c++_static c++abi

LOCAL_LDLIBS := -llog -landroid -lz

include $(BUILD_EXECUTABLE)