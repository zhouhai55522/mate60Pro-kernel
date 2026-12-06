#include "bone.h"
#include "player.h"
#include "types.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace Skeleton {
    void FitBonesToCapsule(RawBones &bones, const Vec3 &center,
                           float halfHeight) {
        if (bones.World.empty() || !center.IsFinite()) return;

        float height = halfHeight * 2.0f;
        if (!std::isfinite(height) || height < 80.0f || height > 260.0f) {
            height = 180.0f;
        }

        float lowZ = bones.World[0].z;
        float highZ = bones.World[0].z;
        for (const Vec3 &point : bones.World) {
            if (!point.IsFinite()) continue;
            lowZ = std::min(lowZ, point.z);
            highZ = std::max(highZ, point.z);
        }
        if (!std::isfinite(lowZ) || !std::isfinite(highZ)) return;

        const float span = highZ - lowZ;
        if (span < 25.0f || span > 600.0f) return;

        // 目标区间: 脚踝在框底上方 4.5%, 头顶在框顶下方 2%
        const float targetLow = center.z - height * 0.455f;
        const float targetHigh = center.z + height * 0.480f;
        const float scale = (targetHigh - targetLow) / span;
        if (!std::isfinite(scale) || scale < 0.25f || scale > 4.0f) return;

        float sumX = 0.0f;
        float sumY = 0.0f;
        int count = 0;
        for (const Vec3 &point : bones.World) {
            if (!std::isfinite(point.x)) continue;
            sumX += point.x;
            sumY += point.y;
            ++count;
        }
        if (count == 0) return;
        const float centerX = sumX / static_cast<float>(count);
        const float centerY = sumY / static_cast<float>(count);

        for (Vec3 &point : bones.World) {
            if (!point.IsFinite()) continue;
            point.x = center.x + (point.x - centerX) * scale;
            point.y = center.y + (point.y - centerY) * scale;
            point.z = targetLow + (point.z - lowZ) * scale;
        }
    }
}  // namespace Skeleton
namespace Player {
    // 骨骼世界包围盒 -> 实体中心/身高。骨架和方框从此共用同一份坐标,
    // 不会再出现「框贴在身上、骨骼却偏半身」。武器/披风骨骼用分位数剔除。
    bool RefineFromBones(Entity &out, const Skeleton::RawBones &bones) {
        if (bones.World.size() < 8) return false;

        std::vector<float> zs;
        zs.reserve(bones.World.size());
        for (const Vec3 &point : bones.World) {
            if (point.IsFinite()) zs.push_back(point.z);
        }
        if (zs.size() < 8) return false;
        std::sort(zs.begin(), zs.end());

        const size_t count = zs.size();
        const size_t loIndex = static_cast<size_t>(count * 0.05f);
        const size_t hiIndex =
            std::min(count - 1, static_cast<size_t>(count * 0.95f));
        const float zLow = zs[loIndex];
        const float zHigh = zs[hiIndex];
        const float span = zHigh - zLow;
        if (!std::isfinite(span) || span < 90.0f || span > 260.0f) return false;

        // 脚踝骨骼比脚底高约身高 4.5%, 补回去, 否则整副骨架会上飘。
        const float foot = zLow - span * 0.045f;
        const float height = zHigh - foot;
        if (!std::isfinite(height) || height < 100.0f || height > 280.0f) {
            return false;
        }

        // 水平中心: 躯干高度带内、离胶囊中心最近的那一半点取中位数。
        // 枪 / 披风 / 道具骨骼要么高度带外, 要么离躯干远, 两轮都进不来。
        std::vector<float> xs;
        std::vector<float> ys;
        const float bandLow = foot + height * 0.25f;
        const float bandHigh = foot + height * 0.75f;

        std::vector<std::pair<float, Vec3>> near;
        near.reserve(bones.World.size());
        for (const Vec3 &point : bones.World) {
            if (!point.IsFinite()) continue;
            if (point.z < bandLow || point.z > bandHigh) continue;
            const float dx = point.x - out.WorldLocation.x;
            const float dy = point.y - out.WorldLocation.y;
            near.push_back({dx * dx + dy * dy, point});
        }
        if (!near.empty()) {
            std::sort(near.begin(), near.end(),
                      [](const std::pair<float, Vec3> &a,
                         const std::pair<float, Vec3> &b) {
                          return a.first < b.first;
                      });
            const size_t keep = std::max<size_t>(1, near.size() / 2);
            for (size_t i = 0; i < keep; ++i) {
                xs.push_back(near[i].second.x);
                ys.push_back(near[i].second.y);
            }
        }
        if (xs.empty()) {
            for (const Vec3 &point : bones.World) {
                if (!point.IsFinite()) continue;
                xs.push_back(point.x);
                ys.push_back(point.y);
            }
        }
        if (xs.empty()) return false;

        std::sort(xs.begin(), xs.end());
        std::sort(ys.begin(), ys.end());
        const float centerX = xs[xs.size() / 2];
        const float centerY = ys[ys.size() / 2];

        out.WorldLocation = Vec3(centerX, centerY, foot + height * 0.5f);
        out.CapsuleHalfHeight = std::clamp(height * 0.5f, 45.0f, 120.0f);
        return true;
    }
}  // namespace Player
namespace {

    Skeleton::RawBones MakeHuman(float cx, float cy, float footZ, float height,
                                 int extraWeaponBones = 0) {
        Skeleton::RawBones bones;
        auto at = [&](float side, float up) {
            return Vec3(cx + side * height, cy, footZ + up * height);
        };
        bones.World.push_back(at(0.00f, 1.000f)); // 头
        bones.World.push_back(at(0.00f, 0.760f)); // 胸
        bones.World.push_back(at(0.00f, 0.545f)); // 骨盆
        for (int side = -1; side <= 1; side += 2) {
            const float s = static_cast<float>(side);
            bones.World.push_back(at(s * 0.130f, 0.815f)); // 肩
            bones.World.push_back(at(s * 0.220f, 0.715f)); // 肘
            bones.World.push_back(at(s * 0.320f, 0.600f)); // 腕
            bones.World.push_back(at(s * 0.055f, 0.520f)); // 髋
            bones.World.push_back(at(s * 0.055f, 0.290f)); // 膝
            bones.World.push_back(at(s * 0.055f, 0.060f)); // 踝
        }
        // 枪/道具骨骼: 偏离躯干, 不能把框带歪
        for (int i = 0; i < extraWeaponBones; ++i) {
            bones.World.push_back(
                Vec3(cx + 3.0f * height, cy + 0.5f * height,
                     footZ + 0.5f * height));
        }
        bones.Valid = true;
        return bones;
    }

    int g_fails = 0;

    void Check(const char *name, bool ok, float got, float want,
               float tolerance) {
        const bool pass = ok && std::fabs(got - want) <= tolerance;
        std::printf("[%s] %-28s got=%.2f want=%.2f\n", pass ? "PASS" : "FAIL",
                    name, got, want);
        if (!pass) ++g_fails;
    }

} // namespace

int main() {
    {
        // 标准站姿: 脚底 0, 身高 180 -> 中心 90
        const Skeleton::RawBones bones = MakeHuman(100.0f, 200.0f, 0.0f, 180.0f);
        Player::Entity entity;
        // 真实场景里 root(胶囊中心) 就在人身上, 先按这个前提摆好
        entity.WorldLocation = Vec3(100.0f, 200.0f, 90.0f);
        const bool ok = Player::RefineFromBones(entity, bones);
        Check("身高->半身高", ok, entity.CapsuleHalfHeight, 88.4f, 2.5f);
        Check("脚底->中心 Z", ok, entity.WorldLocation.z, 90.0f, 4.0f);
        Check("水平中心 X", ok, entity.WorldLocation.x, 100.0f, 1.0f);
        Check("水平中心 Y", ok, entity.WorldLocation.y, 200.0f, 1.0f);
    }
    {
        // 整副骨架抬高 40cm: 框必须跟着走, 不能还钉在脚底
        const Skeleton::RawBones bones = MakeHuman(0.0f, 0.0f, 40.0f, 180.0f);
        Player::Entity entity;
        entity.WorldLocation = Vec3(0.0f, 0.0f, 130.0f);
        const bool ok = Player::RefineFromBones(entity, bones);
        Check("抬高 40 -> 中心 Z", ok, entity.WorldLocation.z, 130.0f, 5.0f);
    }
    {
        // 挂 6 根枪骨骼: 中位数抗干扰, 中心不能被拉到武器那边
        const Skeleton::RawBones bones =
            MakeHuman(50.0f, 60.0f, 0.0f, 180.0f, 3);
        Player::Entity entity;
        entity.WorldLocation = Vec3(50.0f, 60.0f, 90.0f);
        const bool ok = Player::RefineFromBones(entity, bones);
        Check("武器骨骼不影响 X", ok, entity.WorldLocation.x, 50.0f, 3.0f);
        Check("武器骨骼不影响半身高", ok, entity.CapsuleHalfHeight, 88.4f, 3.0f);
    }
    {
        // 蹲姿: 高度缩到 120, 框跟着变矮
        const Skeleton::RawBones bones = MakeHuman(0.0f, 0.0f, 0.0f, 120.0f);
        Player::Entity entity;
        entity.WorldLocation = Vec3(0.0f, 0.0f, 60.0f);
        const bool ok = Player::RefineFromBones(entity, bones);
        Check("蹲姿 120 -> 半身高", ok, entity.CapsuleHalfHeight, 59.0f, 2.5f);
    }

    {
        // 实测骨架只盖住下半身: z 范围 375..780, 角色框中心 515 / 半身高 73。
        // Fit 之后骨架必须落进同一个框: 448.6 .. 585 (height=146)。
        Skeleton::RawBones bones;
        const float zs[] = {375.0f, 420.0f, 500.0f, 560.0f, 620.0f, 700.0f, 780.0f};
        for (float z : zs) bones.World.push_back(Vec3(0.0f, 0.0f, z));
        bones.Valid = true;
        Skeleton::FitBonesToCapsule(bones, Vec3(0.0f, 0.0f, 515.0f), 73.0f);
        float low = bones.World[0].z;
        float high = bones.World[0].z;
        for (const Vec3 &point : bones.World) {
            low = std::min(low, point.z);
            high = std::max(high, point.z);
        }
        Check("压缩骨架 -> 框底", true, low, 448.6f, 1.5f);
        Check("压缩骨架 -> 框顶", true, high, 585.0f, 1.5f);
    }

    if (g_fails == 0) {
        std::printf("ALL PASS\n");
        return 0;
    }
    std::printf("%d FAILED\n", g_fails);
    return 1;
}
