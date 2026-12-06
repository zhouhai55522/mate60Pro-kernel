#include "esp.h"
#include "dynamic_island.h"
#include "ui.h"
#include "globals.h"
#include "config.h"
#include "camera.h"
#include "game.h"
#include "player.h"
#include "offsets.h"
#include "memory.h"
#include "itemdb.h"
#include "dfm/dfm_db.h"
#include "glass_menu.h"
#include "platform.h"

#include "AndroidImgui.h"
#include "imgui_internal.h"

#include <android/log.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ESP {

    // 方框 / 射线 / 骨骼的统一线宽基准。
    // 早年这里是 0.1 —— 那是亚像素级的细线, 在 2K 屏上几乎看不见。
    // 实测后提到 2.4: 默认 100% 时就是这个宽度, 屏幕上清晰但不会糊成一坨。
    // 想更细/更粗都走配置倍率, 不用再改这个基准。
    constexpr float kLineWidth = 2.4f;

    // ---- 外观倍率: 把配置里的百分比换成实际的线宽/字号 ----
    // 总倍率叠在单项倍率之上, 所以「线宽」滑条一动, 方框/骨骼/射线一起变;
    // 「骨骼线宽」「方框线宽」再各自微调。范围都在 Config::Sanitize 里夹过。
    static float LineWidth() {
        const int percent = ConfigManager::Current.LineWidthPercent;
        return kLineWidth * (static_cast<float>(percent) / 100.0f);
    }

    static float BoneLineWidth() {
        const int percent = ConfigManager::Current.BoneLineWidthPercent;
        return LineWidth() * (static_cast<float>(percent) / 100.0f);
    }

    static float BoxLineWidth() {
        const int percent = ConfigManager::Current.BoxLineWidthPercent;
        return LineWidth() * (static_cast<float>(percent) / 100.0f);
    }

    // 文字字号: 以传入的 baseSize 为基准做缩放。
    static float TextSize(float baseSize) {
        const int percent = ConfigManager::Current.FontSizePercent;
        return baseSize * (static_cast<float>(percent) / 100.0f);
    }

    // 文字颜色: 按 TextAlpha 调整不透明度, 保留 RGB。
    static ImU32 TextColor(ImU32 color) {
        int alpha = ConfigManager::Current.TextAlpha;
        if (alpha < 0) alpha = 0;
        if (alpha > 255) alpha = 255;
        const int original = static_cast<int>((color >> IM_COL32_A_SHIFT) & 0xFF);
        const int scaled = original * alpha / 255;
        return (color & ~IM_COL32_A_MASK) | ((ImU32)scaled << IM_COL32_A_SHIFT);
    }

    // 带外观设置的文字绘制: 处理模糊(阴影扩散)与粗细(多重描边)。
    static void DrawText(ImDrawList *canvas, const ImVec2 &pos, ImU32 color,
                         const char *text, float baseSize = 16.0f) {
        if (canvas == nullptr || text == nullptr || text[0] == '\0') return;

        const float size = TextSize(baseSize);
        const ImU32 col = TextColor(color);

        // 模糊: 用外围几圈半透明描边模拟柔化。blur 越大圈数越多、偏移越大。
        int blur = ConfigManager::Current.FontBlur;
        if (blur < 0) blur = 0;
        if (blur > 8) blur = 8;
        for (int b = blur; b >= 1; --b) {
            const float off = (float)b * 0.6f;
            const ImU32 soft = (col & ~IM_COL32_A_MASK) |
                               ((ImU32)(20 + b * 4) << IM_COL32_A_SHIFT);
            canvas->AddText(ImGui::GetFont(), size,
                            ImVec2(pos.x + off, pos.y + off), soft, text);
            canvas->AddText(ImGui::GetFont(), size,
                            ImVec2(pos.x - off, pos.y + off), soft, text);
            canvas->AddText(ImGui::GetFont(), size,
                            ImVec2(pos.x + off, pos.y - off), soft, text);
            canvas->AddText(ImGui::GetFont(), size,
                            ImVec2(pos.x - off, pos.y - off), soft, text);
        }

        // 粗细: 在四个方向做微量偏移描边, 叠出「加粗」效果
        int weight = ConfigManager::Current.FontWeightPercent;
        if (weight < 50) weight = 50;
        if (weight > 300) weight = 300;
        const float bold = (static_cast<float>(weight) - 100.0f) / 100.0f;
        if (bold > 0.0f) {
            const float d = bold * 0.9f;
            canvas->AddText(ImGui::GetFont(), size,
                            ImVec2(pos.x + d, pos.y), col, text);
            canvas->AddText(ImGui::GetFont(), size,
                            ImVec2(pos.x - d, pos.y), col, text);
            canvas->AddText(ImGui::GetFont(), size,
                            ImVec2(pos.x, pos.y + d), col, text);
            canvas->AddText(ImGui::GetFont(), size,
                            ImVec2(pos.x, pos.y - d), col, text);
        }

        canvas->AddText(ImGui::GetFont(), size, pos, col, text);
    }

    std::vector<LootItem> LootItems;
    uint64_t LootScanTimeMs = 0;

    static Vec3 SelfLocation{};

    static uint64_t NowMs() {
        using namespace std::chrono;
        return duration_cast<milliseconds>(
                   steady_clock::now().time_since_epoch())
            .count();
    }

    static Vec3 ReadWorldLocation(Reader *reader, uint64_t actor) {
        Vec3 location{};
        if (reader == nullptr || Player::IsValidPointer(actor) == false) {
            return location;
        }

        uint64_t root = 0;
        if (!reader->Read(actor + Offset::RootComponent, root)) return location;
        if (!Player::IsValidPointer(root)) return location;

        reader->Read(root + Offset::RelativeLocation, location);
        return location;
    }

    // 实机校准用: 每 5 秒打一条物资样本。看 logcat 的 DFM_LOOT 行就能确认
    // Category/Sequence 拼出来的 ID 是否命中内置表 (builtin=1)。
    static void LogLootSample(const LootItem &item) {
        static uint64_t lastLogMs = 0;
        const uint64_t now = NowMs();
        if (lastLogMs != 0 && now - lastLogMs < 5000) return;
        lastLogMs = now;
        __android_log_print(
            ANDROID_LOG_INFO, "DFM_LOOT",
            "sample id=%llu category=%u sequence=%u builtin=%d name=%s fname=%s",
            static_cast<unsigned long long>(item.ItemId), item.Category,
            item.Sequence, DFM::IsKnownItem(item.ItemId) ? 1 : 0,
            item.Name.c_str(), item.IdName.c_str());
    }

    void ScanLoot() {
        LootItems.clear();
        LootScanTimeMs = NowMs();

        Config &settings = ConfigManager::Current;
        if (!settings.Loot) return;
        if (!Game::IsAttached() || dr == nullptr) return;

        // 自身坐标
        SelfLocation = Vec3::Zero();
        if (MySelf != 0) {
            Player::Entity self;
            if (Player::ReadEntity(dr, static_cast<uint64_t>(MySelf), self, false)) {
                SelfLocation = self.WorldLocation;
            }
        }
        if (SelfLocation.IsZero()) SelfLocation = Camera::Current.Location;

        const float range = std::clamp(static_cast<float>(settings.LootRange), 5.0f,
                                       200.0f);
        const float rangeSquared =
            range * range * Offset::MeterToUnit * Offset::MeterToUnit;

        const std::vector<uint64_t> &actors = Game::Actors();
        const uint64_t selfPawn = static_cast<uint64_t>(MySelf);

        for (uint64_t actor : actors) {
            if (actor < Offset::MinValidPointer ||
                actor > Offset::MaxValidPointer) {
                continue;
            }
            if (actor == selfPawn) continue;

            Vec3 world = ReadWorldLocation(dr, actor);
            if (!world.IsFinite() || world.IsZero()) continue;

            if (Vec3::DistanceSquared(world, SelfLocation) > rangeSquared) continue;

            // PickupItemInfo 合理性
            int32_t category = 0;
            int32_t sequence = 0;
            int32_t count = 0;
            if (!dr->Read(actor + Offset::Pickup_ItemInfo + Offset::ItemInfo_Category,
                          category)) {
                continue;
            }
            if (!dr->Read(actor + Offset::Pickup_ItemInfo + Offset::ItemInfo_Sequence,
                          sequence)) {
                continue;
            }
            if (!dr->Read(actor + Offset::Pickup_ItemInfo + Offset::ItemInfo_Count,
                          count)) {
                continue;
            }

            // Category 是 7 位类别号 (例: 1508005 情报类), Sequence 是 4 位序号。
            // 旧代码把 Category 上限写成 4096, 绝大多数物资在第一步就被过滤掉,
            // 表里 1190 条物资名一条也用不上。
            if (category <= 0 || category > 9999999) continue;
            if (sequence < 0 || sequence > 99999) continue;
            if (count <= 0 || count > 99999) continue;

            uint64_t itemId = DFM::MakeItemId(
                static_cast<uint32_t>(category),
                static_cast<uint32_t>(sequence));
            // 兜底: 某些版本把完整 11 位 ID 直接放在 Category 里, Sequence 为 0。
            if (!DFM::IsKnownItem(itemId)) {
                const uint64_t direct =
                    static_cast<uint64_t>(static_cast<uint32_t>(category));
                if (DFM::IsKnownItem(direct)) itemId = direct;
            }

            std::string idName;
            Names::ReadFName(dr, actor + Offset::Pickup_InventoryIdName, idName);
            if (idName.empty()) {
                char buffer[48];
                snprintf(buffer, sizeof(buffer), "%d:%d", category, sequence);
                idName = buffer;
            }

            LootItem item;
            item.Address = actor;
            item.ItemId = itemId;
            item.World = world;
            item.Category = static_cast<uint32_t>(category);
            item.Sequence = static_cast<uint32_t>(sequence);
            item.Count = count;
            item.IdName = idName;

            // 价格仍走 /data/dfm_items.txt: 支持按 FName 或按 11 位数字 ID 配。
            char idKey[32];
            snprintf(idKey, sizeof(idKey), "%llu",
                     static_cast<unsigned long long>(itemId));
            int price = -1;
            std::string display;
            bool priced = ItemDB::PriceOf(idName, price, display);
            if (!priced) priced = ItemDB::PriceOf(idKey, price, display);

            // 名称优先级: 内置 ID 表 (无需配置) > 自填表 > 原始 FName
            if (const std::string *tableName = DFM::ItemName(itemId)) {
                item.Name = *tableName;
            } else if (priced) {
                item.Name = display;
            } else {
                item.Name = idName;
            }
            item.PriceKnown = priced && price >= 0;
            item.Price = priced ? price : -1;

            if (item.PriceKnown && item.Price < settings.LootMinPrice) continue;
            if (!item.PriceKnown && settings.LootRequirePrice) continue;

            LogLootSample(item);
            LootItems.push_back(std::move(item));
        }
    }

    // 角色身高: 胶囊偏移在当前版本并不可靠 (实测读到 73cm 半身),
    // 所以只在合理区间内采用, 其余一律按游戏统一的 180cm 画。
    static float EntityHeight(const Player::Entity &entity) {
        float height = entity.CapsuleHalfHeight * 2.0f;
        if (!std::isfinite(height) || height < 160.0f || height > 220.0f) {
            return 180.0f;
        }
        return height;
    }

    bool CalcBox(const Player::Entity &entity, const Vec2 &, Vec2 &min,
                 Vec2 &max) {
        const Vec3 &root = entity.WorldLocation;

        const float height = EntityHeight(entity);

        // WorldLocation 是角色中心(胶囊中心), 框上下各半个身高
        const float halfHeight = height * 0.5f;

        Vec2 top;
        Vec2 bottom;
        if (!Camera::WorldToScreen(
                Vec3(root.x, root.y, root.z + halfHeight), top)) {
            return false;
        }
        if (!Camera::WorldToScreen(
                Vec3(root.x, root.y, root.z - halfHeight), bottom)) {
            return false;
        }

        const float span = bottom.y - top.y;
        if (!std::isfinite(span) || span <= 2.0f) return false;

        const float width = span * 0.55f;
        if (!std::isfinite(width) || width <= 1.0f) return false;

        const float centerX = top.x;
        const float left = centerX - width * 0.5f;
        const float right = centerX + width * 0.5f;

        if (width > static_cast<float>(abs_ScreenX) * 2.0f) return false;
        if (right < 0.0f || left > static_cast<float>(abs_ScreenX)) return false;
        if (bottom.y < 0.0f || top.y > static_cast<float>(abs_ScreenY)) {
            return false;
        }

        min = Vec2(left, top.y);
        max = Vec2(right, bottom.y);
        return true;
    }

    // 队伍 -> 血条颜色, 同一个队伍固定同色
    static ImU32 TeamBarColor(int32_t teamId) {
        static const ImU32 palette[] = {
            IM_COL32(255, 60, 60, 255),    // 红
            IM_COL32(255, 150, 40, 255),   // 橙
            IM_COL32(255, 230, 60, 255),   // 黄
            IM_COL32(80, 255, 90, 255),    // 绿
            IM_COL32(60, 220, 255, 255),   // 青
            IM_COL32(80, 140, 255, 255),   // 蓝
            IM_COL32(190, 100, 255, 255),  // 紫
            IM_COL32(255, 110, 210, 255),  // 粉
            IM_COL32(160, 255, 220, 255),  // 薄荷
            IM_COL32(255, 200, 140, 255),  // 杏
        };
        constexpr size_t count = sizeof(palette) / sizeof(palette[0]);

        if (teamId < 0) return IM_COL32(220, 220, 220, 255);
        return palette[static_cast<uint32_t>(teamId) % count];
    }

    // ---- 文字摆放 ----
    // 配置里存的是百分比, 这里换算成屏幕坐标。
    // X 以方框宽为基准(0=左边, 100=右边), Y 以方框高为基准(0=顶边, 100=底边)。
    static ImVec2 AnchorPos(const Vec2 &min, const Vec2 &max, int xPercent,
                            int yPercent, float extraY = 0.0f) {
        const float boxW = max.x - min.x;
        const float boxH = max.y - min.y;
        return ImVec2(min.x + boxW * (static_cast<float>(xPercent) / 100.0f),
                      min.y + boxH * (static_cast<float>(yPercent) / 100.0f) +
                          extraY);
    }

    // 把文字摆放恢复成默认布局。预览页的「恢复默认」和设置页共用。
    // 默认版式:
    //   方框上方  左: 名字  |  中: 竖线  |  右: 头甲
    //   方框左下角  干员
    //   方框正下方正中  距离
    void ResetLayoutDefaults() {
        Config &c = ConfigManager::Current;
        c.NameX = 0;    c.NameY = -20;   // 上方最左
        c.ArmorX = 100; c.ArmorY = -20;  // 上方最右
        c.HeroX = 0;    c.HeroY = 100;   // 方框左下角
        c.DistanceX = 50; c.DistanceY = 100;  // 正下方正中
        c.WeaponX = 100; c.WeaponY = 100;     // 右下角(默认关)
        c.HealthX = 50;  c.HealthY = 0;
        c.HealthBarPos = 0;   // 血条在侧面
    }

    // 把外观相关的所有参数恢复默认(设置页和线条页共用)。
    void ResetAppearanceDefaults() {
        Config &c = ConfigManager::Current;
        c.LineWidthPercent = 100;
        c.BoneLineWidthPercent = 100;
        c.BoxLineWidthPercent = 100;
        c.FontSizePercent = 100;
        c.FontWeightPercent = 100;
        c.FontBlur = 0;
        c.TextAlpha = 255;
        c.MaxDrawDistance = 500;
    }

    void DrawBox(ImDrawList *canvas, const Vec2 &min, const Vec2 &max,
                 ImU32 color, float thickness) {
        canvas->AddRect(ImVec2(min.x, min.y), ImVec2(max.x, max.y), color,
                        0.0f, 0, thickness);
    }

    static void DrawSkeleton(ImDrawList *canvas, const Skeleton::Pose &pose,
                             ImU32 color, float headRadius) {
        Vec2 screen[Skeleton::KeyCount];
        for (int i = 0; i < Skeleton::KeyCount; ++i) {
            screen[i] = Camera::WorldToScreen(pose.Points[i]);
        }

        for (int i = 0; i < Skeleton::LinkCount; ++i) {
            const int a = Skeleton::Links[i][0];
            const int b = Skeleton::Links[i][1];
            if (!screen[a].IsFinite() || !screen[b].IsFinite()) continue;
            canvas->AddLine(ImVec2(screen[a].x, screen[a].y),
                            ImVec2(screen[b].x, screen[b].y), color,
                            BoneLineWidth());
        }

        if (screen[Skeleton::KeyHead].IsFinite()) {
            canvas->AddCircle(
                ImVec2(screen[Skeleton::KeyHead].x, screen[Skeleton::KeyHead].y),
                headRadius, color, 16, BoneLineWidth());
        }
    }

    // 画骨骼拓扑连线（还原成备份版：不做任何过滤）。
    static void DrawBoneTree(ImDrawList *canvas, const Skeleton::BoneTree &tree,
                             ImU32 color, float lineWidth) {
        for (size_t i = 0; i < tree.Parent.size(); ++i) {
            const int parent = tree.Parent[i];
            if (parent < 0) continue;
            if (static_cast<size_t>(parent) >= tree.World.size()) continue;

            const Vec2 a = Camera::WorldToScreen(tree.World[i]);
            const Vec2 b = Camera::WorldToScreen(tree.World[static_cast<size_t>(parent)]);
            if (!a.IsFinite() || !b.IsFinite()) continue;

            canvas->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, b.y), color, lineWidth);
        }
    }

    // ---- 灵动岛: 独立绘制 ----
    // 不依赖相机、不依赖 ESP 的早退条件, 所以加载页也能显示。
    // 人数统计自己算, 不复用 DrawPlayers 里的局部变量 ——
    // 那两个变量只在函数内部有效, 而且相机没就绪时根本不会执行到。
    void DrawIsland(ImDrawList *canvas) {
        if (canvas == nullptr) return;
        if (!ConfigManager::Current.PlayerCount) return;

        // 尺寸按屏幕宽度自适应。用 1440 做基准 (而不是 1080):
        // 2K 屏上尺寸更收敛, 不会大到挡住画面。上限 1.5 兜底。
        DynamicIsland::g_scale =
            (abs_ScreenX > 0)
                ? std::clamp(static_cast<float>(abs_ScreenX) / 1440.0f,
                             0.75f, 1.5f)
                : 1.0f;

        DynamicIsland::Data island;

        // 没有附加游戏时只画空岛, 显示 sxnb。
        if (Game::IsAttached() && dr != nullptr) {
            const std::vector<uint64_t> &players = Game::Players();
            const uint64_t selfPawn = static_cast<uint64_t>(MySelf);

            // 节流: 500ms 统计一次。这个数字变化很慢, 没必要每帧扫。
            static uint64_t lastScanMs = 0;
            static int cachedBots = 0;
            static int cachedHumans = 0;
            static int cachedRemaining = 0;

            const uint64_t nowMs = NowMs();
            if (nowMs - lastScanMs > 500) {
                lastScanMs = nowMs;
                cachedBots = 0;
                cachedHumans = 0;
                cachedRemaining = 0;

                for (uint64_t pawn : players) {
                    if (pawn == 0 || pawn == selfPawn) continue;

                    Player::Entity e;
                    if (!Player::ReadEntity(dr, pawn, e, false)) {
                        if (!Player::BuildEntityFromBones(dr, pawn, e)) continue;
                    }
                    if (e.WorldLocation.IsZero()) continue;
                    if (e.IsDead) continue;

                    // 真人判定: 有 PlayerState 且不是 AI。
                    // 训练场假人/隐藏人偶没有 PlayerState, 全部归到人机一侧。
                    const bool isHuman = (e.PlayerState != 0) && !e.IsAI;

                    if (isHuman) {
                        ++cachedHumans;
                        // 剩余真人: 360 度、不限距离, 所以这里直接累加,
                        // 不做任何朝向/距离过滤。
                        ++cachedRemaining;
                    } else {
                        ++cachedBots;
                    }
                }
            }

            island.Bots = cachedBots;
            island.Humans = cachedHumans;
            island.Remaining = cachedRemaining;
        }

        DynamicIsland::Draw(canvas, static_cast<float>(abs_ScreenX), 90.0f,
                            island);
    }

    void DrawPlayers(ImDrawList *canvas) {
        if (canvas == nullptr || !Game::IsAttached()) return;
        if (!Camera::IsReady()) return;

        Config &settings = ConfigManager::Current;

        VisiblePlayers = 0;
        AimedBonePoint = AimedBone{};

        const std::vector<uint64_t> &players = Game::Players();

        const uint64_t selfPawn = static_cast<uint64_t>(MySelf);

        if (players.empty()) {
            return;
        }

        // 自身队伍
        int localTeam = -1;
        if (selfPawn != 0) {
            uint64_t teamComp = 0;
            if (dr->Read(selfPawn + Offset::TeamComp, teamComp) &&
                Player::IsValidPointer(teamComp)) {
                int32_t team = -1;
                if (dr->Read(teamComp + Offset::Team_TeamID, team)) {
                    localTeam = team;
                }
            }
        }

        Vec3 selfLocation = Camera::Current.Location;
        if (selfPawn != 0) {
            Player::Entity selfEntity;
            if (Player::ReadEntity(dr, selfPawn, selfEntity, false)) {
                selfLocation = selfEntity.WorldLocation;
            }
        }

        Player::Entity entity;
        Skeleton::RawBones bones;
        Skeleton::Pose pose;

        int humanCount = 0;
        int botCount = 0;
        // 灵动岛用: 只统计"真正画出来"的数量。
        // humanCount/botCount 在过滤之前就加了, 所以不能直接拿来显示。
        int drawnHumans = 0;
        int drawnBots = 0;

        for (uint64_t pawn : players) {
            if (pawn == selfPawn) continue;

            // 1) 轻量字段: 坐标 / 胶囊 / 骨骼组件
            bool haveEntity = Player::ReadEntity(dr, pawn, entity, false);
            // 根组件/坐标读不到时用 Mesh 的 ComponentToWorld 兜底,
            // 否则训练场假人、部分人机会整类消失 (之前只扫 PlayerArray,
            // 现在 Actor 兜底补进来的人也可能走不到这里)。
            if (!haveEntity) {
                haveEntity = Player::BuildEntityFromBones(dr, pawn, entity);
            }

            if (!haveEntity) continue;

            float distance = Vec3::Distance(entity.WorldLocation, selfLocation) *
                             Offset::UnitToMeter;
            if (distance > 500.0f) continue;

            Vec2 rootScreen;
            if (!Camera::WorldToScreen(entity.WorldLocation, rootScreen)) continue;

            // 2) 骨骼: 有骨骼就用骨骼包围盒定框, 方框和骨架共用一份坐标,
            //    这样无论模型怎么摆, 骨架都不会跑到框外面。
            const bool wantBones = settings.Skeleton || settings.BoneIndexes;
            bool haveBones = false;
            Skeleton::BoneTree boneTree;
            bool haveTree = false;
            if (wantBones && entity.HasMesh()) {
                haveBones =
                    Skeleton::ReadRawBones(dr, entity.Mesh, entity.WorldLocation,
                                           bones);

                // 关键一步: 先判骨骼数组是"世界坐标"还是"组件局部坐标"。
                // 直接拿局部坐标当世界坐标用, 屏幕上的线就会到处乱飞 ——
                // 这是原来骨骼错乱的主因。
                if (haveBones) {
                    const float halfH = EntityHeight(entity) * 0.5f;
                    if (!Skeleton::NormalizeBones(bones, entity.WorldLocation,
                                                  halfH)) {
                        haveBones = false;
                    }
                }

                if (haveBones) {
                    // 数据源给的骨架可能整体缩放/偏移 (实测只盖住下半身),
                    // 这里整体重映射到角色框里: 脚对框底、头对框顶、横向对中轴。
                    // 方框继续用胶囊坐标, 骨架贴进同一个框。
                    static uint64_t lastBoneLogMs = 0;
                    const uint64_t boneNow = NowMs();
                    if (boneNow - lastBoneLogMs > 3000) {
                        lastBoneLogMs = boneNow;
                        float lowZ = bones.World[0].z;
                        float highZ = bones.World[0].z;
                        for (const Vec3 &point : bones.World) {
                            lowZ = std::min(lowZ, point.z);
                            highZ = std::max(highZ, point.z);
                        }
                        __android_log_print(
                            ANDROID_LOG_INFO, "DFM_BONE",
                            "count=%zu sel=%d z=[%.0f,%.0f] root=(%.0f,%.0f,%.0f) capH=%.0f",
                            bones.World.size(), bones.Selector, lowZ, highZ,
                            entity.WorldLocation.x, entity.WorldLocation.y,
                            entity.WorldLocation.z, entity.CapsuleHalfHeight);
                    }
                    Skeleton::FitBonesToCapsule(
                        bones, entity.WorldLocation, EntityHeight(entity) * 0.5f);

                    // 走拓扑连线: 用 s12 §七 的 Reference bone array 拿真实父子关系。
                    // 这条链在 SkeletalMesh 资源上, 是烘焙好的静态骨架定义,
                    // 不随姿态变化, 所以连出来的线永远是同一副骨架。
                    static Skeleton::ParentScanResult cachedScan{};
                    static uint64_t cachedScanMs = 0;

                    haveTree = false;

                    // 读一次就够: 骨架定义在同一角色模型上是恒定的。
                    // 换模型(不同干员)时骨骼数会变, 所以发现数量对不上就重新读。
                    const bool needRead =
                        cachedScan.Count == 0 ||
                        static_cast<size_t>(cachedScan.Count) != bones.World.size() ||
                        boneNow - cachedScanMs > 30000;
                    if (needRead) {
                        cachedScanMs = boneNow;
                        cachedScan = Skeleton::ParentScanResult{};
                        Skeleton::ReadParentIndex(dr, entity.Mesh, cachedScan);
                    }

                    if (cachedScan.Count > 0) {
                        haveTree = Skeleton::BuildBoneTreeFromParent(
                            dr, bones, cachedScan, boneTree);
                        if (haveTree) {
                            haveTree = Skeleton::ValidateBoneTree(
                                boneTree, EntityHeight(entity) * 0.5f);
                        }
                    }

                    // Reference bone array 不可用时才退回残差反推
                    if (!haveTree) {
                        haveTree = Skeleton::BuildBoneTree(
                            bones, EntityHeight(entity) * 0.5f, boneTree);
                        if (haveTree) {
                            haveTree = Skeleton::ValidateBoneTree(
                                boneTree, EntityHeight(entity) * 0.5f);
                        }
                    }

                    static uint64_t lastTreeLogMs = 0;
                    if (boneNow - lastTreeLogMs > 3000) {
                        lastTreeLogMs = boneNow;
                        int linked = 0;
                        for (int p : boneTree.Parent) {
                            if (p >= 0) ++linked;
                        }
                        // 根骨高度比: 0 是脚底, 1 是头顶。健康值应该在 0.5 附近
                        // (骨盆)。接近 0 说明又选到脚了, 接近 1 说明选到头顶了。
                        float rootRel = -1.0f;
                        if (boneTree.RootIndex >= 0 &&
                            static_cast<size_t>(boneTree.RootIndex) <
                                boneTree.World.size()) {
                            float zLow = boneTree.World[0].z;
                            float zHigh = boneTree.World[0].z;
                            for (const Vec3 &p : boneTree.World) {
                                if (!p.IsFinite()) continue;
                                zLow = std::min(zLow, p.z);
                                zHigh = std::max(zHigh, p.z);
                            }
                            const float span = zHigh - zLow;
                            if (span > 1.0f) {
                                rootRel =
                                    (boneTree.World[static_cast<size_t>(
                                         boneTree.RootIndex)]
                                         .z -
                                     zLow) /
                                    span;
                            }
                        }
                        __android_log_print(
                            ANDROID_LOG_INFO, "DFM_BONE",
                            "tree ok=%d src=%s linked=%d/%zu root=%d rootRel=%.2f refBones=%d sm=0x%llx",
                            haveTree ? 1 : 0,
                            cachedScan.Count > 0 ? "refskel" : "residual",
                            linked, boneTree.Parent.size(), boneTree.RootIndex,
                            rootRel, cachedScan.Count,
                            static_cast<unsigned long long>(cachedScan.SkeletalMesh));
                    }
                }
            }

            Vec2 min;
            Vec2 max;
            if (!CalcBox(entity, rootScreen, min, max)) continue;

            // 2) 重字段: 只对屏幕内的玩家读, 省 ioctl
            Player::ReadDetail(dr, entity);

            // 真人: 有 PlayerState 且不是 AI。名字读不到不影响身份判定 ——
            // 之前把 HasName 也算成条件, PS 名字解析一失败, 所有真人都会
            // 掉进人机分支, 画出来就是白色 bot 框。
            const bool isHuman = entity.PlayerState != 0 && !entity.IsAI;
            if (isHuman) {
                ++humanCount;
            } else {
                ++botCount;
            }

            if (settings.IgnoreDead && entity.IsDead) continue;
            // 忽略人机 = 只显示真人 (训练假人没有 AI 标志, 靠真人判定过滤)
            if (settings.IgnoreAI && !isHuman) continue;
            if (settings.IgnoreTeam && localTeam >= 0 &&
                entity.TeamId == localTeam) {
                continue;
            }

            // 真人: 有 PlayerState、有名字、不是人机; 训练场假人三条都不满足
            const ImU32 color = isHuman ? IM_COL32(255, 64, 64, 255)
                                        : IM_COL32(255, 255, 255, 255);

            if (isHuman) {
                if (settings.Box)
                    DrawBox(canvas, min, max, color, BoxLineWidth());

                if (settings.Snapline) {
                    canvas->AddLine(ImVec2(px, 120.0f),
                                    ImVec2(rootScreen.x, min.y), color,
                                    LineWidth());
                }

                // 血量: 上限读不到也要显示当前值; 连当前值都没有就写「血量未知」。
                const bool healthKnown =
                    entity.Health > 0.5f || entity.MaxHealth > 1.0f;
                float ratio = 0.0f;
                if (entity.MaxHealth > 1.0f) {
                    ratio = std::clamp(entity.Health / entity.MaxHealth, 0.0f,
                                       1.0f);
                } else if (entity.Health > 0.0f) {
                    ratio = 1.0f; // 只有当前值, 血条按满格画
                }

                const bool showBar = settings.HealthBar;
                const bool barOnTop = (settings.HealthBarPos == 1);

                // 侧面(默认): 贴在方框左侧的竖向条, 高度和方框一致。
                // 上方: 横在方框顶边的横向条。
                float barW = 0.0f, barH = 0.0f;
                float barX = 0.0f, barTop = 0.0f, barBottom = 0.0f;

                if (barOnTop) {
                    barW = max.x - min.x;
                    barH = std::clamp((max.y - min.y) * 0.022f, 3.0f, 6.0f);
                    barX = min.x;
                    barTop = min.y - barH - 3.0f;
                    barBottom = barTop + barH;
                } else {
                    barW = std::clamp((max.x - min.x) * 0.055f, 3.0f, 6.0f);
                    barX = min.x - barW - 2.0f;
                    barTop = min.y;
                    barBottom = max.y;
                    barH = barBottom - barTop;
                }

                if (showBar && barH > 4.0f) {
                    canvas->AddRectFilled(
                        ImVec2(barX, barTop), ImVec2(barX + barW, barBottom),
                        IM_COL32(0, 0, 0, 150), barH * 0.5f);
                    if (healthKnown && ratio > 0.0f) {
                        if (barOnTop) {
                            // 横向: 从左往右长
                            canvas->AddRectFilled(
                                ImVec2(barX, barTop),
                                ImVec2(barX + barW * ratio, barBottom),
                                TeamBarColor(entity.TeamId), barH * 0.5f);
                        } else {
                            // 竖向: 从下往上长, 和游戏内血条方向一致
                            const float fillH = barH * ratio;
                            canvas->AddRectFilled(
                                ImVec2(barX, barBottom - fillH),
                                ImVec2(barX + barW, barBottom),
                                TeamBarColor(entity.TeamId), barW * 0.5f);
                        }
                    }

                    char hpText[32];
                    if (entity.MaxHealth > 1.0f) {
                        snprintf(hpText, sizeof(hpText), "%.0f/%.0f",
                                 entity.Health, entity.MaxHealth);
                    } else if (entity.Health > 0.0f) {
                        snprintf(hpText, sizeof(hpText), "%.0f", entity.Health);
                    } else {
                        snprintf(hpText, sizeof(hpText), "血量未知");
                    }
                    const ImVec2 hpSize = ImGui::CalcTextSize(hpText);
                    if (barOnTop) {
                        // 数值贴在横条右端上方
                        canvas->AddText(
                            ImVec2(barX + barW + 3.0f,
                                   barTop - (hpSize.y - barH) * 0.5f),
                            IM_COL32(255, 255, 255, 240), hpText);
                    } else {
                        // 数值贴在竖条右侧、垂直居中
                        canvas->AddText(
                            ImVec2(barX + barW + 3.0f,
                                   barTop + (barH - hpSize.y) * 0.5f),
                            IM_COL32(255, 255, 255, 240), hpText);
                    }
                }

                // ---- 文字摆放 ----
                // 位置全部走 AnchorPos: 配置里存的是相对方框的百分比,
                // 用户在预览窗拖动时改的就是这些值, 实际绘制跟着走。
                // extraY 用来在多行文字之间堆叠, 不破坏用户设定的基准点。
                float stackY = 0.0f;

                if (settings.Name && !entity.Name.empty()) {
                    DrawText(canvas,
                             AnchorPos(min, max, settings.NameX, settings.NameY,
                                       stackY),
                             color, entity.Name.c_str(), 16.0f);
                    stackY -= 18.0f;
                }

                if (settings.Operator) {
                    const bool known = !entity.HeroName.empty();
                    DrawText(canvas,
                             AnchorPos(min, max, settings.HeroX, settings.HeroY,
                                       stackY),
                             known ? IM_COL32(190, 150, 255, 255)
                                   : IM_COL32(150, 140, 165, 220),
                             known ? entity.HeroName.c_str() : "未知干员",
                             16.0f);
                    stackY -= 18.0f;
                }

                if (settings.Weapon) {
                    const bool known = !entity.WeaponName.empty();
                    DrawText(canvas,
                             AnchorPos(min, max, settings.WeaponX,
                                       settings.WeaponY, stackY),
                             known ? IM_COL32(255, 200, 120, 255)
                                   : IM_COL32(165, 150, 130, 220),
                             known ? entity.WeaponName.c_str() : "未知武器",
                             16.0f);
                }

                if (settings.Armor) {
                    // 格式: [4]头[4]甲
                    //   都有 -> [4]头[4]甲
                    //   只有一样 -> [4]头[无]甲 / [无]头[4]甲
                    //   都没有 -> 单个「无」
                    char buffer[64];
                    const bool hasHead = entity.HeadLevel > 0;
                    const bool hasBody = entity.BodyLevel > 0;
                    if (!hasHead && !hasBody) {
                        snprintf(buffer, sizeof(buffer), "无");
                    } else if (hasHead && hasBody) {
                        snprintf(buffer, sizeof(buffer), "[%d]头[%d]甲",
                                 entity.HeadLevel, entity.BodyLevel);
                    } else if (hasHead) {
                        snprintf(buffer, sizeof(buffer), "[%d]头[无]甲",
                                 entity.HeadLevel);
                    } else {
                        snprintf(buffer, sizeof(buffer), "[无]头[%d]甲",
                                 entity.BodyLevel);
                    }

                    // 头甲默认靠方框右上, 右对齐(右边缘贴方框右边)
                    const ImVec2 armorBase = AnchorPos(min, max, settings.ArmorX,
                                                       settings.ArmorY);
                    const ImVec2 armorSize =
                        ImGui::CalcTextSize(buffer);
                    const float armorX = armorBase.x - armorSize.x *
                                         ((float)settings.ArmorX / 100.0f);
                    DrawText(canvas, ImVec2(armorX, armorBase.y),
                             IM_COL32(130, 200, 255, 255), buffer, 16.0f);
                }

                if (settings.Distance) {
                    char buffer[48];
                    snprintf(buffer, sizeof(buffer), "%.0f m", distance);
                    // 默认在方框正下方正中: X=50 时按文字宽度居中
                    const ImVec2 distBase = AnchorPos(min, max, settings.DistanceX,
                                                      settings.DistanceY);
                    const ImVec2 distSize = ImGui::CalcTextSize(buffer);
                    const float distX = distBase.x - distSize.x *
                                        ((float)settings.DistanceX / 100.0f);
                    DrawText(canvas, ImVec2(distX, distBase.y),
                             IM_COL32(220, 220, 220, 255), buffer, 16.0f);
                }

                // ---- 名字与头甲之间的竖线分隔 ----
                // 只在两者都开启时才画, 否则一条孤零零的线没意义。
                if (settings.Name && !entity.Name.empty() && settings.Armor) {
                    const ImVec2 nameBase = AnchorPos(min, max, settings.NameX,
                                                      settings.NameY, stackY + 18.0f);
                    const float nameW = ImGui::CalcTextSize(entity.Name.c_str()).x;
                    const float midX = (nameBase.x + nameW + max.x) * 0.5f;
                    const float lineTop = nameBase.y + 1.0f;
                    const float lineBot = nameBase.y + 15.0f;
                    canvas->AddLine(ImVec2(midX, lineTop), ImVec2(midX, lineBot),
                                    IM_COL32(200, 200, 200, 130), 1.2f);
                }

                if (entity.KnockedDown) {
                    DrawText(canvas, ImVec2(min.x, max.y + 20.0f),
                             IM_COL32(255, 120, 0, 255), "倒地", 16.0f);
                }

                if (entity.IsFiring && settings.ShowFiring) {
                    DrawText(canvas, ImVec2(max.x + 4.0f, min.y + 16.0f),
                             IM_COL32(255, 60, 60, 255), "开火", 16.0f);
                }
            } else if (settings.BotBox) {
                // 人机盒子：白色，和真人同一个线宽
                DrawBox(canvas, min, max, color, BoxLineWidth());
            }

            // 骨骼: 真人红色, 人机白色。上面已经读过并用来定框, 这里只负责画。
            if (haveBones) {
                if (settings.BoneIndexes) {
                    // 索引标注: 每个骨骼点旁边写编号, 方便手动索引校准
                    char indexText[16];
                    for (size_t b = 0; b < bones.World.size(); ++b) {
                        const Vec2 point = Camera::WorldToScreen(bones.World[b]);
                        if (!point.IsFinite()) continue;
                        if (point.x < 0.0f || point.y < 0.0f) continue;

                        canvas->AddCircleFilled(ImVec2(point.x, point.y), 2.5f,
                                                IM_COL32(0, 255, 255, 180), 6);
                        snprintf(indexText, sizeof(indexText), "%zu", b);
                        canvas->AddText(ImVec2(point.x + 3.0f, point.y - 6.0f),
                                        IM_COL32(0, 255, 255, 210), indexText);
                    }
                }

                if (settings.Skeleton) {
                    if (haveTree) {
                        // 首选: 按真实骨骼拓扑连线。姿势怎么变都不会串位。
                        DrawBoneTree(canvas, boneTree, color, BoneLineWidth());
                    } else {
                        // 兜底: 拓扑反推失败时才退回"按高度带猜部位"。
                        for (int k = 0; k < Skeleton::KeyCount; ++k) {
                            Skeleton::ManualBones[k] =
                                settings.BoneSource == 1 ? settings.ManualBones[k]
                                                         : -1;
                        }
                        Skeleton::BuildPose(bones, entity.WorldLocation,
                                            entity.CapsuleHalfHeight,
                                            entity.Facing.Yaw, pose);
                        const float headSpan = max.y - min.y;
                        const float headRadius = std::clamp(
                            headSpan * 0.06f, 1.2f,
                            std::max(1.2f, headSpan * 0.12f));
                        if (pose.Valid) {
                            DrawSkeleton(canvas, pose, color, headRadius);
                        }
                    }
                }
            }

            // 分类计数: 这里才是"真的画了一帧"的位置, 所有过滤都过了。
            if (isHuman) {
                ++drawnHumans;
            } else {
                ++drawnBots;
            }
            ++VisiblePlayers;
        }

        // 实机排查用: human 恒为 0 说明 PlayerState / bIsPlayerAI 偏移不对,
        // bot 恒为 0 说明人机没进列表(看 DFM_DIAG 的 players 数量)。
        static uint64_t lastDiagMs = 0;
        const uint64_t diagNow = NowMs();
        if (diagNow - lastDiagMs > 2000) {
            lastDiagMs = diagNow;
            __android_log_print(
                ANDROID_LOG_INFO, "DFM_DIAG",
                "esp total=%zu human=%d bot=%d visible=%d selfTeam=%d",
                players.size(), humanCount, botCount, VisiblePlayers,
                localTeam);
        }

        // 灵动岛已经移到 DrawIsland 里独立绘制, 这里不再重复画。
    }

    void DrawLoot(ImDrawList *canvas) {
        if (canvas == nullptr || !Camera::IsReady()) return;
        if (!ConfigManager::Current.Loot) return;

        VisibleLoots = 0;

        for (const LootItem &item : LootItems) {
            Vec2 screen;
            if (!Camera::WorldToScreen(item.World, screen)) continue;
            if (screen.x < 0.0f || screen.y < 0.0f) continue;
            if (screen.x > static_cast<float>(abs_ScreenX) ||
                screen.y > static_cast<float>(abs_ScreenY)) {
                continue;
            }

            const Vec3 origin =
                SelfLocation.IsZero() ? Camera::Current.Location : SelfLocation;
            const float distance =
                Vec3::Distance(item.World, origin) * Offset::UnitToMeter;

            std::string line;
            if (ConfigManager::Current.LootShowName) line = item.Name;

            if (ConfigManager::Current.LootShowPrice && item.PriceKnown) {
                char buffer[64];
                snprintf(buffer, sizeof(buffer), "%s%d",
                         line.empty() ? "" : "  ", item.Price);
                line += buffer;
            }
            if (ConfigManager::Current.LootShowDistance) {
                char buffer[48];
                snprintf(buffer, sizeof(buffer), "%s%.0fm",
                         line.empty() ? "" : "  ", distance);
                line += buffer;
            }
            if (line.empty()) line = item.IdName;

            canvas->AddCircleFilled(ImVec2(screen.x, screen.y), 4.0f,
                                    LootColor, 8);
            canvas->AddText(ImVec2(screen.x + 8.0f, screen.y - 8.0f), LootColor,
                            line.c_str());

            ++VisibleLoots;
        }
    }
}

namespace UI {

    void Layout_tick_UI(bool *main_thread_flag) {
        GlassMenu::Draw(main_thread_flag);

        // 摆放预览窗: 菜单画完之后再画, 让它盖在菜单之上。
        // 只在「绘制 -> 设置」子页出现。
        GlassMenu::DrawPreviewWindow(GlassMenu::Visible(),
                                     GlassMenu::OnDrawSettingsTab());
    }
}