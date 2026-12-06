#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "types.h"
#include "memory.h"
#include "offsets.h"
#include "names.h"
#include "bone.h"

namespace Player {

    struct ArmorSlot {
        int32_t Type = -1;
        int32_t Level = 0;
        int32_t Durability = 0;
        int32_t MaxDurability = 0;
        uint32_t ItemId = 0;
    };

    struct Entity {
        uint64_t Address = 0;      // Pawn
        uint64_t PlayerState = 0;
        uint64_t RootComponent = 0;
        uint64_t CapsuleComponent = 0;
        uint64_t Mesh = 0;

        Vec3 WorldLocation{};
        Rotator Facing{};
        float CapsuleHalfHeight = 90.0f;
        float CapsuleRadius = 40.0f;

        int32_t TeamId = -1;
        int32_t Camp = -1;

        bool IsAI = false;
        bool IsDead = false;
        bool KnockedDown = false;
        bool IsFiring = false;
        bool IsADS = false;

        float Health = 0.0f;
        float MaxHealth = 0.0f;

        int HeadLevel = 0;
        int BodyLevel = 0;
        float HeadAttr = 0.0f;
        float BodyAttr = 0.0f;

        // 武器号是 weapon+0x838 的 64 位值, 运行时是 11 位 ID, 超过 uint32。
        int64_t WeaponId = 0;
        std::string WeaponName;

        // 干员代号 (ii 表 2100654xxx / 白狐表 10007 这类), 由 ProbeHero
        // 标定偏移后读取。白狐外观 ID (88000000030) 走 HeroAppearance。
        int32_t HeroId = 0;
        int64_t HeroAppearance = 0;
        std::string HeroName;

        std::string Name;
        bool HasName = false;

        std::vector<ArmorSlot> Armors;

        bool HasRoot() const { return RootComponent != 0; }

        bool HasMesh() const { return Mesh != 0; }

        bool Alive() const { return !IsDead && Health > 0.0f; }

        float HeadZ() const {
            return WorldLocation.z + CapsuleHalfHeight * 2.0f;
        }
    };

    bool IsValidPointer(uint64_t address);

    // 只读位置/胶囊/骨骼组件 (轻量, 用于距离与投影过滤)
    bool ReadEntity(Reader *reader, uint64_t pawn, Entity &out, bool full);

    // 根坐标不可用时用骨骼包围盒兜底定位
    bool BuildEntityFromBones(Reader *reader, uint64_t pawn, Entity &out);

    // 用骨骼世界包围盒修正实体中心与身高, 让方框和骨架用同一份坐标。
    bool RefineFromBones(Entity &entity, const Skeleton::RawBones &bones);

    // 读名字/队伍/血量/黑board/武器/护甲 (重字段, 只对屏幕上可见的玩家调用)
    bool ReadDetail(Reader *reader, Entity &entity);

    bool ReadArmors(Reader *reader, uint64_t pawn, Entity &out);

    // 干员名标定: 在 PlayerState / Pawn 前段扫描干员代号, 命中后缓存偏移,
    // 之后每次直接读。只会对真人调用, 失败有冷却, 不会持续烧 ioctl。
    bool ProbeHero(Reader *reader, Entity &out);
}
