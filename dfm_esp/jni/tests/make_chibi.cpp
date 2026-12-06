// 开发期工具：把角色图裁成 UI 用的透明 PNG 数组。
// 用法：make_chibi <输入图片> <输出头文件> [边长=128]
//
// 不依赖 PIL / ImageMagick：stb_image 解码，双线性缩放，写无压缩 PNG（stored
// deflate），运行时由 AndroidImgui::LoadTextureFromMemory 直接解码。
// 实现位于 src/ImGui/stb_image.cpp，工具编译时一起链接
#include "stb_image.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

// Bionic 要求可执行的 TLS 段 64 字节对齐；Termux 工具链默认只给到 8，
// 这里放一个 64 对齐的 TLS 变量把整段拉齐。
alignas(64) thread_local unsigned char g_tlsAlignPad[64];

namespace {

unsigned int CrTable[256];

void InitCrc() {
    for (unsigned int n = 0; n < 256; ++n) {
        unsigned int c = n;
        for (int k = 0; k < 8; ++k) {
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        CrTable[n] = c;
    }
}

unsigned int Crc32(const unsigned char* data, size_t len) {
    unsigned int c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) c = CrTable[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

unsigned int Adler32(const unsigned char* data, size_t len) {
    unsigned int a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

void PutBE32(std::vector<unsigned char>& out, unsigned int v) {
    out.push_back((unsigned char)((v >> 24) & 0xFF));
    out.push_back((unsigned char)((v >> 16) & 0xFF));
    out.push_back((unsigned char)((v >> 8) & 0xFF));
    out.push_back((unsigned char)(v & 0xFF));
}

void PutChunk(std::vector<unsigned char>& png, const char* type,
              const std::vector<unsigned char>& data) {
    PutBE32(png, (unsigned int)data.size());
    const size_t crcStart = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), data.begin(), data.end());
    const unsigned int crc = Crc32(png.data() + crcStart, 4 + data.size());
    PutBE32(png, crc);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: make_chibi <input> <out.h> [size=128]\n");
        return 1;
    }
    const int S = argc >= 4 ? std::atoi(argv[3]) : 128;

    int w = 0, h = 0, n = 0;
    unsigned char* src = stbi_load(argv[1], &w, &h, &n, 4);
    if (src == nullptr) {
        std::printf("load failed: %s\n", stbi_failure_reason());
        return 1;
    }
    std::printf("input %dx%d\n", w, h);

    std::vector<unsigned char> rgba((size_t)S * S * 4);
    auto sample = [&](int x, int y) -> const unsigned char* {
        x = std::clamp(x, 0, w - 1);
        y = std::clamp(y, 0, h - 1);
        return src + ((size_t)y * w + x) * 4;
    };
    for (int y = 0; y < S; ++y) {
        for (int x = 0; x < S; ++x) {
            const float fx = (x + 0.5f) * (float)w / (float)S - 0.5f;
            const float fy = (y + 0.5f) * (float)h / (float)S - 0.5f;
            const int x0 = (int)std::floor(fx);
            const int y0 = (int)std::floor(fy);
            const float tx = fx - (float)x0;
            const float ty = fy - (float)y0;
            const unsigned char* p00 = sample(x0, y0);
            const unsigned char* p10 = sample(x0 + 1, y0);
            const unsigned char* p01 = sample(x0, y0 + 1);
            const unsigned char* p11 = sample(x0 + 1, y0 + 1);
            unsigned char* dst = &rgba[((size_t)y * S + x) * 4];
            for (int c = 0; c < 4; ++c) {
                const float top = p00[c] + (p10[c] - p00[c]) * tx;
                const float bot = p01[c] + (p11[c] - p01[c]) * tx;
                dst[c] = (unsigned char)(top + (bot - top) * ty + 0.5f);
            }
            // 去白底：纯白全透明，边缘按亮度羽化
            const int m = std::min(std::min(dst[0], dst[1]), dst[2]);
            if (m >= 236) {
                dst[3] = 0;
            } else if (m >= 210) {
                dst[3] = (unsigned char)((236 - m) * 255 / 26);
            }
        }
    }
    stbi_image_free(src);

    // ---- PNG 编码（stored deflate）----
    std::vector<unsigned char> raw;
    raw.reserve((size_t)S * (S * 4 + 1));
    for (int y = 0; y < S; ++y) {
        raw.push_back(0);  // filter: none
        raw.insert(raw.end(), rgba.begin() + (size_t)y * S * 4,
                   rgba.begin() + (size_t)(y + 1) * S * 4);
    }

    std::vector<unsigned char> z;
    z.push_back(0x78);
    z.push_back(0x01);
    size_t pos = 0;
    while (pos < raw.size()) {
        const size_t len = std::min<size_t>(65535, raw.size() - pos);
        const bool last = (pos + len == raw.size());
        z.push_back(last ? 1 : 0);
        z.push_back((unsigned char)(len & 0xFF));
        z.push_back((unsigned char)((len >> 8) & 0xFF));
        z.push_back((unsigned char)(~len & 0xFF));
        z.push_back((unsigned char)((~len >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + len);
        pos += len;
    }
    PutBE32(z, Adler32(raw.data(), raw.size()));

    std::vector<unsigned char> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<unsigned char> ihdr;
    PutBE32(ihdr, (unsigned int)S);
    PutBE32(ihdr, (unsigned int)S);
    ihdr.push_back(8);  // bit depth
    ihdr.push_back(6);  // color type RGBA
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    PutChunk(png, "IHDR", ihdr);
    PutChunk(png, "IDAT", z);
    PutChunk(png, "IEND", {});

    // ---- 输出头文件 ----
    FILE* out = std::fopen(argv[2], "wb");
    if (out == nullptr) {
        std::printf("open %s failed\n", argv[2]);
        return 1;
    }
    std::fprintf(out,
                 "// 由 tests/make_chibi 生成：%dx%d 去白底 PNG，运行时 stb_image 解码。\n"
                 "// 源图：大肥鱼（用户提供）。不要手改。\n"
                 "#pragma once\n\n"
                 "static const unsigned char kChibiAvatarPng[] = {\n",
                 S, S);
    for (size_t i = 0; i < png.size(); i += 16) {
        std::fprintf(out, "    ");
        const size_t end = std::min(png.size(), i + 16);
        for (size_t k = i; k < end; ++k) std::fprintf(out, "0x%02X,", png[k]);
        std::fprintf(out, "\n");
    }
    std::fprintf(out,
                 "};\n\nstatic const unsigned int kChibiAvatarPngSize = %d;\n",
                 (int)png.size());
    std::fclose(out);

    std::printf("png %d bytes -> %s\n", (int)png.size(), argv[2]);
    return 0;
}
