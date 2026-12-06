# LiquidGlass 内核 UI · 移植说明

从《千痕泛滥》工程的 `jni/LiquidGlass/` 移植到本工程（三角洲行动 · Paradise 内核）。
原框架是 [LiquidGlass-Cpp](https://github.com/SilentEaves/LiquidGlass-Cpp.git)（默檐，Apache-2.0），
上游基于 Kyant 的 AndroidLiquidGlass。版权头、`LICENSE`、`NOTICE` 原样保留。

## 1. 移植了什么

| 原文件 | 状态 | 说明 |
|---|---|---|
| `GlassConfig.h` `GlassUI.h` `GlassInternal.h` `ColorAdapter.h` | 原样 | 公开 API 与尺寸/动效常量 |
| `Runtime.cpp` `SpringSim.cpp` `SpineSolver.cpp` `BezierPath.cpp` `Icons.cpp` | 原样 | 运行时、弹簧、骨骼形状、贝塞尔、图标 |
| `ColorAdapter.cpp` | 原样 | 明暗主题与配色推导 |
| `TabBar.cpp` | 改 1 处 | 选中透镜改到文字之前绘制（见 §4） |
| `Toggle.cpp` `Slider.cpp` `PillButton.cpp` `PopupMenu.cpp` `Dialog.cpp` | 原样 | 控件动画、命中、拖动逻辑不动 |
| `Context.cpp` `Shaders.cpp` `GlassPanel.cpp` | 不参与编译 | GLES 抓帧 + 双通道模糊 + 折射 shader，本工程没有可用的 GL 帧缓冲 |
| `PhoenixBridge.cpp` | 删除 | 依赖 Phoenix 分支的 ImGui，本工程是官方 1.93 |

新增：

| 文件 | 作用 |
|---|---|
| `GlassHost.h` / `ImGuiCanvas.cpp` | `CanvasBackend` → 官方 ImGui draw list 的适配层，并接管 `startup / beginFrame` |
| `SoftGlass.cpp` | 用同一套 `PanelStyle` 语义做纯 Canvas 的「软玻璃」：外投影、边缘光、内阴影、阶梯高光、按压光斑；同时提供 `glStartup / glReady / glGatherReady` 等空实现，让 `Runtime.cpp` 不需要改 |
| `../include/glass_menu.h`、`../src/ui/glass_menu.cpp` | 按本工程功能重排的界面层（见 §2） |

`GlassUI.h` 只加了两个带默认实现的可选虚函数：`onFillRectGradient()`、`onStrokeLineStrip()`。
不覆写也不影响其它后端。

## 2. 界面布局（按本工程功能重排）

源工程是「首页 / 绘制 / 自瞄 / 美化 / 设置」五页；本工程没有自瞄与美化，多出物资透视、
骨骼来源、驱动/进程状态，所以重排为四页：

- **主页**：帧率与刷新率；四张状态卡（内核驱动 / 游戏进程 / 视野玩家 / 视野物资）；
  「初始化绘制」主按钮；附加状态；世界链、相机、关键偏移的调试信息行。
- **绘制**：九个绘制开关（方框 / 射线 / 骨骼 / 血条 / 距离 / 名字 / 手持 / 头甲 / 人数）
  三列网格；过滤「忽略人机」；骨骼来源（几何推导 / 手动索引）；骨骼索引标注。
- **物资**：物资透视总开关；扫描范围、价格阈值两条滑条；名称 / 价格 / 距离 / 仅已知
  四联开关；价格表条数与「重新加载」按钮。
- **设置**：过录制、界面帧率、运动补偿；保存设置；退出程序；配置路径提示。

菜单默认显示；**音量加 = 打开，音量减 = 收起**（overlay 收不到系统按键，直接读
`/dev/input` 里带 `KEY_VOLUMEUP/KEY_VOLUMEDOWN` 的设备，只读不独占）。收起后
屏幕上不留任何悬浮按钮。顶栏可拖动整块面板。

主题是**半透明白色玻璃**：`setGlassColors()` 传浅色主色，控件内部的对比色、贴片、
轨道与文字会跟着 `detail::lightFlag()` 自动切到深色版本；面板用 0.52 的白叠一层
0.30 白内衬，卡片 0.22~0.26。

尺寸全部走 `lgx::px()`：密度按屏幕短边 / 860 计算（1080 短边 ≈ 1.26 倍，比首版
小一圈），面板宽度上限 1000dp、高度上限 720dp 并统一居中。

## 3. 接入点

- `src/main.cpp`：`Platform::InitRenderEnv()`（中文字体已加载）之后调用 `GlassMenu::Init()`；
  `VolumeKeys::Init()` 打开音量键设备，每帧 `VolumeKeys::Poll()` 驱动菜单显隐。
- `src/draw.cpp`：`UI::Layout_tick_UI()` 直接转 `GlassMenu::Draw()`，旧 ImGui 窗口代码删除。
- `Android.mk`：加入 `src/ui/glass_menu.cpp` 与 `LiquidGlass/*.cpp`，并加 `-ILiquidGlass` 头路径。
- 触摸沿用工程原来的 `Touch::UpdateImGuiInput()`（鼠标事件），LiquidGlass 从
  `glass_host::beginFrame()` 读到指针后自己做命中测试。
- 若外部（如屏幕尺寸变化）触发了悬浮窗重建，`glass_host` 检测到 ImGui 上下文变化会
  重新绑定字体与文本测量回调。

## 4. 与原工程的差异

1. **没有真实背景模糊。** 原工程把 LiquidGlass 画在游戏自己的 GL 帧缓冲上，用
   `glReadPixels` 抓背景再模糊；本工程是 Vulkan + 独立 overlay 窗口，读不到下层的
   游戏画面。`SoftGlass.cpp` 用玻璃不透明度增益 + 阶梯高光 + 边缘光近似材质，
   `PanelStyle.optics.blurPx` 不参与采样。
2. **没有液态「脖子」形变。** `runPanelCapture / runPanelPaint` 是空实现，
   `PopMenu` 的液滴连接不会画出来，菜单本体、圆角、阴影、文字都正常。
   （当前界面还没用到 PopMenu，不影响的交互。）
3. **选中透镜顺序改了。** 纯 Canvas 下透镜层没有折射，压在文字上会把高亮标签字
   盖成灰片；`TabBar.cpp` 里把透镜的 `submitPanel` 挪到文字之前。
4. **Hue / 色相模式**（`SurfaceMode::Hue`）在 `SoftGlass` 里按普通叠加处理，
   按钮的蓝色染的是透明底而不是玻璃本身。

## 5. 编译

`Android.mk` 已经列全。原样用原工程的构建方式：

```
cd jni
ndk-build
```

`tests/` 是开发期工具，**不参与构建**：

- `tests/glass_smoke.cpp` + `tests/smoke_stubs.cpp`：无窗口跑 56 帧并模拟点按 / 拖拽，
  校验切页、开关、滑条、收起/展开菜单的数值联动。
- `tests/glass_render.cpp`：把 `ImDrawData` 用 CPU 光栅化成 PPM，用来在没有真机
  overlay 的环境下检查布局（本目录的四张预览图就是这么出的）。

两者都要链 `prebuilt/libparadise_api.a`，且不编译 `vulkan_*` / `AndroidImgui` / `TouchHelperA`。

## 6. 「过录制」退出进程的修复

旧版设置页点「过录制」会把 `NeedRecreateOverlay` 置位，主循环下一帧整套重建悬浮窗：
`graphics->Shutdown()` → `ImGui::DestroyContext()` → 建新窗口 → `Init_Render()`。
Vulkan 交换链与 ImGui 上下文一起重建，进程直接退出。

镜像开关其实不需要重建：`Platform::RefreshDisplay()` 每 250ms 就会
`SetMirrorEnabled(!HideFromCapture)` + `ProcessMirrorDisplay()`。现在点开关只写配置，
不再碰 `NeedRecreateOverlay`，屏幕录制隐藏即时生效。

## 7. 已知限制

- 玻璃厚度在深色游戏画面上最接近设计，纯白背景（雪地、天空）下对比会弱一些。
- 面板高度写死 720dp 上限；1080p 竖屏下页面内容接近占满，再塞条目需要改成滚动。
- `RefreshDisplay()` 在无窗口测试里返回 0 Hz，真机正常。
