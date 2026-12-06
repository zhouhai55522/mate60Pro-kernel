// 开发期离线渲染：把 GlassMenu 的 ImDrawData 用 CPU 光栅化成 PPM，
// 用来在没有真机 overlay 的情况下检查布局、配色与文字排布。
// 不参与正式构建。
#include "globals.h"

#include "glass_menu.h"
#include "config.h"
#include "memory.h"

#include "imgui.h"
#include "stb_image.h"

#include "../src/ui/chibi_avatar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <memory>
#include <vector>

std::unique_ptr<AndroidImgui> graphics;
ANativeWindow *window = nullptr;
android::ANativeWindowCreator::DisplayInfo displayInfo;
ImGuiWindow *g_window = nullptr;
ImFont *zh_font = nullptr;

int abs_ScreenX = 2400;
int abs_ScreenY = 1080;
int native_window_screen_x = 2400;
int native_window_screen_y = 1080;
float px = 1200.0f;
float py = 540.0f;

long int libUE4 = 0;
long int Uworld = 0;
long int Uleve = 0;
long int Arrayaddr = 0;
long int MySelf = 0;
long int Gname = 0;
long int PlayerController = 0;
long int CameraManagerPtr = 0;
long int GameStatePtr = 0;
long int PlayerArrayPtr = 0;
int Count = 0;
int PlayerCount = 0;

Vec3 CameraLocation;
Vec3 CameraRotation;
float CameraFov = 0.0f;

bool Initialized = false;
bool DriverReady = true;
bool NeedRecreateOverlay = false;
bool NeedRestoreWindow = false;
int VisiblePlayers = 7;
int VisibleLoots = 23;
float FrameRate = 120.0f;
WindowRect LastWindow;
AimedBone AimedBonePoint;

char StatusText[256] = "未初始化";

ImColor BoxColor = ImColor(255, 60, 60, 255);
ImColor SnaplineColor = ImColor(255, 60, 60, 200);
ImColor BoneColor = ImColor(255, 255, 255, 255);
ImColor OccludedBoxColor = ImColor(0, 255, 0, 255);
ImColor OccludedLineColor = ImColor(0, 255, 0, 255);
ImColor LootColor = ImColor(80, 220, 255, 255);
ImColor EnemyColor = IM_COL32(255, 70, 70, 255);
ImColor TeamColor = IM_COL32(70, 255, 120, 255);

Reader *dr = nullptr;

// Bionic 要求 TLS 段 64 字节对齐（链接 stb_image 后 Termux 工具链只给 8）。
alignas(64) thread_local unsigned char g_tlsAlignPad[64];

namespace {

struct Image {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgb;
    std::vector<int> lastTri;
    std::vector<unsigned short> coverage;

    Image(int w, int h)
        : width(w), height(h), rgb((size_t)w * h * 3, 0), lastTri((size_t)w * h, -1),
          coverage((size_t)w * h, 0) {}
};

struct TriRecord { ImDrawVert a, b, c; };

std::vector<TriRecord> g_triRecords;

// 看板娘纹理：glass_menu 在测试里用假 ID 1，这里直接解码内嵌 PNG 采样。
int g_avatarW = 0;
int g_avatarH = 0;
unsigned char* g_avatarPixels = nullptr;

unsigned char channel(ImU32 color, int shift) {
    return (unsigned char)((color >> shift) & 0xFFu);
}

void rasterizeTriangle(Image &image, const ImDrawVert &a, const ImDrawVert &b,
                       const ImDrawVert &c, const ImVec4 &clip, bool hasTexture,
                       ImTextureData *texture, bool useAvatar, int triIndex) {
    if (!std::isfinite(a.pos.x) || !std::isfinite(a.pos.y) || !std::isfinite(b.pos.x)
        || !std::isfinite(b.pos.y) || !std::isfinite(c.pos.x) || !std::isfinite(c.pos.y)) {
        if (getenv("RENDER_DEBUG") != nullptr) printf("[skip] NaN vertex\n");
        return;
    }
    const float area = (b.pos.x - a.pos.x) * (c.pos.y - a.pos.y)
                     - (c.pos.x - a.pos.x) * (b.pos.y - a.pos.y);
    if (fabsf(area) < 1e-4f) return;

    const float minX = std::min(std::min(a.pos.x, b.pos.x), c.pos.x);
    const float maxX = std::max(std::max(a.pos.x, b.pos.x), c.pos.x);
    const float minY = std::min(std::min(a.pos.y, b.pos.y), c.pos.y);
    const float maxY = std::max(std::max(a.pos.y, b.pos.y), c.pos.y);

    int x0 = std::max((int)floorf(minX), (int)floorf(clip.x));
    int y0 = std::max((int)floorf(minY), (int)floorf(clip.y));
    int x1 = std::min((int)ceilf(maxX) + 1, (int)ceilf(clip.z));
    int y1 = std::min((int)ceilf(maxY) + 1, (int)ceilf(clip.w));
    x0 = std::max(x0, 0);
    y0 = std::max(y0, 0);
    x1 = std::min(x1, image.width);
    y1 = std::min(y1, image.height);
    if (x0 >= x1 || y0 >= y1) return;

    const unsigned char ar = channel(a.col, 0), ag = channel(a.col, 8),
                        ab = channel(a.col, 16), aa = channel(a.col, 24);
    const unsigned char br = channel(b.col, 0), bg = channel(b.col, 8),
                        bb = channel(b.col, 16), ba = channel(b.col, 24);
    const unsigned char cr = channel(c.col, 0), cg = channel(c.col, 8),
                        cb = channel(c.col, 16), ca = channel(c.col, 24);

    const ImTextureRect used = hasTexture ? texture->UsedRect : ImTextureRect{};

    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const float sx = (float)x + 0.5f;
            const float sy = (float)y + 0.5f;
            const float w0 = ((b.pos.x - sx) * (c.pos.y - sy)
                              - (c.pos.x - sx) * (b.pos.y - sy)) / area;
            const float w1 = ((c.pos.x - sx) * (a.pos.y - sy)
                              - (a.pos.x - sx) * (c.pos.y - sy)) / area;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

            float tr = 1.0f, tg = 1.0f, tb = 1.0f, ta = 1.0f;
            if (useAvatar && g_avatarPixels != nullptr) {
                const float u = w0 * a.uv.x + w1 * b.uv.x + w2 * c.uv.x;
                const float v = w0 * a.uv.y + w1 * b.uv.y + w2 * c.uv.y;
                int tx = (int)(u * (float)g_avatarW);
                int ty = (int)(v * (float)g_avatarH);
                tx = std::clamp(tx, 0, g_avatarW - 1);
                ty = std::clamp(ty, 0, g_avatarH - 1);
                const unsigned char *texel = g_avatarPixels + ((size_t)ty * g_avatarW + tx) * 4;
                tr = texel[0] / 255.0f;
                tg = texel[1] / 255.0f;
                tb = texel[2] / 255.0f;
                ta = texel[3] / 255.0f;
            } else if (hasTexture && getenv("RENDER_NOTEXTURE") == nullptr) {
                const float u = w0 * a.uv.x + w1 * b.uv.x + w2 * c.uv.x;
                const float v = w0 * a.uv.y + w1 * b.uv.y + w2 * c.uv.y;
                int tx = (int)(u * (float)texture->Width);
                int ty = (int)(v * (float)texture->Height);
                if (tx < 0) tx = 0;
                if (ty < 0) ty = 0;
                if (tx >= texture->Width) tx = texture->Width - 1;
                if (ty >= texture->Height) ty = texture->Height - 1;
                const unsigned char *texel =
                    (const unsigned char *)texture->GetPixelsAt(tx, ty);
                tr = texel[0] / 255.0f;
                tg = texel[1] / 255.0f;
                tb = texel[2] / 255.0f;
                ta = texel[3] / 255.0f;
            }
            (void)used;

            float sa = (w0 * aa + w1 * ba + w2 * ca) / 255.0f * ta;
            if (sa <= 0.0001f) continue;
            // 非预乘 over：src_rgb * src_a + dst * (1 - src_a)
            const float sr = (w0 * ar + w1 * br + w2 * cr) / 255.0f * tr * sa;
            const float sg = (w0 * ag + w1 * bg + w2 * cg) / 255.0f * tg * sa;
            const float sb = (w0 * ab + w1 * bb + w2 * cb) / 255.0f * tb * sa;

            unsigned char *dst = &image.rgb[((size_t)y * image.width + x) * 3];
            const float dr = dst[0] / 255.0f;
            const float dg = dst[1] / 255.0f;
            const float db = dst[2] / 255.0f;
            const float outR = sr + dr * (1.0f - sa);
            const float outG = sg + dg * (1.0f - sa);
            const float outB = sb + db * (1.0f - sa);
            dst[0] = (unsigned char)(std::min(1.0f, outR) * 255.0f + 0.5f);
            dst[1] = (unsigned char)(std::min(1.0f, outG) * 255.0f + 0.5f);
            dst[2] = (unsigned char)(std::min(1.0f, outB) * 255.0f + 0.5f);
            image.lastTri[(size_t)y * image.width + x] = triIndex;
            if (image.coverage.size() == (size_t)image.width * image.height) {
                image.coverage[(size_t)y * image.width + x] += 1;
            }
        }
    }
}

void renderToPPM(ImDrawData *data, const char *path) {
    if (data == nullptr) return;
    const int width = (int)data->DisplaySize.x;
    const int height = (int)data->DisplaySize.y;
    Image image(width, height);

    int cmdIndex = 0;
    for (int n = 0; n < data->CmdListsCount; ++n) {
        const ImDrawList *list = data->CmdLists[n];
        for (int c = 0; c < list->CmdBuffer.Size; ++c) {
            const ImDrawCmd &cmd = list->CmdBuffer[c];
            if (cmd.UserCallback != nullptr) continue;
            const ImDrawIdx *idx = list->IdxBuffer.Data + cmd.IdxOffset;
            const ImDrawVert *vtx = list->VtxBuffer.Data + cmd.VtxOffset;
            bool hasTexture = false;
            ImTextureData *texture = nullptr;
            // 1.93：只有字体图集这一张纹理。
            if (ImGui::GetIO().Fonts->TexList.Size > 0) {
                texture = ImGui::GetIO().Fonts->TexList[0];
                hasTexture = texture != nullptr && texture->Pixels != nullptr;
            }
            const char* onlyEnv = getenv("RENDER_ONLY_CMD");
            if (onlyEnv != nullptr && atoi(onlyEnv) != cmdIndex) { ++cmdIndex; continue; }
            ++cmdIndex;
            if (getenv("RENDER_DEBUG") != nullptr) {
                unsigned alphaSum = 0;
                for (unsigned k = 0; k < cmd.ElemCount; ++k) {
                    alphaSum += (vtx[idx[k]].col >> 24) & 0xFFu;
                }
                printf("[cmd] clip %.0f,%.0f %.0fx%.0f elems %u avgA %.1f\n",
                       cmd.ClipRect.x, cmd.ClipRect.y, cmd.ClipRect.z - cmd.ClipRect.x,
                       cmd.ClipRect.w - cmd.ClipRect.y, cmd.ElemCount,
                       cmd.ElemCount ? (double)alphaSum / cmd.ElemCount : 0.0);
            }
            if (getenv("RENDER_DEBUG") != nullptr) {
                // 按「三角形三顶点同色」粗略统计色分布，定位大面积纯色层。
                struct Stat { ImU32 col; int tris; float area; };
                std::vector<Stat> stats;
                for (unsigned i = 0; i + 2 < cmd.ElemCount; i += 3) {
                    const ImDrawVert &A = vtx[idx[i]], &B = vtx[idx[i + 1]],
                                      &C = vtx[idx[i + 2]];
                    const ImU32 key = (A.col ^ B.col ^ C.col);
                    const float ar = (B.pos.x - A.pos.x) * (C.pos.y - A.pos.y)
                                   - (C.pos.x - A.pos.x) * (B.pos.y - A.pos.y);
                    float area = ar < 0 ? -ar * 0.5f : ar * 0.5f;
                    bool found = false;
                    for (Stat &st : stats) {
                        if (st.col == key) {
                            st.tris += 1;
                            st.area += area;
                            found = true;
                            break;
                        }
                    }
                    if (!found) stats.push_back(Stat{key, 1, area});
                }
                std::sort(stats.begin(), stats.end(),
                          [](const Stat &a, const Stat &b) { return a.area > b.area; });
                for (int s = 0; s < (int)stats.size() && s < 6; ++s) {
                    const ImU32 c = stats[s].col;
                    printf("[color] R%u G%u B%u A%u  tris %d  area %.0f\n",
                           c & 0xFFu, (c >> 8) & 0xFFu, (c >> 16) & 0xFFu,
                           (c >> 24) & 0xFFu, stats[s].tris, stats[s].area);
                }
            }
            FILE* dump = nullptr;
            if (getenv("RENDER_DUMP") != nullptr) {
                char dpath[512];
                snprintf(dpath, sizeof(dpath), "%s/tri_dump.txt", getenv("RENDER_DUMP"));
                dump = fopen(dpath, "a");
            }
            for (unsigned i = 0; i + 2 < cmd.ElemCount; i += 3) {
                const ImDrawVert &A = vtx[idx[i]], &B = vtx[idx[i + 1]],
                                  &C = vtx[idx[i + 2]];
                if (dump != nullptr) {
                    fprintf(dump, "%d %.2f %.2f %.2f %.2f %.2f %.2f %08x %08x %08x %.1f %.1f %.1f %.1f\n",
                            cmdIndex, A.pos.x, A.pos.y, B.pos.x, B.pos.y, C.pos.x, C.pos.y,
                            A.col, B.col, C.col, cmd.ClipRect.x, cmd.ClipRect.y,
                            cmd.ClipRect.z, cmd.ClipRect.w);
                }
                g_triRecords.push_back(TriRecord{A, B, C});
                const bool useAvatar =
                    cmd.GetTexID() == (ImTextureID)(intptr_t)1 && g_avatarPixels != nullptr;
                rasterizeTriangle(image, A, B, C, cmd.ClipRect, hasTexture, texture, useAvatar,
                                  (int)g_triRecords.size() - 1);
            }
            if (dump != nullptr) fclose(dump);
        }
    }

    if (getenv("RENDER_WHITE_SRC") != nullptr) {
        const int pxX = 1200, pxY = 300;
        printf("[cov] pixel (%d,%d) covered by %u triangles\n", pxX, pxY,
               image.coverage[(size_t)pxY * image.width + pxX]);
        int maxCov = 0;
        for (unsigned short c : image.coverage) if (c > maxCov) maxCov = c;
        printf("[cov] max coverage %d\n", maxCov);
        std::vector<int> counts(g_triRecords.size(), 0);
        int whitePixels = 0;
        for (size_t i = 0; i < image.lastTri.size(); ++i) {
            const unsigned char *p = &image.rgb[i * 3];
            if (p[0] > 250 && p[1] > 250 && p[2] > 250) {
                ++whitePixels;
                const int t = image.lastTri[i];
                if (t >= 0 && t < (int)counts.size()) counts[(size_t)t] += 1;
            }
        }
        printf("[white] pixels %d\n", whitePixels);
        for (int k = 0; k < 5; ++k) {
            int best = -1;
            for (int i = 0; i < (int)counts.size(); ++i) {
                if (best < 0 || counts[i] > counts[best]) best = i;
            }
            if (best < 0 || counts[best] == 0) break;
            const TriRecord &r = g_triRecords[(size_t)best];
            printf("[white-src] tri %d covers %d px  A %.0f,%.0f col %08x  B %.0f,%.0f  C %.0f,%.0f\n",
                   best, counts[best], r.a.pos.x, r.a.pos.y, r.a.col, r.b.pos.x, r.b.pos.y,
                   r.c.pos.x, r.c.pos.y);
            counts[(size_t)best] = 0;
        }
    }
    FILE *file = fopen(path, "wb");
    if (file == nullptr) {
        printf("[warn] 无法写 %s\n", path);
        return;
    }
    fprintf(file, "P6\n%d %d\n255\n", image.width, image.height);
    fwrite(image.rgb.data(), 1, image.rgb.size(), file);
    fclose(file);
    printf("[img] %s  %dx%d\n", path, image.width, image.height);
}

}  // namespace

int main(int argc, char **argv) {
    const char *outDir = argc > 1 ? argv[1] : ".";

    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2((float)abs_ScreenX, (float)abs_ScreenY);
    ImFont *font = io.Fonts->AddFontFromFileTTF("/system/fonts/SysSans-Hans-Regular.ttf",
                                                26.0f, nullptr,
                                                io.Fonts->GetGlyphRangesChineseFull());
    if (font == nullptr) io.Fonts->AddFontDefault();
    io.Fonts->Build();

    // 造一点画外数据，让主页状态卡有内容。
    ConfigManager::Current.Box = true;
    ConfigManager::Current.Loot = true;

    g_avatarPixels = stbi_load_from_memory(kChibiAvatarPng, (int)kChibiAvatarPngSize,
                                           &g_avatarW, &g_avatarH, nullptr, 4);
    printf("[avatar] %dx%d decoded\n", g_avatarW, g_avatarH);

    GlassMenu::Init();

    const int shotFrames[4] = {10, 42, 74, 106};
    const int tabFrames[4] = {0, 0, 0, 0};
    int shot = 0;

    for (int frame = 0; frame < 108; ++frame) {
        io.DeltaTime = 1.0f / 60.0f;

        // 第 20 帧点「绘制」，第 40 帧点「物资」，第 60 帧点「设置」。
        if (frame == 20 || frame == 52 || frame == 84) {
            const float navX = 760.0f;
            const float navY[4] = {294.0f, 344.0f, 394.0f, 476.0f};
            io.AddMousePosEvent(navX, navY[(frame - 20) / 32 + 1]);
            io.AddMouseButtonEvent(0, true);
        }
        if (frame == 21 || frame == 53 || frame == 85) {
            io.AddMouseButtonEvent(0, false);
        }
        if (frame == 96) {
            io.AddMousePosEvent(1739.0f, 165.0f);
            io.AddMouseButtonEvent(0, true);
        }
        if (frame == 97) {
            io.AddMouseButtonEvent(0, false);
        }

        ImGui::NewFrame();
        GlassMenu::Draw(nullptr);
        ImGui::Render();

        if (shot < 4 && frame == shotFrames[shot]) {
            char path[512];
            snprintf(path, sizeof(path), "%s/glass_page_%d.ppm", outDir, shot);
            renderToPPM(ImGui::GetDrawData(), path);
            ++shot;
        }
        (void)tabFrames;
    }

    printf("[OK] 渲染完成\n");
    return 0;
}
