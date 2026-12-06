#pragma once

// 灵动岛 —— 屏幕顶部的人数胶囊。
//
// 独立成一个头文件，因为它和骨骼/物资那套绘制没有任何关系：
// 只要拿到「真人几个、人机几个、场上还剩几个真人」，它就自己画。
//
// 两种形态：
//   无人  -> 常驻胶囊，显示 "sxnb"
//   有人  -> 胶囊里分两格: 左边人机(白色) 右边真人(红色)
// 胶囊下方一行小字: 场上剩余真人总数(不受绘制范围/过滤影响)
//
// 尺寸按设备密度自动缩放, 位置固定在屏幕顶部居中。

#include "imgui.h"

#include <cstdio>

namespace DynamicIsland {

    struct Data {
        int Bots = 0;      // 本帧绘制到的人机数
        int Humans = 0;    // 本帧绘制到的真人数
        int Remaining = 0; // 场上剩余真人总数 (不受范围限制, 不含人机)
    };

    // 设备密度。菜单那边用 g_scale, 这里由调用方传进来, 避免耦合。
    inline float g_scale = 1.0f;

    // 绘制。
    //   canvas  : 绘制列表
    //   screenW : 屏幕宽 (物理像素)
    //   topY    : 胶囊顶边距离屏幕顶部多少像素
    inline void Draw(ImDrawList *canvas, float screenW, float topY,
                     const Data &data) {
        if (canvas == nullptr) return;

        const float s = g_scale;
        // 扁一点、小一点: 字号收小, 上下内边距压到 6 (原来 10)。
        // 左右内边距给到 34: 把胶囊拉长, 显得更舒展。
        const float fontSize = 19.0f * s;      // 胶囊里的字
        const float subSize = 13.0f * s;       // 下方剩余人数
        const float padX = 34.0f * s;          // 胶囊左右内边距 (拉长胶囊)
        const float padY = 6.0f * s;           // 胶囊上下内边距 (压扁的关键)
        const float slotGap = 12.0f * s;       // 两格之间的间距
        const float dotR = 3.2f * s;           // 数字前的小圆点

        const ImU32 white = IM_COL32(255, 255, 255, 255);
        const ImU32 red = IM_COL32(255, 64, 64, 255);
        const ImU32 subColor = IM_COL32(255, 255, 255, 210);
        const ImU32 bgColor = IM_COL32(10, 12, 16, 190);   // 胶囊底
        const ImU32 borderColor = IM_COL32(255, 255, 255, 55);

        ImFont *font = ImGui::GetFont();
        if (font == nullptr) return;

        const bool empty = (data.Bots == 0 && data.Humans == 0);

        // ---- 量出胶囊需要多宽 ----
        float capsuleW = 0.0f;
        char botText[16] = {0};
        char humanText[16] = {0};

        if (empty) {
            capsuleW = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, "sxnb").x +
                       padX * 2.0f;
        } else {
            std::snprintf(botText, sizeof(botText), "%d", data.Bots);
            std::snprintf(humanText, sizeof(humanText), "%d", data.Humans);

            float w = padX * 2.0f;
            if (data.Bots > 0) {
                w += dotR * 2.0f + 6.0f * s +
                     font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, botText).x;
            }
            if (data.Bots > 0 && data.Humans > 0) {
                w += slotGap;
            }
            if (data.Humans > 0) {
                w += dotR * 2.0f + 6.0f * s +
                     font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, humanText).x;
            }
            capsuleW = w;
        }

        const float textH = fontSize;
        const float capsuleH = textH + padY * 2.0f;
        const float capsuleX = (screenW - capsuleW) * 0.5f;
        const float capsuleY = topY;
        const float radius = capsuleH * 0.5f;   // 完全圆头 = 胶囊

        // ---- 胶囊底 ----
        // 外面一层很淡的光晕, 让它在亮背景上也看得清
        for (int i = 2; i >= 1; --i) {
            const float spread = static_cast<float>(i) * 1.6f * s;
            canvas->AddRect(
                ImVec2(capsuleX - spread, capsuleY - spread),
                ImVec2(capsuleX + capsuleW + spread, capsuleY + capsuleH + spread),
                IM_COL32(0, 0, 0, 26), radius + spread, 0, 1.0f * s);
        }
        canvas->AddRectFilled(ImVec2(capsuleX, capsuleY),
                              ImVec2(capsuleX + capsuleW, capsuleY + capsuleH),
                              bgColor, radius);
        canvas->AddRect(ImVec2(capsuleX, capsuleY),
                        ImVec2(capsuleX + capsuleW, capsuleY + capsuleH),
                        borderColor, radius, 0, 1.2f * s);

        const float textY = capsuleY + (capsuleH - textH) * 0.5f;

        // ---- 胶囊内容 ----
        if (empty) {
            const float tw =
                font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, "sxnb").x;
            canvas->AddText(font, fontSize,
                            ImVec2(capsuleX + (capsuleW - tw) * 0.5f, textY),
                            white, "sxnb");
        } else {
            float cursorX = capsuleX + padX;

            // 人机在左, 白色
            if (data.Bots > 0) {
                const float cy = capsuleY + capsuleH * 0.5f;
                canvas->AddCircleFilled(ImVec2(cursorX + dotR, cy), dotR,
                                        white, 12);
                cursorX += dotR * 2.0f + 6.0f * s;
                canvas->AddText(font, fontSize, ImVec2(cursorX, textY), white,
                                botText);
                cursorX += font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, botText).x;
            }

            // 真人在右, 红色
            if (data.Humans > 0) {
                if (data.Bots > 0) cursorX += slotGap;
                const float cy = capsuleY + capsuleH * 0.5f;
                canvas->AddCircleFilled(ImVec2(cursorX + dotR, cy), dotR, red,
                                        12);
                cursorX += dotR * 2.0f + 6.0f * s;
                canvas->AddText(font, fontSize, ImVec2(cursorX, textY), red,
                                humanText);
            }
        }

        // ---- 胶囊下方: 剩余真人总数 ----
        // 白色小字, 居中。这是"场上还有几个真人", 和上面那排无关 ——
        // 上面是"画出来的", 这里是"总共剩的", 用于判断什么时候该停手。
        {
            char remainText[32];
            std::snprintf(remainText, sizeof(remainText), "%d",
                          data.Remaining);
            const float tw =
                font->CalcTextSizeA(subSize, FLT_MAX, 0.0f, remainText).x;
            const float remainY = capsuleY + capsuleH + 6.0f * s;
            // 深色描边, 避免白字压在亮背景上糊掉
            canvas->AddText(font, subSize, ImVec2((screenW - tw) * 0.5f + 1.0f,
                                                  remainY + 1.0f),
                            IM_COL32(0, 0, 0, 170), remainText);
            canvas->AddText(font, subSize, ImVec2((screenW - tw) * 0.5f, remainY),
                            subColor, remainText);
        }
    }

}  // namespace DynamicIsland