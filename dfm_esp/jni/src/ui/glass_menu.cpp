/*
 * 黑色透明 UI —— 移植自《黑色透明UI10》的 QianyuMenu 界面风格。
 *
 * 本版改动：
 *   - 菜单固定在屏幕正中，移除拖拽。
 *   - 整体尺寸缩小（base 860x620）。
 *   - 去掉全部外阴影与底部内阴影，只保留玻璃高光与描边。
 *   - 预览窗固定位置，不可拖动。
 */
#include "glass_menu.h"

#include "camera.h"
#include "aim_bridge.h"
#include "config.h"
#include "esp.h"
#include "game.h"
#include "globals.h"
#include "imgui.h"
#include "itemdb.h"
#include "memory.h"
#include "offsets.h"
#include "platform.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <time.h>
#include <vector>

namespace {

// ---------------- 色板 ----------------
struct Theme {
    ImU32 winBg;
    ImU32 winBorder;
    ImU32 innerEdge;
    ImU32 line;
    ImU32 ink;
    ImU32 ink2;
    ImU32 acc;
    ImU32 card;
    ImU32 field;
    ImU32 track;
    ImU32 sideSel;
    ImU32 toggleOff;
    ImU32 ok;
    ImU32 warn;
    ImU32 err;
};

Theme T;

void ApplyTheme(int) {
    T.winBg = IM_COL32(255, 255, 255, 208);
    T.winBorder = IM_COL32(255, 255, 255, 220);
    T.innerEdge = IM_COL32(255, 255, 255, 240);
    T.line = IM_COL32(196, 202, 214, 150);
    T.ink = IM_COL32(24, 26, 32, 255);
    T.ink2 = IM_COL32(104, 112, 126, 255);
    T.acc = IM_COL32(255, 255, 255, 255);
    T.card = IM_COL32(255, 255, 255, 168);
    T.field = IM_COL32(255, 255, 255, 190);
    T.track = IM_COL32(228, 232, 240, 255);
    T.sideSel = IM_COL32(255, 255, 255, 200);
    T.toggleOff = IM_COL32(220, 224, 232, 255);
    T.ok = IM_COL32(24, 26, 32, 255);
    T.warn = IM_COL32(104, 112, 126, 255);
    T.err = IM_COL32(24, 26, 32, 255);
}

// ---------------- 状态 ----------------
enum Page { kHome = 0, kDraw = 1, kAim = 2, kLoot = 3, kDebug = 4, kSet = 5 };

constexpr float kToggleDuration = 0.38f;
constexpr float kPageDuration = 0.26f;
constexpr float kLiftDuration = 0.26f;

struct MenuState {
    Page page = kHome;
    Page prevPage = kHome;
    int style = 0;
    bool visible = true;
    float x = 0.0f;
    float y = 0.0f;
    bool placed = false;
    bool dragging = false;   // 已停用，保留字段避免外部引用报错
    float slide = 1.0f;
    float pageP = 1.0f;
    float appear = 0.0f;
    float appearLinear = 0.0f;
    float openDur = kToggleDuration;
    float liftP = 0.0f;
    float liftFrom = 0.0f;
    float liftT = 1.0f;
    float pageT = 1.0f;
    bool closing = false;

    int drawTab = 0;
    float drawTabP = 1.0f;
};

MenuState g_menu;
bool g_ready = false;
float g_scale = 1.0f;

// ---- 摆放预览窗状态 ----
bool g_previewVisible = true;
bool g_previewPlaced = false;
float g_previewX = 0.0f;
float g_previewY = 0.0f;
float g_saveFlash = 0.0f;

float g_menuRectX = 0.0f;
float g_menuRectY = 0.0f;
float g_menuRectW = 0.0f;
float g_menuRectH = 0.0f;

inline float S(float value) { return value * g_scale; }

float TextW(const char* text, float size) {
    if (text == nullptr || text[0] == '\0') return 0.0f;
    return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
}

void Text(ImDrawList* dl, float x, float y, float size, ImU32 color, const char* text) {
    if (text == nullptr || text[0] == '\0') return;
    dl->AddText(ImGui::GetFont(), size, ImVec2(x, y), color, text);
}

float Anim(ImGuiID id, bool on, float speed = 14.0f) {
    ImGuiStorage* storage = ImGui::GetStateStorage();
    float value = storage->GetFloat(id, on ? 1.0f : 0.0f);
    const float target = on ? 1.0f : 0.0f;
    const float dt = std::min(ImGui::GetIO().DeltaTime, 0.05f);
    value += (target - value) * std::min(1.0f, speed * dt);
    storage->SetFloat(id, value);
    return value;
}

ImU32 Lerp(ImU32 from, ImU32 to, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const int ar = (from >> IM_COL32_R_SHIFT) & 0xFF, ag = (from >> IM_COL32_G_SHIFT) & 0xFF,
              ab = (from >> IM_COL32_B_SHIFT) & 0xFF, aa = (from >> IM_COL32_A_SHIFT) & 0xFF;
    const int br = (to >> IM_COL32_R_SHIFT) & 0xFF, bg = (to >> IM_COL32_G_SHIFT) & 0xFF,
              bb = (to >> IM_COL32_B_SHIFT) & 0xFF, ba = (to >> IM_COL32_A_SHIFT) & 0xFF;
    const int r = (int)(ar + (br - ar) * t + 0.5f);
    const int g = (int)(ag + (bg - ag) * t + 0.5f);
    const int b = (int)(ab + (bb - ab) * t + 0.5f);
    const int a = (int)(aa + (ba - aa) * t + 0.5f);
    return IM_COL32(r, g, b, a);
}

ImU32 Alpha(ImU32 color, float alpha) {
    const int a = (int)(((color >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(alpha, 0.0f, 1.0f));
    return (color & 0x00FFFFFFu) | ((ImU32)a << IM_COL32_A_SHIFT);
}

inline bool HitClick(const ImVec2& a, const ImVec2& b) {
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    return ImGui::IsMouseClicked(ImGuiMouseButton_Left) && mouse.x >= a.x && mouse.x <= b.x
        && mouse.y >= a.y && mouse.y <= b.y;
}

// ---------------- 缓动 ----------------
float EaseOpen(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    constexpr float c1 = 1.25f;
    constexpr float c3 = c1 + 1.0f;
    const float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

float EaseSlide(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

float EaseLift(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    if (t < 0.5f) return 4.0f * t * t * t;
    const float u = -2.0f * t + 2.0f;
    return 1.0f - u * u * u * 0.5f;
}

float RandRange(float lo, float hi) {
    return lo + (hi - lo) * ((float)(rand() % 1000) / 999.0f);
}

struct Petal {
    float x, y, vx, vy, rot, spin, size, sway;
};

constexpr int kPetalCount = 34;
Petal g_petals[kPetalCount];
bool g_petalsReady = false;
float g_animTime = 0.0f;

void ResetPetal(Petal& petal, float w, float h, bool spread) {
    petal.x = RandRange(-12.0f, w + 12.0f);
    petal.y = spread ? RandRange(-h, h) : RandRange(-50.0f, -8.0f);
    petal.vx = RandRange(-16.0f, 8.0f);
    petal.vy = RandRange(24.0f, 58.0f);
    petal.rot = RandRange(0.0f, 6.283f);
    petal.spin = RandRange(-1.5f, 1.5f);
    petal.size = RandRange(3.0f, 6.5f);
    petal.sway = RandRange(0.0f, 6.283f);
}

void UpdatePetals(float dt, float w, float h) {
    if (!g_petalsReady) {
        srand(20261113);
        for (Petal& petal : g_petals) ResetPetal(petal, w, h, true);
        g_petalsReady = true;
    }
    for (Petal& petal : g_petals) {
        petal.y += petal.vy * dt;
        petal.x += petal.vx * dt + sinf(g_animTime * 1.6f + petal.sway) * 0.55f;
        petal.rot += petal.spin * dt;
        if (petal.y > h + 26.0f || petal.x < -26.0f || petal.x > w + 26.0f) {
            ResetPetal(petal, w, h, false);
        }
    }
}

void DrawPetals(ImDrawList* dl, const ImVec2& pos, const ImVec2& size) {
    dl->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), true);
    for (const Petal& petal : g_petals) {
        const ImVec2 center(pos.x + petal.x, pos.y + petal.y);
        dl->AddEllipseFilled(center, ImVec2(petal.size, petal.size * 0.6f),
                             IM_COL32(255, 255, 255, 170), petal.rot, 10);
        dl->AddEllipseFilled(ImVec2(center.x - petal.size * 0.2f, center.y - petal.size * 0.2f),
                             ImVec2(petal.size * 0.45f, petal.size * 0.28f),
                             IM_COL32(255, 224, 236, 170), petal.rot, 8);
    }
    dl->PopClipRect();
}

// ---- 自定义图片 ----
// 内置的 Q 版小人已移除。图片完全由用户在「设置」页指定路径。
// 路径为空 -> 什么都不画。路径变了 -> 重新加载一次。
void *g_customTex = nullptr;
ImGuiContext *g_customCtx = nullptr;
char g_loadedPath[256] = {0};   // 当前纹理对应的路径, 用来判断是否需要重载

void ResetCustomTexture() {
    g_customTex = nullptr;
    g_loadedPath[0] = '\0';
    g_customCtx = nullptr;
}

// 从磁盘读文件进内存。返回的 buffer 由调用方 free。
static bool ReadWholeFile(const char *path, unsigned char **outData, int *outSize) {
    *outData = nullptr;
    *outSize = 0;
    if (path == nullptr || path[0] == '\0') return false;

    FILE *fp = std::fopen(path, "rb");
    if (fp == nullptr) return false;

    std::fseek(fp, 0, SEEK_END);
    const long size = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);
    if (size <= 0 || size > 32 * 1024 * 1024) {   // 超过 32MB 直接拒绝
        std::fclose(fp);
        return false;
    }

    unsigned char *buf = static_cast<unsigned char *>(std::malloc((size_t)size));
    if (buf == nullptr) { std::fclose(fp); return false; }

    const size_t got = std::fread(buf, 1, (size_t)size, fp);
    std::fclose(fp);
    if (got != (size_t)size) { std::free(buf); return false; }

    *outData = buf;
    *outSize = (int)size;
    return true;
}

void EnsureCustomTexture() {
    const char *path = ConfigManager::Current.CustomImagePath;

    // 路径为空: 清掉纹理, 不画
    if (path[0] == '\0') {
        if (g_customTex != nullptr || g_loadedPath[0] != '\0') ResetCustomTexture();
        return;
    }

    ImGuiContext *ctx = ImGui::GetCurrentContext();

    // 路径没变、上下文没变、纹理还在: 直接复用
    if (ctx == g_customCtx && g_customTex != nullptr &&
        std::strcmp(g_loadedPath, path) == 0) {
        return;
    }

    // 需要(重新)加载
    ResetCustomTexture();
    g_customCtx = ctx;

#ifdef DFM_TEST_FAKE_TEXTURE
    g_customTex = (void *)(intptr_t)1;
    std::snprintf(g_loadedPath, sizeof(g_loadedPath), "%s", path);
    return;
#else
    if (!graphics) return;

    unsigned char *buf = nullptr;
    int size = 0;
    if (!ReadWholeFile(path, &buf, &size)) return;

    TextureInfo info = graphics->LoadTextureFromMemory(buf, size);
    std::free(buf);

    if (info.DS != 0) {
        g_customTex = (void *)(intptr_t)info.DS;
        std::snprintf(g_loadedPath, sizeof(g_loadedPath), "%s", path);
    }
#endif
}

// 侧栏底部画自定义图片。没有设置图片时什么都不画。
void DrawCustomImage(ImDrawList *dl, float cx, float cy, float scale, float squash = 1.0f) {
    EnsureCustomTexture();
    if (g_customTex == nullptr) return;

    const float t = g_animTime;
    const float breathe = sinf(t * 1.6f) * 2.0f * scale;
    const float sway = sinf(t * 0.9f) * 0.035f;
    const float half = 70.0f * scale * squash;
    const float y = cy + breathe;

    dl->AddEllipseFilled(ImVec2(cx, y + half * 0.94f), ImVec2(half * 0.55f, half * 0.12f),
                         IM_COL32(0, 0, 0, 55), 0.0f, 24);

    const float c = cosf(sway), s = sinf(sway);
    auto rotate = [&](float dx, float dy) {
        return ImVec2(cx + dx * c - dy * s, y + dx * s + dy * c);
    };
    dl->AddImageQuad(ImTextureRef((ImTextureID)(intptr_t)g_customTex),
                     rotate(-half, -half), rotate(half, -half),
                     rotate(half, half), rotate(-half, half),
                     ImVec2(0.0f, 0.0f), ImVec2(1.0f, 0.0f),
                     ImVec2(1.0f, 1.0f), ImVec2(0.0f, 1.0f),
                     IM_COL32(255, 255, 255, 255));
}


void PageHome(ImDrawList* dl, float w);
void PageDraw(ImDrawList* dl, float w);
void PageAim(ImDrawList* dl, float w);
void PageLoot(ImDrawList* dl, float w);
void PageSettings(ImDrawList* dl, float w, bool* running);
void PageDebug(ImDrawList* dl, float w);

void DrawPageContent(Page page, float width, bool* running) {
    switch (page) {
        case kHome: PageHome(ImGui::GetWindowDrawList(), width); break;
        case kDraw: PageDraw(ImGui::GetWindowDrawList(), width); break;
        case kAim: PageAim(ImGui::GetWindowDrawList(), width); break;
        case kLoot: PageLoot(ImGui::GetWindowDrawList(), width); break;
        case kDebug: PageDebug(ImGui::GetWindowDrawList(), width); break;
        case kSet: PageSettings(ImGui::GetWindowDrawList(), width, running); break;
        default: break;
    }
}

// ---------------- 行基元（去阴影） ----------------
void RowBg(ImDrawList* dl, const ImVec2& p, float w, float h, float alpha = 1.0f) {
    const ImVec2 q(p.x + w, p.y + h);
    dl->AddRectFilled(p, q, Alpha(T.card, alpha), S(12.0f));
    dl->PushClipRect(p, ImVec2(q.x, p.y + h * 0.5f), true);
    dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, (int)(46 * alpha)), S(12.0f));
    dl->PopClipRect();
    dl->AddRect(p, q, Alpha(T.line, 0.45f * alpha), S(12.0f), 0, S(1.0f));
    dl->AddRect(ImVec2(p.x + 1.0f, p.y + 1.0f), ImVec2(q.x - 1.0f, q.y - 1.0f),
                IM_COL32(255, 255, 255, (int)(90 * alpha)), S(11.0f), 0, S(1.0f));
}

void SectionLabel(ImDrawList* dl, const char* title, const char* right = nullptr) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::Dummy(ImVec2(avail.x, S(10.0f)));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddCircleFilled(ImVec2(p.x + S(5.0f), p.y + S(9.0f)), S(3.5f), T.ink2, 12);
    Text(dl, p.x + S(16.0f), p.y, S(15.0f), T.ink2, title);
    if (right != nullptr && right[0] != '\0') {
        const float rw = TextW(right, S(13.0f));
        Text(dl, p.x + avail.x - rw, p.y + S(2.0f), S(13.0f), T.ink2, right);
    }
    ImGui::Dummy(ImVec2(avail.x, S(26.0f)));
}

bool ToggleRow(ImDrawList* dl, const char* label, bool& value, float h) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = avail.x;
    ImGui::Dummy(ImVec2(w, h + S(2.0f)));

    const ImGuiID id = ImGui::GetID(label);
    RowBg(dl, p, w, h);

    const float labelSize = S(18.0f);
    Text(dl, p.x + S(16.0f), p.y + (h - labelSize) * 0.5f, labelSize, T.ink, label);

    const float trackW = S(48.0f);
    const float trackH = S(26.0f);
    const float tx = p.x + w - trackW - S(16.0f);
    const float ty = p.y + (h - trackH) * 0.5f;
    const float on = Anim(id, value, 16.0f);
    dl->AddRectFilled(ImVec2(tx, ty), ImVec2(tx + trackW, ty + trackH),
                      Lerp(IM_COL32(232, 234, 240, 255), IM_COL32(255, 255, 255, 255), on),
                      trackH * 0.5f);
    dl->AddRect(ImVec2(tx, ty), ImVec2(tx + trackW, ty + trackH),
                IM_COL32(255, 255, 255, 230), trackH * 0.5f, 0, S(1.0f));
    const float knob = trackH - S(4.0f);
    const float kx = tx + S(2.0f) + (trackW - knob - S(4.0f)) * on;
    dl->AddCircleFilled(ImVec2(kx + knob * 0.5f, ty + trackH * 0.5f), knob * 0.5f,
                        Lerp(IM_COL32(255, 255, 255, 255), T.ink, on), 20);

    if (HitClick(p, ImVec2(p.x + w, p.y + h))) {
        value = !value;
        return true;
    }
    return false;
}

bool SliderRow(ImDrawList* dl, const char* label, int& value, int lo, int hi,
               const char* suffix, float h) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = avail.x;
    ImGui::Dummy(ImVec2(w, h + S(2.0f)));
    RowBg(dl, p, w, h);

    const float labelSize = S(18.0f);
    Text(dl, p.x + S(16.0f), p.y + S(10.0f), labelSize, T.ink, label);

    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%d%s", value, suffix != nullptr ? suffix : "");
    const float valueW = TextW(buffer, labelSize);
    Text(dl, p.x + w - valueW - S(16.0f), p.y + S(10.0f), labelSize, T.ink2, buffer);

    const float railL = p.x + S(16.0f);
    const float railR = p.x + w - S(16.0f);
    const float railY = p.y + h - S(24.0f);
    const float railH = S(6.0f);

    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y));
    ImGui::InvisibleButton(label, ImVec2(w, h));
    const bool active = ImGui::IsItemActive();
    bool changed = false;
    if (active) {
        const float t = std::clamp((ImGui::GetMousePos().x - railL) / (railR - railL), 0.0f,
                                   1.0f);
        const int next = lo + (int)lroundf(t * (float)(hi - lo));
        if (next != value) {
            value = next;
            changed = true;
        }
    }

    const float t = std::clamp((float)(value - lo) / (float)(hi - lo), 0.0f, 1.0f);
    const float fx = railL + t * (railR - railL);
    dl->AddRectFilled(ImVec2(railL, railY), ImVec2(railR, railY + railH),
                      IM_COL32(210, 214, 224, 255), railH * 0.5f);
    if (fx > railL + 1.0f) {
        dl->AddRectFilled(ImVec2(railL, railY), ImVec2(fx, railY + railH),
                          IM_COL32(255, 255, 255, 245), railH * 0.5f);
    }
    const float thumbR = active ? S(11.0f) : S(9.0f);
    dl->AddCircleFilled(ImVec2(fx, railY + railH * 0.5f), thumbR + S(1.0f),
                        IM_COL32(0, 0, 0, 40), 24);
    dl->AddCircleFilled(ImVec2(fx, railY + railH * 0.5f), thumbR,
                        IM_COL32(255, 255, 255, 255), 24);
    return changed;
}

// 去阴影版按钮
bool ButtonRow(ImDrawList* dl, const char* id, const char* label, ImU32 accent, float h) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = avail.x;
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    const bool held = ImGui::IsItemActive();
    const bool clicked = ImGui::IsItemDeactivated() && ImGui::IsItemHovered();
    ImGui::Dummy(ImVec2(w, S(12.0f)));

    const float lift = held ? S(1.5f) : (hovered ? -S(1.5f) : 0.0f);
    const ImVec2 p(p0.x, p0.y + lift);
    const ImVec2 q(p.x + w, p.y + h);
    const float radius = h * 0.5f;

    const int baseAlpha = held ? 150 : (hovered ? 210 : 180);
    dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, baseAlpha), radius);

    dl->PushClipRect(p, ImVec2(q.x, p.y + h * 0.55f), true);
    dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, 66), radius);
    dl->PopClipRect();

    dl->AddRect(p, q, IM_COL32(255, 255, 255, 235), radius, 0, S(1.6f));
    dl->AddRect(ImVec2(p.x + 1.2f, p.y + 1.2f), ImVec2(q.x - 1.2f, q.y - 1.2f),
                IM_COL32(255, 255, 255, 130), radius - 1.2f, 0, S(1.0f));

    const ImU32 textColor = T.ink;
    if (accent != 0) {
        dl->AddRect(ImVec2(p.x + 1.4f, p.y + 1.4f), ImVec2(q.x - 1.4f, q.y - 1.4f),
                    Alpha(T.ink2, 0.55f), radius - 1.4f, 0, S(1.4f));
    }

    const float size = S(19.0f);
    const float textW = TextW(label, size);
    Text(dl, p.x + (w - textW) * 0.5f, p.y + (h - size) * 0.5f, size, textColor, label);
    return clicked;
}

void InfoRow(ImDrawList* dl, const char* label, const char* value, ImU32 valueColor,
             float h) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(avail.x, h + S(2.0f)));
    RowBg(dl, p, avail.x, h);
    const float size = S(18.0f);
    Text(dl, p.x + S(16.0f), p.y + (h - size) * 0.5f, size, T.ink, label);
    const float valueW = TextW(value, size);
    Text(dl, p.x + avail.x - valueW - S(16.0f), p.y + (h - size) * 0.5f, size, valueColor,
         value);
}

// ---------------- 外框（去阴影） ----------------
void DrawFrame(ImDrawList* dl, const ImVec2& pos, const ImVec2& size) {
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), T.winBg, S(28.0f));

    const float sheenSpan[4] = {0.62f, 0.44f, 0.28f, 0.13f};
    const float sheenGain[4] = {0.14f, 0.13f, 0.12f, 0.11f};
    for (int i = 0; i < 4; ++i) {
        const float h = size.y * sheenSpan[i];
        dl->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + h), true);
        dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y),
                          IM_COL32(255, 255, 255, (int)(sheenGain[i] * 255.0f)), S(28.0f));
        dl->PopClipRect();
    }

    dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), T.winBorder, S(28.0f), 0,
                S(1.6f));
    dl->AddRect(ImVec2(pos.x + S(2.0f), pos.y + S(2.0f)),
                ImVec2(pos.x + size.x - S(2.0f), pos.y + size.y - S(2.0f)), T.innerEdge,
                S(26.0f), 0, S(1.2f));
}

// ---------------- 侧栏 ----------------
constexpr int kNavCount = 6;
float g_navY[kNavCount] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
float g_navTopY = 0.0f;
float g_navX = 0.0f;
float g_navW = 0.0f;

void NavItem(ImDrawList* dl, const char* label, Page page, float x, float& y, float w,
             float alpha = 1.0f) {
    const float h = S(42.0f);
    const ImVec2 p(x, g_navTopY + y);
    const bool selected = g_menu.page == page;

    dl->AddCircleFilled(ImVec2(p.x + S(22.0f), p.y + h * 0.5f), S(4.0f),
                        Alpha(selected ? T.ink : T.ink2, alpha), 14);
    const float textSize = S(17.0f);
    Text(dl, p.x + S(38.0f), p.y + h * 0.5f - textSize * 0.5f, textSize,
         Alpha(selected ? T.ink : Alpha(T.ink2, 1.0f), alpha), label);

    if ((int)page < kNavCount) g_navY[page] = y;

    if (HitClick(p, ImVec2(p.x + w, p.y + h))) {
        if (g_menu.page != page) {
            g_menu.prevPage = g_menu.page;
            g_menu.page = page;
            g_menu.pageT = 0.0f;
            g_menu.pageP = 0.0f;
            g_menu.liftFrom = g_menu.liftP;
            g_menu.liftT = 0.0f;
            g_menu.slide = 0.0f;
        }
    }
    y += h + S(4.0f);
}

float NavLiftY() {
    const float lp = std::clamp(g_menu.liftP, 0.0f, (float)(kNavCount - 1));
    const int i0 = std::min((int)floorf(lp), kNavCount - 1);
    const int i1 = std::min(i0 + 1, kNavCount - 1);
    const float t = lp - (float)i0;
    return g_navY[i0] + (g_navY[i1] - g_navY[i0]) * t;
}

// 去阴影版高亮块
void NavLift(ImDrawList* dl, float alpha) {
    const float h = S(42.0f);
    const float y = g_navTopY + NavLiftY();
    const ImVec2 p(g_navX, y);
    const ImVec2 q(p.x + g_navW, p.y + h);
    const float radius = S(11.0f);

    dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, (int)(216 * alpha)), radius);
    dl->PushClipRect(p, ImVec2(q.x, p.y + h * 0.56f), true);
    dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, (int)(70 * alpha)), radius);
    dl->PopClipRect();
    dl->AddRect(p, q, IM_COL32(255, 255, 255, (int)(210 * alpha)), radius, 0, S(1.2f));
    dl->AddRect(ImVec2(p.x + 1.2f, p.y + 1.2f), ImVec2(q.x - 1.2f, q.y - 1.2f),
                Alpha(T.ink2, 0.6f * alpha), radius - 1.2f, 0, S(1.4f));
}

void NavGroup(ImDrawList* dl, const char* title, float x, float& y, float topY) {
    y += S(10.0f);
    Text(dl, x + S(8.0f), topY + y, S(13.0f), Alpha(T.ink2, 0.8f), title);
    y += S(22.0f);
}

// ---------------- 页面 ----------------
struct SwitchDef {
    const char* label;
    bool Config::*field;
};

void PageHome(ImDrawList* dl, float w) {
    SectionLabel(dl, "运行状态");

    char buffer[64];
    InfoRow(dl, "驱动", DriverReady ? "在线" : "离线", DriverReady ? T.ink : T.ink2, S(46.0f));
    if (Initialized && dr != nullptr) {
        std::snprintf(buffer, sizeof(buffer), "PID %d", dr->Pid());
    } else {
        std::snprintf(buffer, sizeof(buffer), "未附加");
    }
    InfoRow(dl, "游戏进程", buffer, Initialized ? T.ink : T.ink2, S(46.0f));
    std::snprintf(buffer, sizeof(buffer), "%d 人", VisiblePlayers);
    InfoRow(dl, "视野内玩家", buffer, T.ink, S(46.0f));
    std::snprintf(buffer, sizeof(buffer), "%d 件", VisibleLoots);
    InfoRow(dl, "视野内物资", buffer, T.ink, S(46.0f));
    std::snprintf(buffer, sizeof(buffer), "%.1f FPS", ImGui::GetIO().Framerate);
    InfoRow(dl, "渲染帧率", buffer, T.ink2, S(42.0f));

    if (!Initialized) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        Text(dl, p.x + S(4.0f), p.y, S(13.0f), T.ink2, StatusText);
        ImGui::Dummy(ImVec2(w, S(22.0f)));
    }

    SectionLabel(dl, "调试信息");
    char line[160];
    const ImVec2 base = ImGui::GetCursorScreenPos();
    std::snprintf(line, sizeof(line), "世界 0x%llx  ·  关卡 0x%llx  ·  Actor %d",
                  (unsigned long long)Uworld, (unsigned long long)Uleve, Count);
    Text(dl, base.x + S(4.0f), base.y, S(13.0f), T.ink2, line);
    ImGui::Dummy(ImVec2(w, S(22.0f)));

    const ImVec2 base2 = ImGui::GetCursorScreenPos();
    std::snprintf(line, sizeof(line), "相机 %.0f, %.0f, %.0f  ·  FOV %.1f  ·  %s",
                  CameraLocation.x, CameraLocation.y, CameraLocation.z, CameraFov,
                  Camera::IsReady() ? "就绪" : "未就绪");
    Text(dl, base2.x + S(4.0f), base2.y, S(13.0f), T.ink2, line);
    ImGui::Dummy(ImVec2(w, S(22.0f)));

    const ImVec2 base3 = ImGui::GetCursorScreenPos();
    std::snprintf(line, sizeof(line), "根组件 0x%lx  ·  坐标 0x%lx",
                  (unsigned long)Offset::RootComponent,
                  (unsigned long)Offset::RelativeLocation);
    Text(dl, base3.x + S(4.0f), base3.y, S(13.0f), T.ink2, line);
    ImGui::Dummy(ImVec2(w, S(22.0f)));
}

void TwoColumnSwitch(ImDrawList* dl, const char* leftId, const char* leftLabel, bool& left,
                     const char* rightId, const char* rightLabel, bool* right, float width) {
    const float gap = S(6.0f);
    const float cell = (width - gap) * 0.5f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = S(46.0f);
    ImGui::Dummy(ImVec2(width, h + S(2.0f)));

    auto drawCell = [&](float offset, const char* id, const char* label, bool& value) {
        const ImVec2 q(p.x + offset, p.y);
        RowBg(dl, q, cell, h);
        Text(dl, q.x + S(14.0f), q.y + (h - S(16.0f)) * 0.5f, S(16.0f), T.ink, label);
        const float trackW = S(40.0f);
        const float trackH = S(22.0f);
        const float tx = q.x + cell - trackW - S(12.0f);
        const float ty = q.y + (h - trackH) * 0.5f;
        const ImGuiID key = ImGui::GetID(id);
        const float on = Anim(key, value, 16.0f);
        dl->AddRectFilled(ImVec2(tx, ty), ImVec2(tx + trackW, ty + trackH),
                          Lerp(IM_COL32(232, 234, 240, 255), IM_COL32(255, 255, 255, 255), on),
                          trackH * 0.5f);
        dl->AddRect(ImVec2(tx, ty), ImVec2(tx + trackW, ty + trackH),
                    IM_COL32(255, 255, 255, 225), trackH * 0.5f, 0, S(1.0f));
        const float knob = trackH - S(4.0f);
        const float kx = tx + S(2.0f) + (trackW - knob - S(4.0f)) * on;
        dl->AddCircleFilled(ImVec2(kx + knob * 0.5f, ty + trackH * 0.5f), knob * 0.5f,
                            Lerp(IM_COL32(255, 255, 255, 255), T.ink, on), 18);
        if (HitClick(q, ImVec2(q.x + cell, q.y + h))) {
            value = !value;
        }
    };

    drawCell(0.0f, leftId, leftLabel, left);
    if (right != nullptr) drawCell(cell + gap, rightId, rightLabel, *right);
}

bool DrawSubTab(ImDrawList* dl, float w) {
    const float gap = S(8.0f);
    const float boxH = S(46.0f);
    const float boxW = (w - gap) * 0.5f;

    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, boxH + S(14.0f)));

    const char* labels[2] = {"绘制", "设置"};
    bool changed = false;

    for (int i = 0; i < 2; ++i) {
        const ImVec2 q(p.x + (boxW + gap) * (float)i, p.y);
        const ImVec2 qe(q.x + boxW, q.y + boxH);
        const bool selected = g_menu.drawTab == i;

        dl->AddRectFilled(q, qe,
                          IM_COL32(255, 255, 255, selected ? 218 : 120), S(11.0f));
        if (selected) {
            dl->PushClipRect(q, ImVec2(qe.x, q.y + boxH * 0.55f), true);
            dl->AddRectFilled(q, qe, IM_COL32(255, 255, 255, 62), S(11.0f));
            dl->PopClipRect();
        }
        dl->AddRect(q, qe, IM_COL32(255, 255, 255, selected ? 228 : 150), S(11.0f), 0,
                    selected ? S(1.3f) : S(1.0f));

        const float size = S(17.0f);
        const float tw = TextW(labels[i], size);
        Text(dl, q.x + (boxW - tw) * 0.5f, q.y + (boxH - size) * 0.5f, size,
             selected ? T.ink : T.ink2, labels[i]);

        if (HitClick(q, ImVec2(qe.x, qe.y))) {
            if (g_menu.drawTab != i) {
                g_menu.drawTab = i;
                g_menu.drawTabP = 0.0f;
                changed = true;
            }
        }
    }
    return changed;
}

void DrawTabItems(ImDrawList* dl, float w) {
    Config& settings = ConfigManager::Current;
    SectionLabel(dl, "绘制项目", "点整行切换");

    const SwitchDef items[] = {
        {"真人盒子", &Config::Box},      {"人机盒子", &Config::BotBox},
        {"射线", &Config::Snapline},     {"骨骼", &Config::Skeleton},
        {"血条", &Config::HealthBar},    {"距离", &Config::Distance},
        {"名字", &Config::Name},         {"干员", &Config::Operator},
        {"手持", &Config::Weapon},       {"头/甲", &Config::Armor},
        {"人数", &Config::PlayerCount},  {"忽略人机", &Config::IgnoreAI},
    };
    const int itemCount = (int)(sizeof(items) / sizeof(items[0]));
    for (int i = 0; i < itemCount; i += 2) {
        char leftId[32], rightId[32];
        std::snprintf(leftId, sizeof(leftId), "##sw%d", i);
        bool& a = settings.*(items[i].field);
        if (i + 1 < itemCount) {
            std::snprintf(rightId, sizeof(rightId), "##sw%d", i + 1);
            bool& b = settings.*(items[i + 1].field);
            TwoColumnSwitch(dl, leftId, items[i].label, a, rightId, items[i + 1].label, &b, w);
        } else {
            TwoColumnSwitch(dl, leftId, items[i].label, a, nullptr, nullptr, nullptr, w);
        }
    }

    SectionLabel(dl, "骨骼来源");
    const float gap = S(6.0f);
    const float half = (w - gap) * 0.5f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float bh = S(46.0f);
    ImGui::Dummy(ImVec2(w, bh + S(10.0f)));

    auto drawMode = [&](float offset, const char* label, bool selected, int source) {
        const ImVec2 q(p.x + offset, p.y);
        const ImVec2 qe(q.x + half, q.y + bh);
        dl->AddRectFilled(q, qe, IM_COL32(255, 255, 255, selected ? 210 : 165), S(11.0f));
        dl->PushClipRect(q, ImVec2(qe.x, q.y + bh * 0.55f), true);
        dl->AddRectFilled(q, qe, IM_COL32(255, 255, 255, 58), S(11.0f));
        dl->PopClipRect();
        dl->AddRect(q, qe, IM_COL32(255, 255, 255, 225), S(11.0f), 0, S(1.3f));
        if (selected) {
            dl->AddRect(ImVec2(q.x + 1.2f, q.y + 1.2f), ImVec2(qe.x - 1.2f, qe.y - 1.2f),
                        Alpha(T.ink2, 0.7f), S(10.0f), 0, S(1.5f));
        }
        const float size = S(16.0f);
        const float tw = TextW(label, size);
        Text(dl, q.x + (half - tw) * 0.5f, q.y + (bh - size) * 0.5f, size, T.ink, label);
        if (HitClick(q, ImVec2(q.x + half, q.y + bh))) {
            settings.BoneSource = source;
        }
    };
    drawMode(0.0f, "几何推导", settings.BoneSource == 0, 0);
    drawMode(half + gap, "手动索引", settings.BoneSource == 1, 1);

    ToggleRow(dl, "骨骼索引标注（校准用）", settings.BoneIndexes, S(46.0f));
}

void DrawTabSettings(ImDrawList* dl, float w) {
    Config& settings = ConfigManager::Current;

    SectionLabel(dl, "摆放", "在左侧预览窗里拖动文字");
    InfoRow(dl, "预览窗", g_previewVisible ? "已打开" : "已关闭",
            g_previewVisible ? T.ink : T.ink2, S(46.0f));
    if (ButtonRow(dl, "##togglePreview", g_previewVisible ? "关闭预览" : "打开预览",
                  IM_COL32(255, 255, 255, 255), S(46.0f))) {
        g_previewVisible = !g_previewVisible;
    }

    if (ButtonRow(dl, "##resetLayout", "文字位置恢复默认",
                  IM_COL32(255, 255, 255, 255), S(46.0f))) {
        ESP::ResetLayoutDefaults();
    }

    SectionLabel(dl, "绘制范围", "超过距离不绘制");
    if (SliderRow(dl, "最远距离", settings.MaxDrawDistance, 50, 1000, " m", S(70.0f))) {
        if (settings.MaxDrawDistance < 50) settings.MaxDrawDistance = 50;
        if (settings.MaxDrawDistance > 1000) settings.MaxDrawDistance = 1000;
    }

    SectionLabel(dl, "血条", "位置可选");
    {
        const float gap = S(8.0f);
        const float half = (w - gap) * 0.5f;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float bh = S(44.0f);
        ImGui::Dummy(ImVec2(w, bh + S(10.0f)));

        const char* labels[2] = {"方框上方", "方框侧面"};
        for (int i = 0; i < 2; ++i) {
            const ImVec2 q(p.x + (half + gap) * (float)i, p.y);
            const ImVec2 qe(q.x + half, q.y + bh);
            const bool sel = (settings.HealthBarPos == i);
            dl->AddRectFilled(q, qe, IM_COL32(255, 255, 255, sel ? 210 : 165),
                              S(10.0f));
            dl->AddRect(q, qe, IM_COL32(255, 255, 255, 225), S(10.0f), 0, S(1.2f));
            const float tw = TextW(labels[i], S(15.0f));
            Text(dl, q.x + (half - tw) * 0.5f, q.y + (bh - S(15.0f)) * 0.5f,
                 S(15.0f), T.ink, labels[i]);
            ImGui::SetCursorScreenPos(q);
            char id[32];
            std::snprintf(id, sizeof(id), "##barPos%d", i);
            ImGui::InvisibleButton(id, ImVec2(half, bh));
            if (ImGui::IsItemDeactivated() && ImGui::IsItemHovered()) {
                settings.HealthBarPos = i;
                ConfigManager::Save();
            }
        }
    }

    SectionLabel(dl, "线条", "方框 / 骨骼 / 射线");
    SliderRow(dl, "总线宽", settings.LineWidthPercent, 50, 400, "%", S(70.0f));
    SliderRow(dl, "骨骼线宽", settings.BoneLineWidthPercent, 30, 500, "%", S(70.0f));
    SliderRow(dl, "方框线宽", settings.BoxLineWidthPercent, 30, 500, "%", S(70.0f));

    SectionLabel(dl, "文字", "名字 / 干员 / 距离");
    SliderRow(dl, "字体大小", settings.FontSizePercent, 60, 200, "%", S(70.0f));
    SliderRow(dl, "字体粗细", settings.FontWeightPercent, 50, 300, "%", S(70.0f));
    SliderRow(dl, "字体模糊", settings.FontBlur, 0, 8, "", S(70.0f));
    SliderRow(dl, "文字透明度", settings.TextAlpha, 0, 255, "", S(70.0f));

    if (ButtonRow(dl, "##resetLook", "恢复默认外观", IM_COL32(255, 255, 255, 255),
                  S(46.0f))) {
        ESP::ResetAppearanceDefaults();
        g_saveFlash = 1.0f;
    }
    if (ButtonRow(dl, "##saveLook", "保存配置", IM_COL32(255, 255, 255, 255),
                  S(46.0f))) {
        ConfigManager::Save();
        g_saveFlash = 1.0f;
    }
}

void PageDraw(ImDrawList* dl, float w) {
    DrawSubTab(dl, w);
    if (g_menu.drawTab == 1) {
        DrawTabSettings(dl, w);
    } else {
        DrawTabItems(dl, w);
    }
}

void PageAim(ImDrawList* dl, float w) {
    AimBridge::Settings &s = AimBridge::Current;
    const AimBridge::Status &st = AimBridge::LastStatus;

    SectionLabel(dl, "自瞄", "圈内目标才锁");

    ToggleRow(dl, "启用自瞄", s.Master, S(50.0f));
    ToggleRow(dl, "忽略人机", s.IgnoreAI, S(46.0f));
    ToggleRow(dl, "忽略倒地", s.IgnoreDowned, S(46.0f));

    SectionLabel(dl, "瞄准部位");
    {
        const char* names[4] = {"智能", "头部", "胸部", "骨盆"};
        const float gap = S(6.0f);
        const float cell = (w - gap * 3.0f) * 0.25f;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float bh = S(44.0f);
        ImGui::Dummy(ImVec2(w, bh + S(10.0f)));
        for (int i = 0; i < 4; ++i) {
            const ImVec2 q(p.x + (cell + gap) * (float)i, p.y);
            const ImVec2 qe(q.x + cell, q.y + bh);
            const bool sel = (s.AimPart == i);
            dl->AddRectFilled(q, qe, IM_COL32(255, 255, 255, sel ? 210 : 165),
                              S(10.0f));
            dl->AddRect(q, qe, IM_COL32(255, 255, 255, 225), S(10.0f), 0, S(1.2f));
            const float tw = TextW(names[i], S(15.0f));
            Text(dl, q.x + (cell - tw) * 0.5f, q.y + (bh - S(15.0f)) * 0.5f,
                 S(15.0f), T.ink, names[i]);

            // 用 InvisibleButton 而不是 HitClick:
            // 内容区是可滚动的子窗口, 手算坐标 + IsMouseClicked 不认裁剪区,
            // 滚动后要么点不到, 要么点到隔壁。交给 ImGui 自己的命中测试。
            ImGui::SetCursorScreenPos(q);
            char id[32];
            std::snprintf(id, sizeof(id), "##aimPart%d", i);
            ImGui::InvisibleButton(id, ImVec2(cell, bh));
            if (ImGui::IsItemDeactivated() && ImGui::IsItemHovered()) {
                s.AimPart = i;
                ConfigManager::Save();
            }
        }
    }

    SectionLabel(dl, "范围");
    {
        int fovPx = static_cast<int>(s.FovRadiusPx);
        if (SliderRow(dl, "自瞄圈半径", fovPx, 60, 900, " px", S(90.0f))) {
            s.FovRadiusPx = static_cast<float>(fovPx);
        }
        int maxDist = static_cast<int>(s.AdsDistance);
        if (SliderRow(dl, "最远距离", maxDist, 10, 600, " m", S(90.0f))) {
            s.AdsDistance = static_cast<float>(maxDist);
        }
    }

    SectionLabel(dl, "手感");
    {
        int speed = static_cast<int>(s.AimSpeed);
        if (SliderRow(dl, "瞄准速度", speed, 30, 900, " dps", S(90.0f))) {
            s.AimSpeed = static_cast<float>(speed);
        }
        int pred = static_cast<int>(s.Prediction * 100.0f);
        if (SliderRow(dl, "预判强度", pred, 0, 150, "%", S(90.0f))) {
            s.Prediction = static_cast<float>(pred) / 100.0f;
        }
        int dz = static_cast<int>(s.Deadzone * 100.0f);
        if (SliderRow(dl, "死区", dz, 0, 300, " x0.01deg", S(90.0f))) {
            s.Deadzone = static_cast<float>(dz) / 100.0f;
        }
    }

    ToggleRow(dl, "伪人手", s.Humanize, S(46.0f));
    if (s.Humanize) {
        int hs = static_cast<int>(s.HumanizeStrength);
        if (SliderRow(dl, "伪人强度", hs, 0, 100, "%", S(90.0f))) {
            s.HumanizeStrength = static_cast<float>(hs);
        }
    }
    ToggleRow(dl, "压枪", s.Recoil, S(46.0f));

    SectionLabel(dl, "状态");
    {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%s", st.Engaged ? "锁定中" : st.State);
        InfoRow(dl, "状态", buf, st.Engaged ? T.ink : T.ink2, S(40.0f));
        std::snprintf(buf, sizeof(buf), "%d", st.Candidates);
        InfoRow(dl, "候选", buf, T.ink, S(36.0f));
        std::snprintf(buf, sizeof(buf), "%.1f m", st.DistM);
        InfoRow(dl, "距离", buf, T.ink, S(36.0f));
        std::snprintf(buf, sizeof(buf), "%.2f / %.2f", st.ErrYaw, st.ErrPitch);
        InfoRow(dl, "误差", buf, T.ink2, S(36.0f));
    }
}

void PageLoot(ImDrawList* dl, float w) {
    Config& settings = ConfigManager::Current;
    SectionLabel(dl, "物资透视");

    ToggleRow(dl, "启用物资透视", settings.Loot, S(48.0f));
    if (SliderRow(dl, "扫描范围", settings.LootRange, 5, 200, " m", S(70.0f))) {
        ESP::LootScanTimeMs = 0;
    }
    if (SliderRow(dl, "价格阈值", settings.LootMinPrice, 0, 2000000, "", S(70.0f))) {
        ESP::LootScanTimeMs = 0;
    }

    SectionLabel(dl, "显示字段");
    TwoColumnSwitch(dl, "##lf0", "名称", settings.LootShowName, "##lf1", "价格",
                    &settings.LootShowPrice, w);
    TwoColumnSwitch(dl, "##lf2", "距离", settings.LootShowDistance, "##lf3", "仅已知",
                    &settings.LootRequirePrice, w);

    SectionLabel(dl, "价格表");
    char info[256];
    std::snprintf(info, sizeof(info), "价格表 %d 条  ·  已扫描 %zu 条", ItemDB::LoadedCount,
                  ESP::LootItems.size());
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, S(44.0f) + S(2.0f)));
    RowBg(dl, p, w, S(44.0f));
    Text(dl, p.x + S(16.0f), p.y + (S(44.0f) - S(15.0f)) * 0.5f, S(15.0f), T.ink2, info);

    if (ButtonRow(dl, "##reload", "重新加载价格表", 0, S(46.0f))) {
        ItemDB::Load();
        ESP::LootScanTimeMs = 0;
    }
}

// ---------------- 调试页 ----------------
namespace {

struct DebugState {
    std::vector<UObject::ClassStat> classes;
    int totalObjects = 0;
    int scanLimit = 20000;
    uint64_t lastScanMs = 0;
    bool scanning = false;
    bool scanned = false;
    bool ok = false;
    char status[160] = "未扫描";
};

DebugState g_debug;

uint64_t DebugNowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void RunClassScan() {
    g_debug.classes.clear();
    g_debug.totalObjects = 0;
    g_debug.ok = false;
    g_debug.scanned = true;
    g_debug.lastScanMs = DebugNowMs();

    if (!Game::IsAttached() || dr == nullptr || libUE4 == 0) {
        std::snprintf(g_debug.status, sizeof(g_debug.status), "未附加，无法扫描");
        return;
    }

    const uintptr_t objectArray = static_cast<uintptr_t>(libUE4) + Offset::GUObjectArray;
    int total = 0;
    const bool ok = UObject::CollectClassStats(
        dr, objectArray, static_cast<uintptr_t>(libUE4), g_debug.classes,
        g_debug.scanLimit, total);
    g_debug.totalObjects = total;
    g_debug.ok = ok;

    if (ok) {
        std::snprintf(g_debug.status, sizeof(g_debug.status),
                      "已扫描 %d / 共 %d 个对象, 得到 %zu 个类",
                      total > g_debug.scanLimit ? g_debug.scanLimit : total,
                      total, g_debug.classes.size());
    } else {
        std::snprintf(g_debug.status, sizeof(g_debug.status),
                      "对象数组读取失败（GUObjectArray 偏移可能过期）");
    }
    __android_log_print(ANDROID_LOG_INFO, "DFM_DEBUG",
                        "class scan: ok=%d total=%d classes=%zu limit=%d", ok,
                        total, g_debug.classes.size(), g_debug.scanLimit);
}

void PairRow(ImDrawList* dl, float w, const char* label, const char* value, bool good) {
    const float h = S(40.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, h + S(2.0f)));
    RowBg(dl, p, w, h);
    const float size = S(15.0f);
    Text(dl, p.x + S(14.0f), p.y + (h - size) * 0.5f, size, T.ink, label);
    const float valueW = TextW(value, size);
    Text(dl, p.x + w - valueW - S(14.0f), p.y + (h - size) * 0.5f, size,
         good ? T.ink : T.ink2, value);
    dl->AddCircleFilled(ImVec2(p.x + S(6.0f), p.y + h * 0.5f), S(2.2f),
                        good ? T.ink : T.ink2, 10);
}

const char* ProbeStateText(Game::ProbeState state) {
    switch (state) {
        case Game::ProbeState::Idle: return "未开始";
        case Game::ProbeState::Searching: return "搜索中";
        case Game::ProbeState::Verifying: return "校验中";
        case Game::ProbeState::Ready: return "已就绪";
        case Game::ProbeState::GaveUp: return "已放弃";
    }
    return "未知";
}

}  // namespace

void PageDebug(ImDrawList* dl, float w) {
    SectionLabel(dl, "初始化握手");

    const Game::ProbeReport& probe = Game::Probe();

    char line[192];
    std::snprintf(line, sizeof(line), "%s  ·  第 %d / %d 次", ProbeStateText(probe.State),
                  probe.Attempt, probe.MaxAttempts > 0 ? probe.MaxAttempts : 0);
    PairRow(dl, w, "状态", line, probe.State == Game::ProbeState::Ready);

    const struct {
        const char* label;
        bool value;
    } steps[] = {
        {"内核驱动", probe.Driver},
        {"游戏进程", probe.Process},
        {"libUE4 模块", probe.Module},
        {"World", probe.World},
        {"PersistentLevel", probe.Level},
        {"Actors 数组", probe.Actors},
        {"GameState", probe.GameState},
        {"PlayerController", probe.Controller},
        {"自身 Pawn", probe.SelfPawn},
        {"自身坐标", probe.SelfLocation},
        {"相机", probe.Camera},
    };
    for (const auto& step : steps) {
        PairRow(dl, w, step.label, step.value ? "通过" : "未通过", step.value);
    }

    if (probe.FailReason[0] != '\0') {
        const float h = S(44.0f);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(w, h + S(2.0f)));
        RowBg(dl, p, w, h);
        Text(dl, p.x + S(14.0f), p.y + (h - S(15.0f)) * 0.5f, S(15.0f), T.ink,
             probe.FailReason);
    }

    if (ButtonRow(dl, "##reinit", "重新初始化", T.acc, S(48.0f))) {
        Game::RestartAutoInit();
    }

    SectionLabel(dl, "关键地址");

    auto addr = [&](const char* label, unsigned long long value) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "0x%llx", value);
        PairRow(dl, w, label, buf, value != 0);
    };

    addr("libUE4 基址", static_cast<unsigned long long>(libUE4));
    addr("GWorld", static_cast<unsigned long long>(Uworld));
    addr("PersistentLevel", static_cast<unsigned long long>(Uleve));
    addr("Actor 数组", static_cast<unsigned long long>(Arrayaddr));
    addr("PlayerController", static_cast<unsigned long long>(PlayerController));
    addr("CameraManager", static_cast<unsigned long long>(CameraManagerPtr));
    addr("GameState", static_cast<unsigned long long>(GameStatePtr));
    addr("PlayerArray", static_cast<unsigned long long>(PlayerArrayPtr));
    addr("自身 Pawn", static_cast<unsigned long long>(MySelf));

    char buf[128];
    std::snprintf(buf, sizeof(buf), "%d", Count);
    PairRow(dl, w, "Actor 数量", buf, Count > 0);
    std::snprintf(buf, sizeof(buf), "%d", PlayerCount);
    PairRow(dl, w, "玩家数量", buf, PlayerCount > 0);
    std::snprintf(buf, sizeof(buf), "%.1f m", probe.SelfToCamera * 0.01f);
    PairRow(dl, w, "自身↔相机距离", buf,
            probe.SelfToCamera > 0.0f && probe.SelfToCamera < 5000.0f);

    SectionLabel(dl, "相机");
    std::snprintf(buf, sizeof(buf), "%.1f, %.1f, %.1f", CameraLocation.x,
                  CameraLocation.y, CameraLocation.z);
    PairRow(dl, w, "位置", buf, !CameraLocation.IsZero());
    std::snprintf(buf, sizeof(buf), "P %.1f  Y %.1f  R %.1f", CameraRotation.x,
                  CameraRotation.y, CameraRotation.z);
    PairRow(dl, w, "朝向", buf, !CameraRotation.IsZero());
    std::snprintf(buf, sizeof(buf), "%.2f", CameraFov);
    PairRow(dl, w, "FOV", buf, CameraFov > 1.0f);

    SectionLabel(dl, "偏移（可自检项）");
    std::snprintf(buf, sizeof(buf), "0x%lx",
                  static_cast<unsigned long>(Offset::RootComponent));
    PairRow(dl, w, "RootComponent", buf, true);
    std::snprintf(buf, sizeof(buf), "0x%lx",
                  static_cast<unsigned long>(Offset::RelativeLocation));
    PairRow(dl, w, "RelativeLocation", buf, true);

    SectionLabel(dl, "类名枚举");
    std::snprintf(buf, sizeof(buf), "%d", g_debug.scanLimit);
    PairRow(dl, w, "单次扫描上限", buf, true);

    TwoColumnSwitch(dl, "##dbgscan", "扫描类名", g_debug.scanning, "##dbgnone",
                    "", nullptr, w);
    if (g_debug.scanning) {
        g_debug.scanning = false;
        RunClassScan();
    }

    const float infoH = S(44.0f);
    const ImVec2 infoP = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, infoH + S(2.0f)));
    RowBg(dl, infoP, w, infoH);
    Text(dl, infoP.x + S(14.0f), infoP.y + (infoH - S(15.0f)) * 0.5f, S(15.0f),
         T.ink2, g_debug.status);

    if (g_debug.scanned && !g_debug.classes.empty()) {
        const size_t showCount =
            std::min<size_t>(g_debug.classes.size(), static_cast<size_t>(200));
        for (size_t i = 0; i < showCount; ++i) {
            const UObject::ClassStat& stat = g_debug.classes[i];
            char countText[32];
            std::snprintf(countText, sizeof(countText), "x%d", stat.Count);
            const float h = S(34.0f);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(w, h));
            Text(dl, p.x + S(14.0f), p.y + (h - S(14.0f)) * 0.5f, S(14.0f), T.ink,
                 stat.Name.c_str());
            const float cw = TextW(countText, S(14.0f));
            Text(dl, p.x + w - cw - S(14.0f), p.y + (h - S(14.0f)) * 0.5f,
                 S(14.0f), T.ink2, countText);
            dl->AddLine(ImVec2(p.x + S(14.0f), p.y + h - S(1.0f)),
                        ImVec2(p.x + w - S(14.0f), p.y + h - S(1.0f)),
                        Alpha(T.line, 0.35f), S(1.0f));
        }
        if (g_debug.classes.size() > showCount) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(w, S(28.0f)));
            Text(dl, p.x + S(14.0f), p.y, S(13.0f), T.ink2,
                 "(还有更多，已截断显示)");
        }
    }
}

// ---- 扫描存储里的图片 ----
// overlay 是外部进程, 没有软键盘通道, 手打路径不现实。
// 改成自动扫几个常见目录, 列出图片让用户点选。
struct ImageEntry {
    char path[256];
    char name[64];
};

// 单调时钟, 只用来做节流判断
static uint64_t ImageNowMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)(ts.tv_nsec / 1000000);
}

static std::vector<ImageEntry> g_imageList;
static uint64_t g_imageScanMs = 0;
static bool g_imageListDirty = true;

static bool HasImageExt(const char *name) {
    const char *dot = std::strrchr(name, '.');
    if (dot == nullptr) return false;
    char ext[8] = {0};
    for (int i = 0; i < 7 && dot[i] != '\0'; ++i) {
        char ch = dot[i];
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
        ext[i] = ch;
    }
    return std::strcmp(ext, ".png") == 0 || std::strcmp(ext, ".jpg") == 0 ||
           std::strcmp(ext, ".jpeg") == 0 || std::strcmp(ext, ".bmp") == 0 ||
           std::strcmp(ext, ".tga") == 0 || std::strcmp(ext, ".webp") == 0;
}

static void ScanOneDir(const char *dir) {
    DIR *dp = opendir(dir);
    if (dp == nullptr) return;
    struct dirent *ent = nullptr;
    while ((ent = readdir(dp)) != nullptr) {
        if (ent->d_name[0] == '.') continue;
        if (!HasImageExt(ent->d_name)) continue;
        if (g_imageList.size() >= 60) break;   // 上限, 免得列表太长

        ImageEntry e;
        std::snprintf(e.path, sizeof(e.path), "%s/%s", dir, ent->d_name);
        std::snprintf(e.name, sizeof(e.name), "%s", ent->d_name);
        g_imageList.push_back(e);
    }
    closedir(dp);
}

// 每 3 秒最多重扫一次, 不值得每帧 stat 整个目录。
static void RefreshImageList() {
    const uint64_t now = ImageNowMs();
    if (!g_imageListDirty && now - g_imageScanMs < 3000) return;
    g_imageScanMs = now;
    g_imageListDirty = false;

    g_imageList.clear();
    // 按优先级扫, 用户放哪都能被找到
    ScanOneDir("/sdcard/Pictures");
    ScanOneDir("/sdcard/DCIM");
    ScanOneDir("/sdcard/Download");
    ScanOneDir("/sdcard");
    ScanOneDir("/storage/emulated/0/Pictures");
    ScanOneDir("/storage/emulated/0/DCIM");
    ScanOneDir("/storage/emulated/0/Download");
}


void PageSettings(ImDrawList* dl, float w, bool* running) {
    Config& settings = ConfigManager::Current;
    SectionLabel(dl, "渲染");
    if (ToggleRow(dl, "过录制（隐藏悬浮窗）", settings.HideFromCapture, S(48.0f))) {
        ConfigManager::Save();
    }
    SliderRow(dl, "界面帧率", settings.GuiFps, 30, 185, " FPS", S(70.0f));
    SliderRow(dl, "运动补偿", settings.MotionLeadMs, 0, 40, " ms", S(70.0f));

    // ---- 自定义图片 ----
    SectionLabel(dl, "侧栏图片", "留空则不显示");
    {
        RefreshImageList();

        EnsureCustomTexture();
        const bool hasPath = settings.CustomImagePath[0] != '\0';
        const bool loaded = g_customTex != nullptr;
        const char* status = !hasPath ? "未设置图片"
                             : (loaded ? "图片已加载" : "加载失败(路径或格式)");
        const ImU32 statusColor = !hasPath ? T.ink2 : (loaded ? T.acc : T.err);
        InfoRow(dl, "当前", status, statusColor, S(40.0f));

        if (hasPath) {
            const char* slash = std::strrchr(settings.CustomImagePath, '/');
            InfoRow(dl, "文件", slash != nullptr ? slash + 1 : settings.CustomImagePath,
                    T.ink2, S(38.0f));
        }

        if (ButtonRow(dl, "##refreshImg", "重新扫描图片", T.acc, S(44.0f))) {
            g_imageListDirty = true;
        }

        if (g_imageList.empty()) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(w, S(36.0f)));
            RowBg(dl, p, w, S(36.0f));
            Text(dl, p.x + S(14.0f), p.y + S(10.0f), S(12.0f), T.ink2,
                 "没找到图片，放到 相册/Pictures 或 下载/Download");
        } else {
            for (size_t i = 0; i < g_imageList.size(); ++i) {
                const ImageEntry& ent = g_imageList[i];
                const bool selected =
                    std::strcmp(ent.path, settings.CustomImagePath) == 0;

                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::Dummy(ImVec2(w, S(32.0f)));
                RowBg(dl, p, w, S(32.0f), selected ? 1.0f : 0.55f);
                if (selected) {
                    dl->AddRect(p, ImVec2(p.x + w, p.y + S(32.0f)),
                                Alpha(T.acc, 0.9f), S(8.0f), 0, S(1.4f));
                }
                Text(dl, p.x + S(12.0f), p.y + S(8.0f), S(12.0f),
                     selected ? T.acc : T.ink, ent.name);

                ImGui::SetCursorScreenPos(p);
                char btnId[32];
                std::snprintf(btnId, sizeof(btnId), "##imgpick%d", (int)i);
                ImGui::InvisibleButton(btnId, ImVec2(w, S(32.0f)));
                if (ImGui::IsItemDeactivated() && ImGui::IsItemHovered()) {
                    std::snprintf(settings.CustomImagePath,
                                  sizeof(settings.CustomImagePath), "%s", ent.path);
                    ResetCustomTexture();
                    ConfigManager::Save();
                }
            }
        }

        if (hasPath) {
            if (ButtonRow(dl, "##clearImg", "清除图片", T.err, S(44.0f))) {
                settings.CustomImagePath[0] = '\0';
                ResetCustomTexture();
                ConfigManager::Save();
            }
        }
    }

    SectionLabel(dl, "配置");
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(w, S(40.0f) + S(2.0f)));
    RowBg(dl, p, w, S(40.0f));
    Text(dl, p.x + S(16.0f), p.y + S(12.0f), S(14.0f), T.ink2,
         "配置写入 /data/dfm_config  ·  Paradise 内核接口");

    if (ButtonRow(dl, "##save", "保存设置", T.acc, S(50.0f))) {
        ConfigManager::Save();
    }
    if (ButtonRow(dl, "##exit", "退出程序", T.err, S(50.0f))) {
        if (running != nullptr) *running = false;
    }
}

}  // namespace

namespace GlassMenu {

void Init() {
    ApplyTheme(g_menu.style);
    g_ready = true;
}

void OnRenderContextChanged() {
    ResetCustomTexture();
    g_menu.placed = false;
}

void SetVisible(bool visible) {
    if (!visible) {
        if (g_menu.visible) g_menu.closing = true;
    } else if (!g_menu.visible) {
        if (g_menu.closing) {
            const float from = std::clamp(g_menu.appear, 0.02f, 0.985f);
            float lo = 0.0f, hi = 1.0f;
            for (int i = 0; i < 18; ++i) {
                const float mid = (lo + hi) * 0.5f;
                if (EaseOpen(mid) < from) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            g_menu.appearLinear = std::clamp((lo + hi) * 0.5f, 0.0f, 1.0f);
            g_menu.openDur = kToggleDuration;
        } else {
            g_menu.appear = 0.0f;
            g_menu.appearLinear = 0.0f;
            g_menu.openDur = kToggleDuration;
        }
        g_menu.slide = 1.0f;
        g_menu.pageP = 1.0f;
        g_menu.pageT = 1.0f;
        g_menu.liftP = (float)g_menu.page;
        g_menu.liftFrom = g_menu.liftP;
        g_menu.liftT = 1.0f;
        g_menu.closing = false;
        g_menu.visible = true;
    }
}

bool Visible() { return g_menu.visible; }

// ---------------- 启动提示窗 ----------------
namespace {
int g_hintDelayMs = 1000;
float g_hintAlpha = 0.0f;
float g_hintTarget = 1.0f;
uint64_t g_hintReadyMs = 0;
bool g_hintReadyLatched = false;
float g_hintPulse = 0.0f;

uint64_t HintNowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
}  // namespace

void SetHintDelayMs(int delayMs) {
    g_hintDelayMs = delayMs < 0 ? 0 : delayMs;
}

void DrawStartupHint(const StartupHint& hint) {
    if (!g_ready) return;
    if (ImGui::GetCurrentContext() == nullptr) return;

    ImGuiIO& io = ImGui::GetIO();
    const float screenW = io.DisplaySize.x;
    const float screenH = io.DisplaySize.y;
    if (screenW < 4.0f || screenH < 4.0f) return;

    const float dt = std::min(io.DeltaTime, 0.05f);
    const uint64_t now = HintNowMs();

    if ((hint.dataReady || hint.silent) && g_hintAlpha <= 0.001f &&
        g_hintReadyLatched &&
        now - g_hintReadyMs >= static_cast<uint64_t>(g_hintDelayMs)) {
        return;
    }

    if (hint.silent) {
        if (!g_hintReadyLatched) {
            g_hintReadyLatched = true;
            g_hintReadyMs = now;
        }
        g_hintTarget = 0.0f;
    } else if (!hint.dataReady) {
        g_hintReadyLatched = false;
        g_hintReadyMs = 0;
        g_hintTarget = 1.0f;
    } else {
        if (!g_hintReadyLatched) {
            g_hintReadyLatched = true;
            g_hintReadyMs = now;
        }
        const bool elapsed =
            now - g_hintReadyMs >= static_cast<uint64_t>(g_hintDelayMs);
        g_hintTarget = elapsed ? 0.0f : 1.0f;
    }

    const float step = dt / 0.18f;
    if (g_hintAlpha < g_hintTarget) {
        g_hintAlpha = std::min(g_hintTarget, g_hintAlpha + step);
    } else if (g_hintAlpha > g_hintTarget) {
        g_hintAlpha = std::max(g_hintTarget, g_hintAlpha - step);
    }
    if (g_hintAlpha <= 0.001f) return;

    g_hintPulse += dt;

    const float scale = std::clamp(std::min(screenW, screenH) / 1080.0f, 0.75f, 1.6f);
    auto P = [scale](float v) { return v * scale; };

    const float alpha = g_hintAlpha;
    auto A = [alpha](int a) { return (int)(a * alpha); };

    const char* title = (hint.stateText != nullptr && hint.stateText[0] != '\0')
                            ? hint.stateText
                            : "正在检测游戏";
    const char* detail = (hint.detailText != nullptr) ? hint.detailText : "";

    const float titleSize = P(20.0f);
    const float detailSize = P(13.0f);
    const float titleW = TextW(title, titleSize);
    const float detailW = TextW(detail, detailSize);

    const float padX = P(26.0f);
    const float padY = P(16.0f);
    const float lineGap = P(6.0f);
    const bool hasDetail = detail[0] != '\0';
    const float dotArea = P(20.0f);

    const float textW = std::max(titleW, hasDetail ? detailW : 0.0f);
    float width = padX * 2.0f + dotArea + textW;
    width = std::max(width, P(240.0f));
    width = std::min(width, screenW * 0.86f);

    const float height = padY * 2.0f + titleSize + (hasDetail ? lineGap + detailSize : 0.0f);
    const float radius = height * 0.5f;

    const float navBar = std::clamp(screenH * 0.045f, P(14.0f), P(36.0f));
    const float bottomLimit = screenH - navBar - P(30.0f);
    float cx = screenW * 0.5f;
    float cy = screenH * 0.68f;
    if (cy + height * 0.5f > bottomLimit) {
        cy = bottomLimit - height * 0.5f;
    }
    cy = std::max(cy, height * 0.5f + P(8.0f));

    const ImVec2 p(cx - width * 0.5f, cy - height * 0.5f);
    const ImVec2 q(p.x + width, p.y + height);

    ImDrawList* dl = ImGui::GetForegroundDrawList();

    // 去阴影：无外投影
    dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, A(214)), radius);
    dl->PushClipRect(p, ImVec2(q.x, p.y + height * 0.55f), true);
    dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, A(62)), radius);
    dl->PopClipRect();
    dl->AddRect(p, q, IM_COL32(255, 255, 255, A(232)), radius, 0, P(1.4f));

    const float dotR = P(4.5f);
    const float dotX = p.x + padX * 0.85f;
    const float dotY = cy;
    float pulse = 0.5f + 0.5f * sinf(g_hintPulse * 3.2f);
    if (hint.dataReady) pulse = 1.0f;
    dl->AddCircleFilled(ImVec2(dotX, dotY), dotR * (0.75f + 0.35f * pulse),
                        IM_COL32(24, 26, 32, A(200)), 16);
    dl->AddCircle(ImVec2(dotX, dotY), dotR * (1.2f + 0.9f * pulse),
                  IM_COL32(24, 26, 32, A((int)(60 * (1.0f - pulse)))), 20, P(1.2f));

    const float textX = dotX + dotR + P(12.0f);
    const float textBlockH = titleSize + (hasDetail ? lineGap + detailSize : 0.0f);
    float textY = cy - textBlockH * 0.5f;
    dl->AddText(ImGui::GetFont(), titleSize, ImVec2(textX, textY),
                IM_COL32(24, 26, 32, A(255)), title);
    if (hasDetail) {
        textY += titleSize + lineGap;
        dl->AddText(ImGui::GetFont(), detailSize, ImVec2(textX, textY),
                    IM_COL32(104, 112, 126, A(255)), detail);
    }
}

void Draw(bool* main_thread_flag) {
    if (!g_ready) return;
    if (ImGui::GetCurrentContext() == nullptr) return;
    ImGuiIO& io = ImGui::GetIO();
    const float screenW = io.DisplaySize.x;
    const float screenH = io.DisplaySize.y;
    if (screenW < 4.0f || screenH < 4.0f) return;

    g_scale = std::clamp(std::min(screenW, screenH) / 1080.0f, 0.75f, 1.6f);

    const float dt = std::min(io.DeltaTime, 0.05f);
    g_animTime += dt;

    if (!g_menu.visible && !g_menu.closing) return;

    if (g_menu.closing) {
        g_menu.appearLinear = std::max(0.0f, g_menu.appearLinear - dt / kToggleDuration);
        g_menu.appear = std::max(EaseOpen(g_menu.appearLinear), 0.02f);
        if (g_menu.appearLinear <= 0.0f) {
            g_menu.appear = 0.0f;
            g_menu.appearLinear = 0.0f;
            g_menu.visible = false;
            g_menu.closing = false;
            return;
        }
    } else if (g_menu.appearLinear < 1.0f) {
        g_menu.appearLinear = std::min(1.0f, g_menu.appearLinear + dt / g_menu.openDur);
        g_menu.appear = std::max(EaseOpen(g_menu.appearLinear), 0.02f);
    }
    if (g_menu.slide < 1.0f) {
        g_menu.slide = std::min(1.0f, g_menu.slide + dt / 0.28f);
    }
    if (g_menu.liftT < 1.0f) {
        g_menu.liftT = std::min(1.0f, g_menu.liftT + dt / kLiftDuration);
        const float e = EaseLift(g_menu.liftT);
        g_menu.liftP = g_menu.liftFrom + ((float)g_menu.page - g_menu.liftFrom) * e;
        if (g_menu.liftT >= 1.0f) g_menu.liftP = (float)g_menu.page;
    }
    if (g_menu.pageT < 1.0f) {
        g_menu.pageT = std::min(1.0f, g_menu.pageT + dt / kPageDuration);
        g_menu.pageP = EaseSlide(g_menu.pageT);
        if (g_menu.pageT >= 1.0f) g_menu.pageP = 1.0f;
    }
    ApplyTheme(g_menu.style);

    // 基准尺寸缩小到 860x620；仍按屏幕占比封顶。
    const float baseW = std::min(S(860.0f), screenW * 0.94f);
    const float baseH = std::min(S(620.0f), screenH * 0.92f);

    // 固定屏幕正中：每帧重算，不保留任何拖拽偏移。
    g_menu.x = (screenW - baseW) * 0.5f;
    g_menu.y = (screenH - baseH) * 0.5f;
    g_menu.placed = true;

    const float animScale = std::max(g_menu.appear, 0.02f);
    const float width = baseW * animScale;
    const float height = baseH * animScale;

    // 锚点固定中心：缩放时从中心向外撑开/收回，视觉上更稳。
    float winX = (screenW - width) * 0.5f;
    float winY = (screenH - height) * 0.5f;
    winX = std::clamp(winX, 0.0f, std::max(0.0f, screenW - width));
    winY = std::clamp(winY, 0.0f, std::max(0.0f, screenH - height));

    const float sideW = width * 0.24f;
    const float topH = S(78.0f);

    ImGui::SetNextWindowPos(ImVec2(winX, winY));
    ImGui::SetNextWindowSize(ImVec2(width, height));

    g_menuRectX = winX;
    g_menuRectY = winY;
    g_menuRectW = width;
    g_menuRectH = height;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (!ImGui::Begin("##dfm_menu", nullptr, flags)) {
        ImGui::End();
        ImGui::PopStyleVar(2);
        return;
    }

    const ImVec2 pos = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    DrawFrame(dl, pos, size);
    UpdatePetals(dt, size.x, size.y);
    DrawPetals(dl, pos, size);

    // ---- 顶栏 ----
    Text(dl, pos.x + S(22.0f), pos.y + S(20.0f), S(24.0f), T.ink, "三角洲行动");
    Text(dl, pos.x + S(24.0f), pos.y + S(52.0f), S(11.0f), T.ink2,
         "SAKURA KERNEL  ·  ANIME EDITION");

    const float btnH = S(34.0f);
    const float closeW = S(34.0f);
    const float saveW = S(80.0f);
    const float rightEdge = pos.x + size.x - S(22.0f);
    const float btnY = pos.y + S(24.0f);
    const float gap = S(8.0f);

    auto toolButton = [&](const char* id, const char* label, float bx, float bw,
                          bool selected) {
        const ImVec2 p(bx, btnY);
        ImGui::SetCursorScreenPos(p);
        ImGui::InvisibleButton(id, ImVec2(bw, btnH));
        const bool hovered = ImGui::IsItemHovered();
        const bool clicked = ImGui::IsItemDeactivated() && ImGui::IsItemHovered();
        const ImVec2 q(p.x + bw, p.y + btnH);
        const int alpha = hovered ? 215 : 185;
        dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, alpha), S(9.0f));
        dl->PushClipRect(p, ImVec2(q.x, p.y + btnH * 0.55f), true);
        dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, 60), S(9.0f));
        dl->PopClipRect();
        dl->AddRect(p, q, IM_COL32(255, 255, 255, 230), S(9.0f), 0, S(1.3f));
        if (selected) {
            dl->AddRect(ImVec2(p.x + 1.2f, p.y + 1.2f), ImVec2(q.x - 1.2f, q.y - 1.2f),
                        Alpha(T.ink2, 0.7f), S(8.0f), 0, S(1.4f));
        }
        const float tw = TextW(label, S(14.0f));
        Text(dl, p.x + (bw - tw) * 0.5f, p.y + (btnH - S(14.0f)) * 0.5f, S(14.0f),
             T.ink, label);
        return clicked;
    };

    const float closeX = rightEdge - closeW;
    const float saveX = closeX - gap - saveW;
    if (toolButton("##close", "×", closeX, closeW, false)) {
        g_menu.closing = true;
    }
    if (toolButton("##save", "保存", saveX, saveW, false)) {
        ConfigManager::Save();
    }

    // ---- 侧栏 ----
    const float sideX = pos.x + S(14.0f);
    const float navW = sideW - S(28.0f);
    dl->AddLine(ImVec2(pos.x + sideW, pos.y + S(22.0f)),
                ImVec2(pos.x + sideW, pos.y + size.y - S(22.0f)), T.line, S(1.2f));
    dl->AddLine(ImVec2(pos.x + sideW + S(22.0f), pos.y + topH),
                ImVec2(pos.x + size.x - S(22.0f), pos.y + topH), T.line, S(1.2f));

    float navY = S(76.0f);
    const float navTop = pos.y + topH;
    g_navTopY = pos.y;
    g_navX = sideX;
    g_navW = navW;
    NavGroup(dl, "主要", sideX, navY, navTop);
    NavItem(dl, "主页", kHome, sideX, navY, navW);
    NavItem(dl, "绘制", kDraw, sideX, navY, navW);
    NavItem(dl, "自瞄", kAim, sideX, navY, navW);
    NavItem(dl, "物资", kLoot, sideX, navY, navW);
    NavGroup(dl, "系统", sideX, navY, navTop);
    NavItem(dl, "调试", kDebug, sideX, navY, navW);
    NavItem(dl, "设置", kSet, sideX, navY, navW);
    NavLift(dl, 1.0f);

    const float chibiSquash = 1.0f + sinf(g_menu.appearLinear * 3.14159f) * 0.06f;
    DrawCustomImage(dl, pos.x + sideW * 0.5f, pos.y + size.y - S(150.0f), S(0.85f),
                    chibiSquash);

    const float footerY = pos.y + size.y - S(60.0f);
    dl->AddCircleFilled(ImVec2(sideX + S(20.0f), footerY + S(22.0f)), S(15.0f),
                        Alpha(T.field, 0.95f), 28);
    dl->AddCircleFilled(ImVec2(sideX + S(20.0f), footerY + S(18.0f)), S(5.0f),
                        DriverReady ? T.ink : T.ink2, 18);
    Text(dl, sideX + S(42.0f), footerY + S(10.0f), S(14.0f), T.ink,
         DriverReady ? "驱动在线" : "驱动离线");
    Text(dl, sideX + S(42.0f), footerY + S(28.0f), S(11.0f), T.ink2,
         (Initialized && dr != nullptr) ? "已附加游戏" : "等待附加");

    // ---- 内容区 ----
    const float contentX = pos.x + sideW + S(22.0f);
    const float contentY = pos.y + topH + S(16.0f);
    const float contentW = size.x - sideW - S(44.0f);
    const float contentH = size.y - topH - S(28.0f);

    ImGui::SetCursorScreenPos(ImVec2(contentX, contentY));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 0.0f);
    ImGui::BeginChild("##page", ImVec2(contentW, contentH), false,
                      ImGuiWindowFlags_NoBackground |
                          ImGuiWindowFlags_NoScrollbar |
                          ImGuiWindowFlags_NoScrollWithMouse);
    {
        static bool pageDragging = false;
        static float pageDragStartScroll = 0.0f;
        static ImVec2 pageDragStartMouse(0.0f, 0.0f);

        const ImGuiIO &io = ImGui::GetIO();
        const bool mouseInContent =
            io.MousePos.x >= contentX && io.MousePos.x <= contentX + contentW &&
            io.MousePos.y >= contentY && io.MousePos.y <= contentY + contentH;

        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && mouseInContent &&
            !ImGui::IsAnyItemHovered()) {
            pageDragging = true;
            pageDragStartScroll = ImGui::GetScrollY();
            pageDragStartMouse = io.MousePos;
        }
        if (pageDragging) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                const float dy = io.MousePos.y - pageDragStartMouse.y;
                ImGui::SetScrollY(pageDragStartScroll - dy);
            } else {
                pageDragging = false;
            }
        }

        const ImVec2 base = ImGui::GetCursorScreenPos();
        const ImVec2 contentMax(base.x + contentW, base.y + contentH);
        const float p = std::clamp(g_menu.pageP, 0.0f, 1.0f);
        const float shift = contentW * 0.34f;

        if (p < 0.999f) {
            const float splitX = base.x + shift * (1.0f - p);
            ImGui::PushClipRect(base, ImVec2(splitX, contentMax.y), true);
            ImGui::PushID(101);
            ImGui::SetCursorScreenPos(ImVec2(base.x - shift * p, base.y));
            DrawPageContent(g_menu.prevPage, contentW, main_thread_flag);
            ImGui::PopID();
            ImGui::PopClipRect();

            ImGui::PushClipRect(ImVec2(splitX, base.y), contentMax, true);
            ImGui::PushID(1);
            ImGui::SetCursorScreenPos(ImVec2(splitX, base.y));
            DrawPageContent(g_menu.page, contentW, main_thread_flag);
            ImGui::PopID();
            ImGui::PopClipRect();
        } else {
            ImGui::PushID(1);
            ImGui::SetCursorScreenPos(base);
            DrawPageContent(g_menu.page, contentW, main_thread_flag);
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);

    ImGui::End();
    ImGui::PopStyleVar(2);
}

#ifdef DFM_ANIM_PROBE
void ProbeAnim(AnimProbe* out) {
    if (out == nullptr) return;
    out->appear = g_menu.appear;
    out->appearLinear = g_menu.appearLinear;
    out->pageP = g_menu.pageP;
    out->liftY = NavLiftY();
    out->navY0 = g_navY[0];
    out->lift = g_menu.liftP;
}
#endif

bool OnDrawSettingsTab() {
    return g_menu.page == kDraw && g_menu.drawTab == 1 && g_menu.visible;
}

// ---- 摆放预览窗：固定位置，不可拖动 ----
bool DrawPreviewWindow(bool menuVisible, bool onSettingsTab) {
    if (!menuVisible || !onSettingsTab) return false;
    if (!g_previewVisible) return false;
    if (g_menuRectW <= 0.0f || g_menuRectH <= 0.0f) return false;

    Config& settings = ConfigManager::Current;

    const float pw = S(320.0f);
    const float ph = S(440.0f);

    // 固定：菜单左边、垂直居中对齐
    const float gap = S(16.0f);
    const float px = g_menuRectX - pw - gap;
    const float py = g_menuRectY + (g_menuRectH - ph) * 0.5f;

    const ImGuiIO& scr = ImGui::GetIO();
    const float fixedX = std::clamp(px, 0.0f, std::max(0.0f, scr.DisplaySize.x - pw));
    const float fixedY = std::clamp(py, 0.0f, std::max(0.0f, scr.DisplaySize.y - ph));

    ImGui::SetNextWindowPos(ImVec2(fixedX, fixedY));
    ImGui::SetNextWindowSize(ImVec2(pw, ph));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const ImGuiWindowFlags pf =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoFocusOnAppearing;

    if (!ImGui::Begin("##dfm_preview", nullptr, pf)) {
        ImGui::End();
        ImGui::PopStyleVar(2);
        return true;
    }

    const ImVec2 wpos = ImGui::GetWindowPos();
    const ImVec2 wsize = ImGui::GetWindowSize();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const ImVec2 p = wpos;
    const ImVec2 q(wpos.x + wsize.x, wpos.y + wsize.y);

    // 去阴影：底板直接画
    dl->AddRectFilled(p, q, IM_COL32(22, 26, 34, 240), S(16.0f));
    dl->AddRect(p, q, IM_COL32(255, 255, 255, 90), S(16.0f), 0, S(1.3f));
    dl->PushClipRect(p, ImVec2(q.x, p.y + wsize.y * 0.5f), true);
    dl->AddRectFilled(p, q, IM_COL32(255, 255, 255, 12), S(16.0f));
    dl->PopClipRect();

    Text(dl, p.x + S(14.0f), p.y + S(12.0f), S(15.0f), T.ink, "摆放预览");
    Text(dl, p.x + S(14.0f), p.y + S(30.0f), S(11.0f), T.ink2, "拖动文字调位置");

    const float titleH = S(44.0f);
    const ImVec2 canvasMin(p.x + S(12.0f), p.y + titleH + S(6.0f));
    const ImVec2 canvasMax(q.x - S(12.0f), q.y - S(12.0f));
    const float cw = canvasMax.x - canvasMin.x;
    const float ch = canvasMax.y - canvasMin.y;

    if (cw < S(60.0f) || ch < S(60.0f)) {
        ImGui::End();
        ImGui::PopStyleVar(2);
        return true;
    }

    dl->AddRectFilled(canvasMin, canvasMax, IM_COL32(14, 17, 23, 255), S(10.0f));
    for (float gy = canvasMin.y + S(16.0f); gy < canvasMax.y; gy += S(24.0f)) {
        dl->AddLine(ImVec2(canvasMin.x + S(3.0f), gy),
                    ImVec2(canvasMax.x - S(3.0f), gy), IM_COL32(255, 255, 255, 9));
    }

    const float boxW = cw * 0.36f;
    const float boxH = ch * 0.58f;
    const ImVec2 boxMin(canvasMin.x + (cw - boxW) * 0.5f, canvasMin.y + ch * 0.24f);
    const ImVec2 boxMax(boxMin.x + boxW, boxMin.y + boxH);

    float boxLw = 2.4f * ((float)settings.LineWidthPercent / 100.0f) *
                  ((float)settings.BoxLineWidthPercent / 100.0f);
    boxLw = std::clamp(boxLw, 1.0f, 6.0f);

    if (settings.Box) {
        dl->AddRect(boxMin, boxMax, IM_COL32(255, 64, 64, 255), 0, 0, boxLw);
    }
    if (settings.BotBox) {
        dl->AddRect(ImVec2(boxMax.x + S(12.0f), boxMin.y),
                    ImVec2(boxMax.x + S(12.0f) + boxW * 0.7f, boxMax.y),
                    IM_COL32(255, 255, 255, 255), 0, 0, boxLw);
    }

    if (settings.Skeleton) {
        float lw = 2.4f * ((float)settings.LineWidthPercent / 100.0f) *
                   ((float)settings.BoneLineWidthPercent / 100.0f);
        lw = std::clamp(lw, 1.0f, 6.0f);
        const ImU32 bc = IM_COL32(255, 64, 64, 255);
        const float cx = (boxMin.x + boxMax.x) * 0.5f;
        const float top = boxMin.y + boxH * 0.05f;
        const float headR = boxH * 0.072f;
        const ImVec2 head(cx, top + headR);
        const ImVec2 neck(cx, top + headR * 2.2f);
        const ImVec2 hip(cx, boxMin.y + boxH * 0.54f);
        dl->AddCircle(head, headR, bc, 0, lw);
        dl->AddLine(neck, hip, bc, lw);
        dl->AddLine(neck, ImVec2(cx - boxW * 0.30f, neck.y + headR * 0.4f), bc, lw);
        dl->AddLine(ImVec2(cx - boxW * 0.30f, neck.y + headR * 0.4f),
                    ImVec2(cx - boxW * 0.40f, neck.y + boxH * 0.32f), bc, lw);
        dl->AddLine(neck, ImVec2(cx + boxW * 0.30f, neck.y + headR * 0.4f), bc, lw);
        dl->AddLine(ImVec2(cx + boxW * 0.30f, neck.y + headR * 0.4f),
                    ImVec2(cx + boxW * 0.40f, neck.y + boxH * 0.32f), bc, lw);
        dl->AddLine(hip, ImVec2(cx - boxW * 0.16f, boxMax.y), bc, lw);
        dl->AddLine(hip, ImVec2(cx + boxW * 0.16f, boxMax.y), bc, lw);
    }

    if (settings.Snapline) {
        dl->AddLine(ImVec2((canvasMin.x + canvasMax.x) * 0.5f, canvasMin.y),
                    boxMin, IM_COL32(255, 64, 64, 255),
                    std::clamp(2.4f * ((float)settings.LineWidthPercent / 100.0f),
                               1.0f, 5.0f));
    }

    struct DragItem {
        const char* text;
        int* x;
        int* y;
        ImU32 color;
        bool enabled;
        bool isBar;
    };
    DragItem items[] = {
        {"玩家名字", &settings.NameX, &settings.NameY,
         IM_COL32(255, 64, 64, 255), settings.Name, false},
        {"红狼", &settings.HeroX, &settings.HeroY,
         IM_COL32(190, 150, 255, 255), settings.Operator, false},
        {"M4A1", &settings.WeaponX, &settings.WeaponY,
         IM_COL32(255, 200, 120, 255), settings.Weapon, false},
        {"头3 甲3", &settings.ArmorX, &settings.ArmorY,
         IM_COL32(130, 200, 255, 255), settings.Armor, false},
        {"42 m", &settings.DistanceX, &settings.DistanceY,
         IM_COL32(220, 220, 220, 255), settings.Distance, false},
        {"100/100", &settings.HealthX, &settings.HealthY,
         IM_COL32(255, 255, 255, 240), settings.HealthBar, true},
    };

    const ImGuiIO& io = ImGui::GetIO();
    const float textSize = S(17.0f);

    for (int i = 0; i < 6; ++i) {
        DragItem& it = items[i];
        if (!it.enabled) continue;

        const float ix = boxMin.x + boxW * ((float)*it.x / 100.0f);
        const float iy = boxMin.y + boxH * ((float)*it.y / 100.0f);

        ImVec2 hitMin, hitMax;
        if (it.isBar) {
            float left = ix;
            if (*it.x == 50) left = ix - boxW * 0.5f;
            const float bh = S(5.0f);
            dl->AddRectFilled(ImVec2(left, iy - bh), ImVec2(left + boxW, iy),
                              IM_COL32(0, 0, 0, 200), S(2.0f));
            dl->AddRectFilled(ImVec2(left, iy - bh), ImVec2(left + boxW * 0.72f, iy),
                              IM_COL32(80, 255, 90, 255), S(2.0f));
            hitMin = ImVec2(left, iy - bh - S(4.0f));
            hitMax = ImVec2(left + boxW, iy + S(4.0f));
        } else {
            Text(dl, ix, iy, textSize, it.color, it.text);
            const float tw = TextW(it.text, textSize);
            hitMin = ImVec2(ix - S(2.0f), iy - S(2.0f));
            hitMax = ImVec2(ix + tw + S(4.0f), iy + textSize + S(4.0f));
        }

        ImGui::SetCursorScreenPos(hitMin);
        char btnId[32];
        std::snprintf(btnId, sizeof(btnId), "##pvDrag%d", i);
        ImGui::InvisibleButton(btnId,
                               ImVec2(std::max(hitMax.x - hitMin.x, S(22.0f)),
                                      std::max(hitMax.y - hitMin.y, S(18.0f))));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();

        if (hovered || active) {
            dl->AddRect(hitMin, hitMax,
                        IM_COL32(255, 255, 255, active ? 220 : 120), S(3.0f), 0,
                        S(1.0f));
        }

        if (active && boxW > 1.0f && boxH > 1.0f) {
            const float dxPct = io.MouseDelta.x / boxW * 100.0f;
            const float dyPct = io.MouseDelta.y / boxH * 100.0f;
            if (dxPct != 0.0f || dyPct != 0.0f) {
                *it.x = std::clamp((int)std::lround((float)*it.x + dxPct), -200, 200);
                *it.y = std::clamp((int)std::lround((float)*it.y + dyPct), -200, 300);
            }
        }
    }

    // ---- 底部：恢复默认 / 保存 ----
    const float btnH = S(34.0f);
    const float btnW = (cw - S(8.0f)) * 0.5f;
    const float btnY = q.y - S(10.0f) - btnH;

    ImGui::SetCursorScreenPos(ImVec2(canvasMin.x, btnY));
    ImGui::InvisibleButton("##pvReset", ImVec2(btnW, btnH));
    const bool resetHover = ImGui::IsItemHovered();
    const ImVec2 rMin(canvasMin.x, btnY);
    const ImVec2 rMax(canvasMin.x + btnW, btnY + btnH);
    dl->AddRectFilled(rMin, rMax, IM_COL32(255, 255, 255, resetHover ? 215 : 170),
                      S(8.0f));
    dl->AddRect(rMin, rMax, IM_COL32(255, 255, 255, 220), S(8.0f), 0, S(1.1f));
    {
        const float tw = TextW("恢复默认", S(13.0f));
        Text(dl, rMin.x + (btnW - tw) * 0.5f, rMin.y + (btnH - S(13.0f)) * 0.5f,
             S(13.0f), T.ink, "恢复默认");
    }
    if (ImGui::IsItemDeactivated() && resetHover) {
        ESP::ResetLayoutDefaults();
    }

    ImGui::SetCursorScreenPos(ImVec2(canvasMin.x + btnW + S(8.0f), btnY));
    ImGui::InvisibleButton("##pvSave", ImVec2(btnW, btnH));
    const bool saveHover = ImGui::IsItemHovered();
    const ImVec2 sMin(canvasMin.x + btnW + S(8.0f), btnY);
    const ImVec2 sMax(sMin.x + btnW, btnY + btnH);
    dl->AddRectFilled(sMin, sMax, IM_COL32(255, 255, 255, saveHover ? 215 : 170),
                      S(8.0f));
    dl->AddRect(sMin, sMax, IM_COL32(255, 255, 255, 220), S(8.0f), 0, S(1.1f));
    {
        const float tw = TextW("保存", S(13.0f));
        Text(dl, sMin.x + (btnW - tw) * 0.5f, sMin.y + (btnH - S(13.0f)) * 0.5f,
             S(13.0f), T.ink, "保存");
    }
    if (ImGui::IsItemDeactivated() && saveHover) {
        ConfigManager::Save();
        g_saveFlash = 1.0f;
    }

    ImGui::End();
    ImGui::PopStyleVar(2);
    return true;
}

}  // namespace GlassMenu