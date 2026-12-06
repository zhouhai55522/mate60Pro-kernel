#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "types.h"
#include "memory.h"
#include "offsets.h"

// UE4 FTransform: Quat(0x00) + Translation(0x10) + Scale3D(0x1C), 数组步长 0x30。
// 本结构 40 字节, 按 0x30 步长取前 40 字节, 字段偏移与 FTransform 一致。
struct BoneTransform {
    Quat Rotation;
    Vec3 Translation;
    Vec3 Scale3D;
};

namespace Skeleton {

    enum KeyIndex : int {
        KeyHead = 0,
        KeyChest,
        KeyPelvis,
        KeyLShoulder,
        KeyLElbow,
        KeyLWrist,
        KeyRShoulder,
        KeyRElbow,
        KeyRWrist,
        KeyLThigh,
        KeyLKnee,
        KeyLAnkle,
        KeyRThigh,
        KeyRKnee,
        KeyRAnkle,
        KeyCount
    };

    constexpr int LinkCount = 14;

    // 身体比例: 以 Pawn 根为脚底, 身高 = 2 * CapsuleHalfHeight
    struct BodyRatios {
        float Head = 0.955f;
        float Chest = 0.760f;
        float Pelvis = 0.545f;
        float Shoulder = 0.815f;
        float Elbow = 0.715f;
        float Wrist = 0.600f;
        float Thigh = 0.520f;
        float Knee = 0.290f;
        float Ankle = 0.060f;
        float ShoulderHalfWidth = 0.105f; // 相对身高
        float HipHalfWidth = 0.055f;
    };

    inline BodyRatios Ratios;

    // 手动骨骼索引覆盖: -1 表示该关键点用几何推导
    inline int ManualBones[KeyCount] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
    };

    inline constexpr const char *KeyNames[KeyCount] = {
        "头", "胸", "骨盆",
        "左肩", "左肘", "左手",
        "右肩", "右肘", "右手",
        "左大腿", "左膝", "左脚",
        "右大腿", "右膝", "右脚"
    };

    inline constexpr int Links[LinkCount][2] = {
        {KeyHead, KeyChest}, {KeyChest, KeyPelvis},
        {KeyChest, KeyLShoulder}, {KeyLShoulder, KeyLElbow},
        {KeyLElbow, KeyLWrist},
        {KeyChest, KeyRShoulder}, {KeyRShoulder, KeyRElbow},
        {KeyRElbow, KeyRWrist},
        {KeyPelvis, KeyLThigh}, {KeyLThigh, KeyLKnee},
        {KeyLKnee, KeyLAnkle},
        {KeyPelvis, KeyRThigh}, {KeyRThigh, KeyRKnee},
        {KeyRKnee, KeyRAnkle}
    };

    struct Pose {
        Vec3 Points[KeyCount]{};
        int Sources[KeyCount] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
        bool Valid = false;
        int BoneCount = 0;
        int Selector = -1;
    };

    struct RawBones {
        std::vector<BoneTransform> Local;
        std::vector<Vec3> World;
        Matrix ComponentMatrix{};
        int Selector = -1;
        bool Valid = false;
    };

    // 骨骼树: UE4 USkeletalMeshComponent 的 BoneSpaceTransforms 旁边一般有
    // int32 数组记录每个骨骼的父下标 (ParentIndex)。读到它就能按真实拓扑
    // 连骨头, 不会再出现「线接错人」。
    struct BoneTree {
        std::vector<int32_t> Parent;   // 每个骨骼的父下标, 根为 -1
        std::vector<Vec3> World;       // 已归一化的世界坐标(与 Parent 同索引)
        int RootIndex = -1;
        bool Valid = false;
    };

    // 读取 Mesh 的骨骼 TArray + ComponentToWorld。
    // root 用于判定数组是否是组件空间(而不是局部空间), 传 Vec3::Zero() 跳过校验。
    bool ReadRawBones(Reader *reader, uint64_t mesh, const Vec3 &root,
                      RawBones &out);

    // ---- 空间归一化 ----
    // UE4 的骨骼数组有可能是 ComponentSpace(已含组件变换)、也可能是
    // ComponentToWorld 反乘后的 LocalSpace, 还可能带 100 倍缩放。先判空间,
    // 再决定要不要乘 ComponentToWorld, 这样「局部坐标当世界坐标用」造成的
    // 整体乱飞就没了。
    enum class BoneSpace : int {
        Unknown = 0,
        World = 1,    // 已经是世界坐标, 直接用
        Local = 2,    // 组件局部坐标, 需要乘 ComponentToWorld
    };

    // 判定 bones.World 到底是哪种空间。root 是角色世界中心(胶囊中心)。
    // halfHeight 用来算允许的半径, 传 0 表示用骨架自身包围盒判断。
    BoneSpace DetectSpace(const RawBones &bones, const Vec3 &root,
                          float halfHeight);

    // 把 bones.World 修成「真·世界坐标」: 判空间 → 必要时乘矩阵 → 整体对齐。
    // 返回 true 表示数据可用。modify 会就地改 bones.World。
    bool NormalizeBones(RawBones &bones, const Vec3 &root, float halfHeight);

    // ---- 按拓扑连线(首选方案) ----
    // 从 RawBones 里推出骨骼父子关系。UE4 的 ComponentSpaceTransforms 数组
    // 里没有父下标, 但 Local 变换是相对父骨骼的, 所以可以用「世界坐标距离
    // + 变换链一致性」反推: 对每个骨骼, 在比它更靠近根(更靠近骨盆中心)的
    // 骨骼中找 Local 变换能对上的那个。
    //
    // 这个反推不完美, 但比"按高度带猜部位"稳得多: 得到的是真实的骨-骨连接,
    // 姿态怎么变都不会串, 最多是根节点选错让整棵树多连一两根线。
    bool BuildBoneTree(const RawBones &bones, float halfHeight, BoneTree &out);

    // 判断骨骼树是否可信(根唯一、平均链长合理、没有环)。
    bool ValidateBoneTree(const BoneTree &tree, float halfHeight);

    // ---- 真实父索引 ----
    // 数据来源是 s12 全数据 §七:
    //   MeshComponent + 0x718  -> USkeletalMesh
    //   SkeletalMesh + 0x1C8   -> FMeshBoneInfo 数组数据指针
    //   SkeletalMesh + 0x1D0   -> 骨骼数量
    //   条目跨度 0x0C, 条目 +0x00 是 FName, 条目 +0x08 是父骨索引
    //
    // 这条链拿到的是 FReferenceSkeleton, 是编译器烘焙进资源的静态骨架定义,
    // 无论角色摆什么姿势都不会变 —— 这正是我们需要的。
    struct ParentScanResult {
        uint64_t SkeletalMesh = 0;   // USkeletalMesh 对象地址
        uint64_t Data = 0;           // FMeshBoneInfo 数组数据地址
        int32_t Count = 0;
        int32_t RootIndex = -1;
    };

    // 按 s12 偏移直读真实父索引。成功返回 true。
    bool ReadParentIndex(Reader *reader, uint64_t mesh, ParentScanResult &out);

    // 用读到父索引填 BoneTree(需要 RawBones 提供世界坐标)。
    // 要求父索引数量与变换数量一致, 否则不匹配(姿态数组可能只包含
    // 部分骨骼或者顺序不同)。
    bool BuildBoneTreeFromParent(Reader *reader, const RawBones &bones,
                                 const ParentScanResult &scan, BoneTree &out);

    // 用"理论位置 -> 最近真实骨骼"的方式推导 15 个关键点。
    // yawDeg 为角色朝向, 用于把左右方向转到身体坐标系。
    void DerivePose(const RawBones &bones, const Vec3 &root, float halfHeight,
                    float yawDeg, Pose &out);

    // 手动索引优先, 未配置的用推导结果。
    void BuildPose(const RawBones &bones, const Vec3 &root, float halfHeight,
                   float yawDeg, Pose &out);

    // 骨骼世界坐标与"角色中心"对齐: 用骨架包围盒中心对 center.z。
    // 偏移超过 1/4 身高才平移, 跑动抬腿不会把整副骨架往下拽。
    void AlignToCenter(RawBones &bones, const Vec3 &center, float halfHeight);
    // 把骨架整体缩放/平移到角色框内 (脚底对框底、头顶对框顶、横向对中轴)。
    // 骨骼数据本身带缩放或整体偏移时, 这样画出来一定贴着人, 不会再出现
    // 「骨架只盖住下半身」。真实姿态比例保留, 只是整体重映射到框里。
    void FitBonesToCapsule(RawBones &bones, const Vec3 &center, float halfHeight);
}

Matrix TransformToMatrix(const BoneTransform &transform);

Matrix MultiplyMatrix(const Matrix &left, const Matrix &right);

Vec3 MatrixPosition(const Matrix &matrix);

Vec3 BoneLocalToWorld(const BoneTransform &bone, const Matrix &componentMatrix);