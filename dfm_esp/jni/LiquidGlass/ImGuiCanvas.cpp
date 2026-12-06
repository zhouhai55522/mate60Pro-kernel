/*
 * LiquidGlass → Dear ImGui 画布后端。
 *
 * 原工程（千痕）把 LiquidGlass 画在 Phoenix/ImGui 的 draw list 上，背景模糊走
 * OpenGL 采集。本工程是 Vulkan + 独立 overlay 窗口，抓不到游戏画面，所以这里
 * 只保留 ImGui draw list 这一条路径：CanvasBackend 的每个绘制动词都落到
 * ImDrawList，背景模糊由 SoftGlass.cpp 用多层玻璃材质近似。
 *
 * 依赖：imgui.h（宿主工程自带的 1.93 分支）。
 */
#include "GlassHost.h"

#include "GlassInternal.h"

#include "imgui.h"

#include <cfloat>
#include <cstdint>
#include <vector>

namespace {

ImDrawList* g_list = nullptr;
ImFont* g_font = nullptr;
ImGuiContext* g_context = nullptr;
bool g_attached = false;
bool g_started = false;

inline ImVec2 toVec(const lgx::Point& p) { return ImVec2(p.x, p.y); }

inline ImVec2 minOf(const lgx::Box& b) { return ImVec2(b.left, b.top); }
inline ImVec2 maxOf(const lgx::Box& b) { return ImVec2(b.right, b.bottom); }

// LiquidGlass 用 ARGB（a<<24 | r<<16 | g<<8 | b），ImGui 用 ABGR。
inline ImU32 toColor(unsigned int argb) {
    return IM_COL32((argb >> 16) & 0xFFu, (argb >> 8) & 0xFFu, argb & 0xFFu,
                    (argb >> 24) & 0xFFu);
}

class ImGuiBackend final : public lgx::CanvasBackend {
public:
    ImDrawList* list() {
        if (g_list != nullptr) return g_list;
        return ImGui::GetForegroundDrawList();
    }

    lgx::Box clipRect() override {
        ImDrawList* d = list();
        const ImVec2 a = d->GetClipRectMin();
        const ImVec2 b = d->GetClipRectMax();
        return lgx::Box(a.x, a.y, b.x, b.y);
    }

    void onFillRect(const lgx::Box& box, float radius, unsigned int color) override {
        list()->AddRectFilled(minOf(box), maxOf(box), toColor(color),
                              radius > 0.0f ? radius : 0.0f);
    }

    void onFillRectGradient(const lgx::Box& box, float radius, unsigned int topColor,
                            unsigned int bottomColor) override {
        ImDrawList* d = list();
        const ImVec2 a = minOf(box);
        const ImVec2 b = maxOf(box);
        const float r = radius > 0.0f ? radius : 0.0f;
        // ImGui 的矩形渐变不支持圆角，用分段纯色近似：圆角会吃掉的分段直接跳过。
        const int segments = 12;
        const float span = b.y - a.y;
        if (span <= 0.5f) {
            d->AddRectFilled(a, b, toColor(topColor), r);
            return;
        }
        for (int i = 0; i < segments; ++i) {
            const float t0 = (float)i / (float)segments;
            const float t1 = (float)(i + 1) / (float)segments;
            const lgx::Rgba top = lgx::rgbaOf(topColor);
            const lgx::Rgba bottom = lgx::rgbaOf(bottomColor);
            const lgx::Rgba mixed = lgx::Rgba(
                lgx::lerp(top.r, bottom.r, (t0 + t1) * 0.5f),
                lgx::lerp(top.g, bottom.g, (t0 + t1) * 0.5f),
                lgx::lerp(top.b, bottom.b, (t0 + t1) * 0.5f),
                lgx::lerp(top.a, bottom.a, (t0 + t1) * 0.5f));
            const ImU32 col = IM_COL32((int)(mixed.r * 255.0f + 0.5f),
                                       (int)(mixed.g * 255.0f + 0.5f),
                                       (int)(mixed.b * 255.0f + 0.5f),
                                       (int)(mixed.a * 255.0f + 0.5f));
            const ImVec2 p0(a.x, a.y + span * t0);
            const ImVec2 p1(b.x, a.y + span * t1 + 0.5f);
            const float segRadius = (i == 0 || i == segments - 1) ? r : 0.0f;
            if (i == 0) {
                d->AddRectFilled(p0, p1, col, r);
            } else if (i == segments - 1) {
                d->AddRectFilled(p0, p1, col, r);
            } else {
                d->AddRectFilled(p0, p1, col, segRadius);
            }
        }
    }

    void onStrokeRect(const lgx::Box& box, float radius, float thickness,
                      unsigned int color) override {
        list()->AddRect(minOf(box), maxOf(box), toColor(color),
                        radius > 0.0f ? radius : 0.0f, thickness > 0.0f ? thickness : 1.0f);
    }

    void onFillPoly(const lgx::Point* points, int count, unsigned int color) override {
        if (points == nullptr || count < 3) return;
        std::vector<ImVec2> verts;
        verts.reserve((size_t)count);
        for (int i = 0; i < count; ++i) verts.push_back(toVec(points[i]));
        list()->AddConvexPolyFilled(verts.data(), count, toColor(color));
    }

    void onFillConcave(const lgx::Point* points, int count, unsigned int color) override {
        if (points == nullptr || count < 3) return;
        std::vector<ImVec2> verts;
        verts.reserve((size_t)count);
        for (int i = 0; i < count; ++i) verts.push_back(toVec(points[i]));
        list()->AddConcavePolyFilled(verts.data(), count, toColor(color));
    }

    void onStrokePoly(const lgx::Point* points, int count, float thickness,
                      unsigned int color) override {
        if (points == nullptr || count < 2) return;
        std::vector<ImVec2> verts;
        verts.reserve((size_t)count);
        for (int i = 0; i < count; ++i) verts.push_back(toVec(points[i]));
        list()->AddPolyline(verts.data(), count, toColor(color), ImDrawFlags_Closed,
                            thickness > 0.0f ? thickness : 1.0f);
    }

    void onStrokeLineStrip(const lgx::Point* points, int count, float thickness,
                           unsigned int color) override {
        if (points == nullptr || count < 2) return;
        std::vector<ImVec2> verts;
        verts.reserve((size_t)count);
        for (int i = 0; i < count; ++i) verts.push_back(toVec(points[i]));
        list()->AddPolyline(verts.data(), count, toColor(color), 0,
                            thickness > 0.0f ? thickness : 1.0f);
    }

    void onLine(const lgx::Point& from, const lgx::Point& to, unsigned int color,
                float thickness) override {
        list()->AddLine(toVec(from), toVec(to), toColor(color),
                        thickness > 0.0f ? thickness : 1.0f);
    }

    void onFillCircle(const lgx::Point& center, float radius, unsigned int color,
                      int segments) override {
        list()->AddCircleFilled(toVec(center), radius, toColor(color),
                                segments > 0 ? segments : 0);
    }

    void onFillTriangle(const lgx::Point& a, const lgx::Point& b, const lgx::Point& c,
                        unsigned int color) override {
        list()->AddTriangleFilled(toVec(a), toVec(b), toVec(c), toColor(color));
    }

    void onFillArc(const lgx::Point& center, float radius, float fromRadians,
                   float toRadians, unsigned int color, int segments) override {
        ImDrawList* d = list();
        d->PathArcTo(toVec(center), radius, fromRadians, toRadians,
                     segments > 0 ? segments : 24);
        d->PathLineTo(toVec(center));
        d->PathFillConvex(toColor(color));
    }

    void onText(const lgx::Point& position, float size, unsigned int color,
                const char* content, float wrapWidth) override {
        if (content == nullptr || content[0] == '\0') return;
        ImFont* font = g_font != nullptr ? g_font : ImGui::GetFont();
        if (font == nullptr || size <= 0.5f) return;
        list()->AddText(font, size, toVec(position), toColor(color), content, nullptr,
                        wrapWidth);
    }

    void onImage(unsigned int texture, const lgx::Box& box, const lgx::Point& uvMin,
                 const lgx::Point& uvMax, unsigned int color) override {
        if (texture == 0u) return;
        list()->AddImage(ImTextureRef((ImTextureID)(intptr_t)texture), minOf(box),
                         maxOf(box), toVec(uvMin), toVec(uvMax), toColor(color));
    }

    void onPushClip(const lgx::Box& box) override {
        list()->PushClipRect(minOf(box), maxOf(box), true);
    }

    void onPopClip() override { list()->PopClipRect(); }

    // 面板本体由 SoftGlass.cpp 在 submitPanel 里直接画完，这里不需要 GPU 回调。
    void onPanelCapture(int) override {}
    void onPanelPaint(int) override {}

    lgx::PointerProbe onProbe(const lgx::Box& box, const void*, bool interactive) override {
        lgx::PointerProbe probe;
        if (!interactive) return probe;
        // 必须用 lgx 自己的指针状态：宿主可以把它挪到屏外来整页禁用交互，
        // 控件内部（Slider 的取点、Toggle 的拖动）也读同一份数据。
        const lgx::PointerState& pointer = lgx::detail::pointerRef();
        const bool inside = box.holds(pointer.x, pointer.y);
        probe.held = inside && pointer.down;
        probe.activated = inside && pointer.pressed;
        probe.clicked = inside && pointer.released;
        return probe;
    }

    void onBlockPointer(const lgx::Box&) override {}
    void onClearPointerBlock() override {}
};

ImGuiBackend g_backend;

lgx::TextSize measureText(const char* content, float size) {
    lgx::TextSize span;
    if (content == nullptr || content[0] == '\0') return span;
    ImFont* font = g_font != nullptr ? g_font : ImGui::GetFont();
    if (font == nullptr) return span;
    const ImVec2 size2 = font->CalcTextSizeA(size, FLT_MAX, 0.0f, content);
    span.width = size2.x;
    span.height = size2.y;
    return span;
}

}  // namespace

namespace glass_host {

bool attach() {
    if (g_attached) return true;
    g_context = ImGui::GetCurrentContext();
    g_font = ImGui::GetFont();
    lgx::attachCanvasBackend(&g_backend);
    lgx::setTextMeasurer(&measureText);
    lgx::setBackdropEnabled(false);  // 没有真实抓帧，玻璃走材质近似
    g_started = lgx::startup();
    g_attached = g_started;
    return g_attached;
}

bool ready() { return g_started; }

void beginFrame(float deltaSeconds, float screenWidth, float screenHeight) {
    if (!g_started) return;
    // 「过录制」开关会重建悬浮窗与 ImGui 上下文，字体指针必须跟着换。
    ImGuiContext* context = ImGui::GetCurrentContext();
    if (context != g_context) {
        g_context = context;
        g_font = ImGui::GetFont();
        lgx::setTextMeasurer(&measureText);
    }
    g_list = ImGui::GetForegroundDrawList();
    if (g_font == nullptr) g_font = ImGui::GetFont();

    const float width = screenWidth > 1.0f ? screenWidth : 1080.0f;
    const float height = screenHeight > 1.0f ? screenHeight : 1920.0f;

    // 密度按短边算：横屏 overlay 的宽度可以到 2400+，按宽度缩放会把
    // 顶栏、标签栏撑到占满屏幕。
    const float shortSide = width < height ? width : height;
    lgx::setScale(shortSide / 860.0f);

    const float dt = deltaSeconds > 0.0f ? deltaSeconds : (1.0f / 60.0f);
    lgx::beginFrame(dt);

    lgx::Surface surface;
    surface.width = width;
    surface.height = height;
    surface.pixelScaleX = 1.0f;
    surface.pixelScaleY = 1.0f;
    lgx::setSurface(surface);

    ImGuiIO& io = ImGui::GetIO();
    lgx::PointerState pointer;
    pointer.x = io.MousePos.x;
    pointer.y = io.MousePos.y;
    pointer.down = ImGui::IsMouseDown(0);
    pointer.pressed = ImGui::IsMouseClicked(0);
    pointer.released = ImGui::IsMouseReleased(0);
    lgx::setPointer(pointer);

    lgx::setHostBounds(lgx::Box(0.0f, 0.0f, width, height));
}

}  // namespace glass_host
