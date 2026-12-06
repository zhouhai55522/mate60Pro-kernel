#pragma once

#include <cstdint>

#include "memory.h"

// 三角洲行动 (com.tencent.tmgp.dfm)
// 数据来源: (国服)三角洲行动数据.h  游戏版本 1.201.37119.49
// 规则: 全局地址相对 libUE4 基址; 链中指针字段先解引用, 内联结构字段仅相加。
namespace Offset {

    constexpr const char *ProcessName = "com.tencent.tmgp.dfm"; // 三角洲行动
    constexpr const char *ModuleName = "libUE4.so";             // 游戏逻辑模块

    // ---- 全局 ----
    constexpr uintptr_t GEngine = 0x2045BCB0;      // UEngine*
    constexpr uintptr_t GNamePool = 0x200F7D00;    // FNamePool 本体地址
    constexpr uintptr_t GObjectArray = 0x2011EB58; // TUObjectArray
    constexpr uintptr_t GUObjectArray = 0x2011EB48; // FUObjectArray (s12 核对)
    constexpr uintptr_t GWorld = 0x204601F0;       // UWorld*

    // FUObjectArray 内部：+0x10 为内嵌 TUObjectArray
    constexpr uintptr_t ObjArray_TU = 0x10;
    constexpr uintptr_t ObjArray_Objects = 0x00;   // 块表指针
    constexpr uintptr_t ObjArray_NumElements = 0x0C;
    constexpr int ObjArray_ChunkSize = 0x10000;    // 每块对象数
    constexpr uintptr_t ObjArray_ItemSize = 0x18;  // FUObjectItem 跨度

    // ---- 世界 ----
    constexpr uintptr_t WorldPersistentLevel = 0xF8;
    constexpr uintptr_t WorldGameState = 0x140;
    constexpr uintptr_t WorldOwningGameInstance = 0x190;

    // ULevel: Actors (TArray)
    constexpr uintptr_t LevelActors = 0x98;
    constexpr uintptr_t LevelActorsCount = 0xA0;

    // AGameStateBase: PlayerArray (TArray<APlayerState*>)
    constexpr uintptr_t GameStatePlayerArray = 0x388;
    constexpr uintptr_t GameStatePlayerArrayCount = 0x390;

    // APlayerState: PawnPrivate
    constexpr uintptr_t PlayerStatePawn = 0x3F8;

    // UGameInstance: LocalPlayers (TArray<ULocalPlayer*>), 数据指针在 +0x38
    constexpr uintptr_t GameInstanceLocalPlayers = 0x38;
    constexpr uintptr_t LocalPlayerController = 0x30;

    // ---- PlayerController ----
    constexpr uintptr_t PC_AcknowledgedPawn = 0x3F0;
    constexpr uintptr_t PC_CameraManager = 0x408;

    // ---- PlayerCameraManager (1.201.37119.49) ----
    constexpr uintptr_t CameraLocation = 0x3810; // 相机位置
    constexpr uintptr_t CameraRotation = 0x3820; // 相机旋转 (Pitch/Yaw/Roll)
    constexpr uintptr_t CameraFov = 0x382C;      // FOV
    constexpr uintptr_t CameraYawCache = 0x3800; // 备用 Yaw
    // 旧版本相机偏移, 新偏移读不到时兜底
    constexpr uintptr_t CameraLocationOld = 0x2DB0;
    constexpr uintptr_t CameraRotationOld = 0x2DC0;
    constexpr uintptr_t CameraFovOld = 0x2DCC;

    // ---- Actor ----
    inline uintptr_t RootComponent = 0x180;  // 可被实机自检修正
    inline uintptr_t RelativeLocation = 0x220;   // 根组件世界坐标 (可自检修正)
    constexpr uintptr_t RelativeRotation = 0x178;
    constexpr uintptr_t Mesh = 0x3D0;               // USkeletalMeshComponent*
    constexpr uintptr_t CapsuleComponent = 0x3E0;
    constexpr uintptr_t CapsuleHalfHeight = 0x5C0;
    constexpr uintptr_t CapsuleRadius = 0x5C4;

    // ---- Character ----
    constexpr uintptr_t PlayerState = 0x390;
    constexpr uintptr_t HealthComp = 0x10E8;    // GPHealthDataComponent*
    constexpr uintptr_t TeamComp = 0x10F0;      // GPTeamComponent*
    constexpr uintptr_t Blackboard = 0x1048;    // GPBlackboardComponent*
    constexpr uintptr_t CacheCurWeapon = 0x1808; // 当前武器对象
    constexpr uintptr_t EquipComp = 0x25A0;     // CharacterEquipComponentCache

    // ---- PlayerState ----
    constexpr uintptr_t PS_PlayerName = 0x470;  // FString, s12 全数据核对
    constexpr uintptr_t PS_PlayerNameOld = 0x378; // 旧版名字偏移, 仅兜底
    constexpr uintptr_t PS_bDead = 0x4AC;       // bool

    // ---- Character 内联字段 (1.201.37119.49) ----
    constexpr uintptr_t bIsKnockedDown = 0xE84; // 倒地 bool
    constexpr uintptr_t bIsPlayerAI = 0xE88;    // 干员人机 bool

    // ---- TeamComponent ----
    constexpr uintptr_t Team_TeamID = 0x108;
    constexpr uintptr_t Team_CampId = 0x10C;

    // ---- Blackboard (pawn+0x1048) ----
    constexpr uintptr_t BB_bIsInADS = 0x37A;
    constexpr uintptr_t BB_WeaponPtr = 0x5A8;

    // ---- 开火状态 (pawn+0x1358 -> +0x108) ----
    constexpr uintptr_t FireComp = 0x1358;
    constexpr uintptr_t FireComp_bIsFiring = 0x108;

    // ---- HealthSet (GPAttributeSetHealth, 内联在 HealthComp+0x280) ----
    constexpr uintptr_t HealthSet = 0x280;
    constexpr uintptr_t Health_Current = 0x3C;     // Health + CurrentValue(0xC)
    constexpr uintptr_t Health_Max = 0x54;         // MaxHealth + CurrentValue(0xC)
    constexpr uintptr_t Health_HeadAttr = 0x9C;    // 头盔属性值
    constexpr uintptr_t Health_BodyAttr = 0x74;    // 护甲属性值
    constexpr uintptr_t Health_IsAlive = 0x128 + 0xC;

    // ---- 武器 (pawn+0x1048 -> +0x5A8 -> 武器对象) ----
    constexpr uintptr_t Weapon_ItemID = 0x838;
    constexpr uintptr_t Weapon_Ammo = 0x1280 + 0x48;
    constexpr uintptr_t Weapon_AmmoMax = 0x1280 + 0x58;

    // ---- 装备 (CharacterEquipComponent) ----
    constexpr uintptr_t Equip_EquipmentArray = 0x1D8; // EquipmentInfoArray
    constexpr uintptr_t Equip_ArmorArray = 0x1E8;      // EquipedArmorInfoArray
    constexpr uintptr_t Equip_ItemMap = 0x1F8;
    constexpr uintptr_t Equip_LvMap = 0x408;

    constexpr uintptr_t EquipInfo_Stride = 0x30;
    constexpr uintptr_t EquipInfo_ItemID = 0x0;
    constexpr uintptr_t EquipInfo_Durability = 0x18;
    constexpr uintptr_t EquipInfo_MaxDurability = 0x1C;

    constexpr uintptr_t ArmorInfo_Stride = 0x88;
    constexpr uintptr_t ArmorInfo_Type = 0x0;
    constexpr uintptr_t ArmorInfo_ItemID = 0x8;
    constexpr uintptr_t ArmorInfo_Durability = 0x20;
    constexpr uintptr_t ArmorInfo_MaxDurability = 0x24;
    constexpr uintptr_t ArmorInfo_Level = 0x80; // ArmorLevel

    // EEquipmentType (s12 全数据): None=0 头盔=1 耳机=2 面罩=3 臂章=4
    // 护甲=5 眼镜=6 胸挂=7 背包=8 安全箱=9 工具=10 鞋=11 钥匙链=12
    // 注意: 这是"装备槽位枚举", 和 EAttachPosition(Attach_Bag=108) 不是一套。
    constexpr int32_t EquipType_None = 0;
    constexpr int32_t EquipType_Helmet = 1;
    constexpr int32_t EquipType_BreastPlate = 5;

    constexpr int MaxEquipSlots = 12;

    // ---- 物资 (InventoryPickup) ----
    constexpr uintptr_t Pickup_ItemInfo = 0x1300;      // PickupItemInfo (内联)
    constexpr uintptr_t Pickup_InventoryIdName = 0x10B0; // FName
    constexpr uintptr_t ItemInfo_Category = 0x10;      // ItemID.Category
    constexpr uintptr_t ItemInfo_Sequence = 0x14;      // ItemID.Sequence
    constexpr uintptr_t ItemInfo_Count = 0x38;
    constexpr uintptr_t ItemInfo_Durability = 0x40;
    constexpr uintptr_t ItemInfo_DurabilityMax = 0x44;

    // ---- 骨骼 ----
    constexpr uintptr_t Mesh_ComponentToWorld = 0x210; // FTransform
    constexpr uintptr_t Mesh_BoneArrayBase = 0x730;    // TArray 头数组 (候选同时试 0x750)
    constexpr uintptr_t Mesh_BoneSelector = 0x794;     // int32, 0 或 1
    constexpr uintptr_t Mesh_BoneArrayStride = 0x10;   // 每个 TArray 头 0x10
    constexpr uintptr_t BoneStride = 0x30;             // 单个 FTransform 48 字节
    constexpr int BoneArraySlots = 2;
    constexpr int MaxBoneCount = 320;

    // ---- 骨骼拓扑 (s12 全数据 §七) ----
    // SkeletalMeshComponent+0x718 -> USkeletalMesh 资源
    //   资源+0x1C8 -> Reference bone array (数据指针), +0x1D0 -> 数量
    //   条目跨度 0x0C: 条目+0x00 是骨骼 FName, 条目+0x08 是父骨索引
    //
    // 这才是真正的父子关系来源。原来在 MeshComponent 上找 ParentIndex 是
    // 找错地方了 —— 那组 0x730/0x750 只是姿态变换, 里面没有父索引。
    constexpr uintptr_t Mesh_SkeletalMesh = 0x718;      // USkeletalMesh*
    constexpr uintptr_t SkeletalMesh_RefBones = 0x1C8;  // FMeshBoneInfo 数组数据指针
    constexpr uintptr_t SkeletalMesh_RefBoneCount = 0x1D0;
    constexpr uintptr_t RefBone_Stride = 0x0C;          // 条目跨度 12 字节
    constexpr uintptr_t RefBone_ParentOffset = 0x08;    // 父骨索引 (int32)
    constexpr uintptr_t RefBone_NameOffset = 0x00;      // FName

    // MasterPoseComponent 弱指针 / 主姿态骨索引映射
    constexpr uintptr_t Mesh_MasterPoseComponent = 0x744;
    constexpr uintptr_t Mesh_MasterBoneMap = 0x7B0;

    // ---- UObject ----
    constexpr uintptr_t ObjectClass = 0x8;  // UObject::ClassPrivate
    constexpr uintptr_t ObjectName = 0x1C;  // UObject::NamePrivate (FName)

    // ---- FNamePool ----
    constexpr uintptr_t NamePoolBlocks = 0x38;   // FNamePool::Blocks
    constexpr uint32_t NameEntryStride = 2;      // header 2 字节
    constexpr uint32_t NameBlockSize = 0x20000;  // 单块 128KB
    constexpr uint32_t NameMaxBlock = 512;
    constexpr uint32_t NameMaxLength = 1023;

    // ---- 指针合法性 ----
    constexpr uintptr_t MinValidPointer = 0x10000000ULL;
    constexpr uintptr_t MaxValidPointer = 0x10000000000ULL;
    constexpr uintptr_t MinModuleBase = 0x10000ULL;

    // ---- 世界单位 ----
    constexpr float UnitToMeter = 0.01f;         // UE 厘米 -> 米
    constexpr float MeterToUnit = 100.0f;
    constexpr float LootRangeDefault = 50.0f;    // 物资默认 50m

    // 沿链逐级"加偏移 + 解引用"
    template <size_t N>
    inline uintptr_t ReadChain(Reader *reader, uintptr_t start,
                               const uintptr_t (&chain)[N]) {
        if (reader == nullptr || start == 0) return 0;

        uintptr_t current = start;
        for (size_t i = 0; i < N; ++i) {
            uint64_t next = 0;
            if (!reader->Read(current + chain[i], next) || next == 0) return 0;
            current = static_cast<uintptr_t>(next);
        }
        return current;
    }

    template <size_t N>
    inline uintptr_t ReadFieldAddress(Reader *reader, uintptr_t start,
                                      const uintptr_t (&chain)[N]) {
        if (reader == nullptr || start == 0 || N == 0) return 0;

        uintptr_t current = start;
        for (size_t i = 0; i + 1 < N; ++i) {
            uint64_t next = 0;
            if (!reader->Read(current + chain[i], next) || next == 0) return 0;
            current = static_cast<uintptr_t>(next);
        }
        return current + chain[N - 1];
    }

    // 兼容内联结构 / 指针成员两种写法: 值像合法指针才解引用
    inline uintptr_t MaybeDeref(Reader *reader, uintptr_t address) {
        if (reader == nullptr || address == 0) return 0;
        uint64_t value = 0;
        if (!reader->Read(address, value)) return 0;
        if (value < MinValidPointer || value > MaxValidPointer) return address;
        return static_cast<uintptr_t>(value);
    }
}