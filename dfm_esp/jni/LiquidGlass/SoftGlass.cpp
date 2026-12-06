/*
 * SoftGlass —— LiquidGlass 在无 OpenGL 宿主上的面板实现。
 *
 * 原工程（千痕）的 Context.cpp / Shaders.cpp / GlassPanel.cpp 把面板背景交给
 * GLES：先 glReadPixels 抓帧，再用双通道模糊 + 折射 shader 画回去。当前工程是
 * Vulkan + 独立 overlay 窗口，既没有共享的 GL 上下文，也读不到下层游戏画面，
 * 所以这里用同一套 PanelStyle 语义做纯 Canvas 的「软玻璃」：
 *
 *   - DropShadow / InsetShadow   → 多层圆角矩形与描边
 *   - surfaces                   → 底色 + 顶部阶梯高光 + 底部压暗
 *   - EdgeLight                  → 整圈弱边 + 上半圈亮边
 *   - GlowSpot                   → 多层径向光斑
 *   - Optics.blurPx              → 无真实采样，改由玻璃不透明度增益体现厚度
 *
 * 其余控件（TabStrip / Toggle / Slider / PillButton / PopMenu / Modal）的动画、
 * 弹簧与命中逻辑一行未改，全部沿用移植源码。
 */
#include "GlassContext.h"
#include "GlassInternal.h"

#include <cmath>

namespace lgx {

namespace {

constexpr int kArcSegments = 7;
// 4 个圆角 × (段数 + 1) 个点。
constexpr int kRoundPathCap = 4 * (kArcSegments + 1) + 4;

CanvasBackend* backend() { return detail::canvasBackendRef(); }

unsigned packRgb(const Rgba& color) {
    const unsigned r = (unsigned)(clampRange(color.r, 0.0f, 1.0f) * config::COLOR_CHANNEL
                                  + 0.5f);
    const unsigned g = (unsigned)(clampRange(color.g, 0.0f, 1.0f) * config::COLOR_CHANNEL
                                  + 0.5f);
    const unsigned b = (unsigned)(clampRange(color.b, 0.0f, 1.0f) * config::COLOR_CHANNEL
                                  + 0.5f);
    return (r << 16) | (g << 8) | b;
}

unsigned argbOf(const Rgba& color, float gain) {
    return rgba(color.a * gain, packRgb(color));
}

int pushCorner(Point* out, int count, int capacity, float cx, float cy, float radius,
               float fromDegrees, float toDegrees) {
    if (count >= capacity) return count;
    if (radius <= 0.5f) {
        out[count++] = Point(cx, cy);
        return count;
    }
    for (int i = 0; i <= kArcSegments && count < capacity; ++i) {
        const float t = (float)i / (float)kArcSegments;
        const float angle = (fromDegrees + (toDegrees - fromDegrees) * t)
                          * config::DEGREES_TO_RADIANS;
        out[count++] = Point(cx + cosf(angle) * radius, cy + sinf(angle) * radius);
    }
    return count;
}

int buildRoundRect(const Box& box, const Corners& corners, Point* out, int capacity) {
    const float width = box.width();
    const float height = box.height();
    if (width <= 0.0f || height <= 0.0f) return 0;
    const float limit = 0.5f * (width < height ? width : height);
    const float tl = clampRange(corners.topLeft, 0.0f, limit);
    const float tr = clampRange(corners.topRight, 0.0f, limit);
    const float br = clampRange(corners.bottomRight, 0.0f, limit);
    const float bl = clampRange(corners.bottomLeft, 0.0f, limit);

    int count = 0;
    count = pushCorner(out, count, capacity, box.left + tl, box.top + tl, tl, 180.0f, 270.0f);
    count = pushCorner(out, count, capacity, box.right - tr, box.top + tr, tr, 270.0f, 360.0f);
    count = pushCorner(out, count, capacity, box.right - br, box.bottom - br, br, 0.0f, 90.0f);
    count = pushCorner(out, count, capacity, box.left + bl, box.bottom - bl, bl, 90.0f, 180.0f);
    return count;
}

// 只含顶部两角的弧线（左边缘 → 顶边 → 右边缘），用于上半圈高光。
int buildTopArc(const Box& box, float tl, float tr, Point* out, int capacity) {
    const float limit = 0.5f * (box.width() < box.height() ? box.width() : box.height());
    tl = clampRange(tl, 0.0f, limit);
    tr = clampRange(tr, 0.0f, limit);
    int count = 0;
    count = pushCorner(out, count, capacity, box.left + tl, box.top + tl, tl, 180.0f, 270.0f);
    count = pushCorner(out, count, capacity, box.right - tr, box.top + tr, tr, 270.0f, 360.0f);
    return count;
}

void fillPath(const Point* points, int count, unsigned color) {
    if (backend() == nullptr || count < 3) return;
    Canvas canvas(backend());
    canvas.fillPoly(points, count, color);
}

void strokePath(const Point* points, int count, float thickness, unsigned color) {
    if (backend() == nullptr || count < 2) return;
    Canvas canvas(backend());
    canvas.strokePoly(points, count, thickness, color);
}

void strokeStrip(const Point* points, int count, float thickness, unsigned color) {
    if (backend() == nullptr || count < 2) return;
    backend()->onStrokeLineStrip(points, count, thickness, color);
}

void fillCircleSoft(const Point& center, float radius, unsigned color, int segments) {
    if (backend() == nullptr || radius <= 0.5f) return;
    Canvas canvas(backend());
    canvas.fillCircle(center, radius, color, segments);
}

void paintGlass(const PanelStyle& style, const Box& box) {
    if (backend() == nullptr) return;
    if (box.width() <= 0.5f || box.height() <= 0.5f) return;

    const float master = clampRange(style.alpha, 0.0f, 1.0f);
    if (master <= 0.002f) return;

    const bool light = detail::lightFlag();
    const float width = box.width();
    const float height = box.height();
    const float limit = 0.5f * (width < height ? width : height);

    Corners corners;
    corners.topLeft = clampRange(style.corners.topLeft, 0.0f, limit);
    corners.topRight = clampRange(style.corners.topRight, 0.0f, limit);
    corners.bottomRight = clampRange(style.corners.bottomRight, 0.0f, limit);
    corners.bottomLeft = clampRange(style.corners.bottomLeft, 0.0f, limit);

    Point path[kRoundPathCap];

    // ---- 1. 外投影：多层扩散，越外层越淡 ----
    if (style.shadowOn && style.shadow.radiusDp > 0.0f) {
        const float radius = px(style.shadow.radiusDp);
        const float offsetX = px(style.shadow.offsetXDp);
        const float offsetY = px(style.shadow.offsetYDp);
        const unsigned tint = style.shadow.color;
        const float tintAlpha = (float)((tint >> 24) & 0xFFu) / config::COLOR_CHANNEL;
        const float base = tintAlpha * clampRange(style.shadow.alpha, 0.0f, 1.0f) * master;
        const int layers = 8;
        for (int i = layers; i >= 1; --i) {
            const float t = (float)i / (float)layers;
            const float grow = radius * t * 0.9f;
            const float alpha = base * (0.11f * (1.0f - t) + 0.015f);
            if (alpha <= 0.004f) continue;
            const Box shadowBox(box.left - grow + offsetX, box.top - grow + offsetY,
                                box.right + grow + offsetX, box.bottom + grow + offsetY);
            const Corners shadowCorners(corners.topLeft + grow, corners.topRight + grow,
                                        corners.bottomRight + grow, corners.bottomLeft + grow);
            const int count = buildRoundRect(shadowBox, shadowCorners, path, kRoundPathCap);
            fillPath(path, count, rgba(alpha, tint & 0x00FFFFFFu));
        }
    }

    // ---- 2. 玻璃本体 ----
    Rgba surface = style.surface;
    if (surface.a <= 0.004f) surface = style.fallback;
    if (surface.a <= 0.004f) surface = detail::tintFallback();

    // 没有真实背景模糊，把玻璃压得更实一点保证可读；但薄薄一层的高光/透镜
    // （标签栏选中片、按压片）保持原透明度，否则会盖住下面的文字。
    float density = light ? 1.2f : 1.5f;
    if (style.surfaceMode == SurfaceMode::Overlay && surface.a <= 0.16f) density = 1.1f;
    const float bodyGain = master * density;
    const unsigned body = argbOf(surface, bodyGain);
    int count = buildRoundRect(box, corners, path, kRoundPathCap);
    fillPath(path, count, body);

    // 顶部阶梯高光：四层递减高度，模拟竖向渐变（ImGui 圆角矩形不支持真渐变）。
    static const float sheenSpan[6] = {0.72f, 0.56f, 0.42f, 0.28f, 0.16f, 0.07f};
    static const float sheenGain[6] = {0.011f, 0.012f, 0.013f, 0.014f, 0.015f, 0.016f};
    const int sheenLayers = light ? 1 : 6;
    for (int i = 0; i < sheenLayers; ++i) {
        const float span = height * sheenSpan[i];
        if (span <= 1.0f) continue;
        const Box sheenBox(box.left, box.top, box.right, box.top + span);
        const Corners sheenCorners(corners.topLeft, corners.topRight, 0.0f, 0.0f);
        const int sheenCount = buildRoundRect(sheenBox, sheenCorners, path, kRoundPathCap);
        fillPath(path, sheenCount, rgba(sheenGain[i] * master, 0xFFFFFFu));
    }

    // 底部压暗：玻璃厚度感。
    const float bottomSpan = height * 0.32f;
    if (bottomSpan > 2.0f) {
        const Box dimBox(box.left, box.bottom - bottomSpan, box.right, box.bottom);
        const Corners dimCorners(0.0f, 0.0f, corners.bottomRight, corners.bottomLeft);
        const int dimCount = buildRoundRect(dimBox, dimCorners, path, kRoundPathCap);
        fillPath(path, dimCount, rgba((light ? 0.045f : 0.085f) * master, 0x000000u));
    }

    // 浅色玻璃：先铺一层白色内衬提升文字底衬，再补一圈极淡的灰蓝内边。
    if (light) {
        const Box lining(box.left + 2.0f, box.top + 2.0f, box.right - 2.0f,
                         box.bottom - 2.0f);
        const Corners liningCorners(corners.topLeft > 2.0f ? corners.topLeft - 2.0f : 0.0f,
                                    corners.topRight > 2.0f ? corners.topRight - 2.0f : 0.0f,
                                    corners.bottomRight > 2.0f ? corners.bottomRight - 2.0f
                                                               : 0.0f,
                                    corners.bottomLeft > 2.0f ? corners.bottomLeft - 2.0f
                                                              : 0.0f);
        const int liningCount = buildRoundRect(lining, liningCorners, path, kRoundPathCap);
        fillPath(path, liningCount, rgba(0.30f * master * surface.a, 0xFFFFFFu));
    }
    if (light) {
        const Box inner(box.left + 1.0f, box.top + 1.0f, box.right - 1.0f,
                        box.bottom - 1.0f);
        const Corners innerCorners(corners.topLeft > 1.0f ? corners.topLeft - 1.0f : 0.0f,
                                   corners.topRight > 1.0f ? corners.topRight - 1.0f : 0.0f,
                                   corners.bottomRight > 1.0f ? corners.bottomRight - 1.0f
                                                              : 0.0f,
                                   corners.bottomLeft > 1.0f ? corners.bottomLeft - 1.0f
                                                             : 0.0f);
        const int innerCount = buildRoundRect(inner, innerCorners, path, kRoundPathCap);
        strokePath(path, innerCount, 1.0f, rgba(0.07f * master, 0x2A3542u));
    }

    // ---- 3. 边缘光 ----
    if (style.edgeOn && style.edge.alpha > 0.004f) {
        const unsigned tint = style.edge.color;
        const float tintAlpha = (float)((tint >> 24) & 0xFFu) / config::COLOR_CHANNEL;
        const float rawWidth = px(style.edge.widthDp > 0.0f ? style.edge.widthDp : 0.5f);
        const float thickness = rawWidth < 1.0f ? 1.0f : rawWidth;
        const float alpha = tintAlpha * clampRange(style.edge.alpha, 0.0f, 1.0f) * master;

        count = buildRoundRect(box, corners, path, kRoundPathCap);
        strokePath(path, count, thickness, rgba(alpha * 0.5f, tint & 0x00FFFFFFu));

        const int arcCount = buildTopArc(box, corners.topLeft, corners.topRight, path,
                                         kRoundPathCap);
        strokeStrip(path, arcCount, thickness,
                    rgba(alpha * (light ? 0.85f : 0.95f), tint & 0x00FFFFFFu));
    }

    // ---- 4. 内阴影 ----
    if (style.insetOn && style.inset.alpha > 0.004f) {
        const unsigned tint = style.inset.color;
        const float tintAlpha = (float)((tint >> 24) & 0xFFu) / config::COLOR_CHANNEL;
        const float alpha = tintAlpha * clampRange(style.inset.alpha, 0.0f, 1.0f) * master;
        const float reach = px(style.inset.radiusDp);
        const int rings = 3;
        for (int i = 1; i <= rings; ++i) {
            const float inset = reach * (float)i / (float)rings * 0.45f;
            if (inset < 0.6f) continue;
            const Box inner(box.left + inset, box.top + inset, box.right - inset,
                            box.bottom - inset);
            const Corners innerCorners(corners.topLeft > inset ? corners.topLeft - inset : 0.0f,
                                       corners.topRight > inset ? corners.topRight - inset : 0.0f,
                                       corners.bottomRight > inset ? corners.bottomRight - inset
                                                                   : 0.0f,
                                       corners.bottomLeft > inset ? corners.bottomLeft - inset
                                                                  : 0.0f);
            const int innerCount = buildRoundRect(inner, innerCorners, path, kRoundPathCap);
            strokePath(path, innerCount, 1.0f,
                       rgba(alpha * 0.5f / (float)i, tint & 0x00FFFFFFu));
        }
    }

    // ---- 5. 按压光斑 ----
    if (style.glow.on && style.glow.progress > 0.002f) {
        const float shorter = width < height ? width : height;
        const float reach = shorter * config::Render::GLOW_REACH_SCALE;
        const Point center(box.left + style.glow.x, box.top + style.glow.y);
        const float level = clampRange(style.glow.progress, 0.0f, 1.0f) * master;
        for (int i = 6; i >= 1; --i) {
            const float t = (float)i / 6.0f;
            const float radius = reach * t;
            const float alpha = level * 0.045f * (1.0f - t * 0.55f);
            if (alpha <= 0.002f) continue;
            fillCircleSoft(center, radius, rgba(alpha, 0xFFFFFFu), 28);
        }
    }
}

}  // namespace

namespace detail {

// ---- 像素比例 ----
float pixelScaleXOf() {
    const Surface& surface = surfaceRef();
    return surface.pixelScaleX > 0.0f ? surface.pixelScaleX : 1.0f;
}

float pixelScaleYOf() {
    const Surface& surface = surfaceRef();
    return surface.pixelScaleY > 0.0f ? surface.pixelScaleY : 1.0f;
}

// ---- 背景抓帧（纯 Canvas 后端没有采样源） ----
void bindBackdrop(unsigned int, int, int) {}
void releaseBackdrop() {}
void resetJobs() {}

// ---- 原 GL 管线接口的兜底：运行时照常推进，只是不渲染 GL 面板 ----
bool glStartup() { return true; }
void glShutdown() {}
bool glReady() { return true; }
void glBeginFrame() {}
bool glGatherReady() { return false; }

}  // namespace detail

// ---- 面板提交：立刻用 Canvas 画完 ----
int submitPanel(const PanelStyle& style, const Box& box) {
    if (detail::canvasBackendRef() == nullptr) return -1;
    if (box.width() <= 0.5f || box.height() <= 0.5f) return -1;
    paintGlass(style, box);
    return 0;
}

void runPanelCapture(int, const Box&) {}
void runPanelPaint(int, const Box&) {}

}  // namespace lgx
