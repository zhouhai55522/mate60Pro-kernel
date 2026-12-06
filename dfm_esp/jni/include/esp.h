#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "imgui.h"

#include "names.h"
#include "types.h"
#include "player.h"
#include "bone.h"

namespace ESP {

    struct LootItem {
        uint64_t Address = 0;
        // 11 位物资 ID = Category*10000 + Sequence, object_id_map 的键
        uint64_t ItemId = 0;
        Vec3 World{};
        uint32_t Category = 0;
        uint32_t Sequence = 0;
        int Count = 0;
        int Price = -1;
        std::string Name;
        std::string IdName;
        bool PriceKnown = false;
    };

    // 物资缓存 (秒级刷新, 不每帧扫全场)
    extern std::vector<LootItem> LootItems;
    extern uint64_t LootScanTimeMs;

    void ScanLoot();

    void DrawPlayers(ImDrawList *canvas);

    void DrawLoot(ImDrawList *canvas);

    bool CalcBox(const Player::Entity &entity, const Vec2 &rootScreen, Vec2 &min,
                 Vec2 &max);

    void DrawBox(ImDrawList *canvas, const Vec2 &min, const Vec2 &max,
                 ImU32 color, float thickness = 2.4f);

    // 灵动岛（顶部人数胶囊）。独立于 DrawPlayers：不依赖相机是否就绪，
    // 所以加载页 / 对局外也能显示。主循环每帧调用一次。
    void DrawIsland(ImDrawList *canvas);

    // 把文字摆放恢复成默认布局（预览页的「恢复默认」用）
    void ResetLayoutDefaults();

    // 把线条/字体/距离等外观参数恢复默认（设置页的「恢复默认」用）
    void ResetAppearanceDefaults();
}