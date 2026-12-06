#include "types.h"
#include "bone.h"
#include <cstdio>
#include <cmath>
#include <vector>

namespace Skeleton {
    namespace {

        // 关键点选取方式, 全部在角色自身坐标系里判断(右方向由 Yaw 决定)。
        enum class PickMode {
            Highest, // 高度带内最高点(头)
            Center,  // 高度带内最贴中轴的点(胸 / 骨盆)
            Outer,   // 同侧最外侧的点(肩 / 肘 / 腕)
            Nearest, // 高度与横向都最接近理论值的点(髋 / 膝)
            Lowest   // 同侧最低点(脚)
        };

        struct PickSpec {
            float UpMin;
            float UpMax;
            int Side;          // -1 左 / 0 中轴 / +1 右
            float LateralMin;  // |lateral| 下限, Side != 0 时生效
            float LateralMax;  // |lateral| 上限
            PickMode Mode;
            float FallbackUp;       // 找不到时的理论高度比
            float FallbackLateral;  // 找不到时的理论横向比
        };

    }  // namespace

    // 用"人体理论位置 -> 真实骨骼"填 15 个关键点。
    // 旧实现拿世界 X 轴当"右": 角色一转身左右就翻; 跑步时手臂前后摆,
    // 最近点还会吸到对侧或躯干。现在改成:
    //   1. 由 Yaw 构造身体右方向, 所有横向判断都在身体坐标系里做;
    //   2. 每个关键点用高度带 + 同侧横向带过滤, 不再全局找最近;
    //   3. 头取高度带内最高点, 脚取同侧最低点, 跑动时腿抬起也不丢点。
    void DerivePose(const RawBones &bones, const Vec3 &root, float halfHeight,
                    float yawDeg, Pose &out) {
        out = Pose{};
        if (!bones.Valid || bones.World.empty()) return;

        float height = halfHeight * 2.0f;
        if (!std::isfinite(height) || height < 80.0f || height > 260.0f) {
            height = 180.0f;
        }

        // UE: Yaw=0 朝 +X, Y 轴向右。右方向 = 前向顺时针 90 度。
        const float yaw = Angle::ToRadians(yawDeg);
        const Vec3 right(sinf(yaw), -cosf(yaw), 0.0f);

        // root 是角色中心(胶囊中心), 理论点以脚底为原点生成
        const Vec3 foot(root.x, root.y, root.z - height * 0.5f);

        // 过滤掉离角色很远的骨骼(武器/场景骨骼), 否则高度带里会混进枪管
        std::vector<Vec3> candidates;
        candidates.reserve(bones.World.size());
        const float maxRadius = height * 0.9f;
        for (const Vec3 &point : bones.World) {
            if (!point.IsFinite()) continue;
            if (Vec3::Distance(point, root) > maxRadius) continue;
            candidates.push_back(point);
        }
        if (candidates.size() < 8) candidates = bones.World;

        auto lateralOf = [&](const Vec3 &point) {
            return Vec3::Dot(point - foot, right);
        };
        auto upOf = [&](const Vec3 &point) { return point.z - foot.z; };

        auto pick = [&](const PickSpec &spec) {
            bool found = false;
            float bestScore = -1.0e9f;
            Vec3 best = Vec3::Zero();

            // spec 里存的是身高比例, 这里换成厘米再和骨骼坐标比
            const float upMin = spec.UpMin * height;
            const float upMax = spec.UpMax * height;
            const float lateralMin = spec.LateralMin * height;
            const float lateralMax = spec.LateralMax * height;
            const float targetUp = spec.FallbackUp * height;
            const float targetLateral = std::fabs(spec.FallbackLateral) * height;

            for (const Vec3 &point : candidates) {
                const float up = upOf(point);
                if (up < upMin || up > upMax) continue;

                const float lateral = lateralOf(point);
                const float absLateral = std::fabs(lateral);

                if (spec.Side < 0 && lateral > -lateralMin) continue;
                if (spec.Side > 0 && lateral < lateralMin) continue;
                if (absLateral > lateralMax) continue;

                float score = 0.0f;
                switch (spec.Mode) {
                    case PickMode::Highest:
                        score = up - absLateral * 0.6f;
                        break;
                    case PickMode::Center:
                        score = -absLateral;
                        break;
                    case PickMode::Outer:
                        score = absLateral;
                        break;
                    case PickMode::Nearest:
                        score = -(std::fabs(up - targetUp) +
                                  std::fabs(absLateral - targetLateral));
                        break;
                    case PickMode::Lowest:
                        score = -up;
                        break;
                }

                if (!found || score > bestScore) {
                    found = true;
                    bestScore = score;
                    best = point;
                }
            }

            if (found) return best;

            // 兜底: 按理论比例放回身体坐标系里的位置, 仍然是贴着人的点
            const float offset = spec.FallbackLateral * height;
            return Vec3(foot.x + right.x * offset, foot.y + right.y * offset,
                        foot.z + targetUp);
        };

        // 上界留出跑动时的抬腿/摆臂余量, 下界防止吸到相邻部位。
        const PickSpec specs[KeyCount] = {
            {0.84f, 1.08f, 0, 0.00f, 0.22f, PickMode::Highest, 0.955f, 0.000f},
            {0.66f, 0.86f, 0, 0.00f, 0.20f, PickMode::Center, 0.760f, 0.000f},
            {0.42f, 0.62f, 0, 0.00f, 0.18f, PickMode::Center, 0.545f, 0.000f},
            {0.74f, 0.92f, -1, 0.04f, 0.26f, PickMode::Outer, 0.815f, -0.130f},
            {0.50f, 0.80f, -1, 0.07f, 0.34f, PickMode::Outer, 0.715f, -0.220f},
            {0.40f, 0.80f, -1, 0.12f, 0.42f, PickMode::Outer, 0.600f, -0.320f},
            {0.74f, 0.92f, 1, 0.04f, 0.26f, PickMode::Outer, 0.815f, 0.130f},
            {0.50f, 0.80f, 1, 0.07f, 0.34f, PickMode::Outer, 0.715f, 0.220f},
            {0.40f, 0.80f, 1, 0.12f, 0.42f, PickMode::Outer, 0.600f, 0.320f},
            {0.40f, 0.62f, -1, 0.01f, 0.16f, PickMode::Nearest, 0.520f, -0.055f},
            {0.16f, 0.48f, -1, 0.01f, 0.20f, PickMode::Nearest, 0.290f, -0.055f},
            {0.00f, 0.46f, -1, 0.01f, 0.22f, PickMode::Lowest, 0.060f, -0.055f},
            {0.40f, 0.62f, 1, 0.01f, 0.16f, PickMode::Nearest, 0.520f, 0.055f},
            {0.16f, 0.48f, 1, 0.01f, 0.20f, PickMode::Nearest, 0.290f, 0.055f},
            {0.00f, 0.46f, 1, 0.01f, 0.22f, PickMode::Lowest, 0.060f, 0.055f},
        };

        for (int k = 0; k < KeyCount; ++k) {
            out.Points[k] = pick(specs[k]);
            out.Sources[k] = -1;
        }

        // 第二遍: 手和腿按"从末端往躯干"的顺序重选。跑步时抬腿、摆臂,
        // 静态高度带最容易串位: 肘吸到腕、膝吸到脚。先定腕/踝, 再让
        // 肘/膝/髋落在它们的上方, 整条腿和手臂就不会互相抢占。
        const int sides[2] = {-1, 1};
        for (int side : sides) {
            const int wristKey = side < 0 ? KeyLWrist : KeyRWrist;
            const int elbowKey = side < 0 ? KeyLElbow : KeyRElbow;
            const int shoulderKey = side < 0 ? KeyLShoulder : KeyRShoulder;
            const int ankleKey = side < 0 ? KeyLAnkle : KeyRAnkle;
            const int kneeKey = side < 0 ? KeyLKnee : KeyRKnee;
            const int thighKey = side < 0 ? KeyLThigh : KeyRThigh;

            // 肩: 高度带内最接近理论肩位
            PickSpec shoulderSpec = specs[shoulderKey];
            shoulderSpec.Mode = PickMode::Nearest;
            out.Points[shoulderKey] = pick(shoulderSpec);

            const float shoulderUp =
                (out.Points[shoulderKey].z - foot.z) / height;
            const float wristUp = (out.Points[wristKey].z - foot.z) / height;
            const float ankleUp = (out.Points[ankleKey].z - foot.z) / height;

            // 肘: 腕上方到肩之间最外侧
            PickSpec elbowSpec = specs[elbowKey];
            elbowSpec.UpMin = std::clamp(wristUp + 0.08f, 0.40f, 0.86f);
            elbowSpec.UpMax = std::clamp(shoulderUp + 0.04f, 0.55f, 0.94f);
            elbowSpec.Mode = PickMode::Outer;
            out.Points[elbowKey] = pick(elbowSpec);

            // 膝: 踝上方一段带内最低, 抬腿时也不会吸到脚
            PickSpec kneeSpec = specs[kneeKey];
            kneeSpec.UpMin = std::clamp(ankleUp + 0.08f, 0.14f, 0.62f);
            kneeSpec.UpMax = std::clamp(ankleUp + 0.46f, 0.35f, 0.72f);
            kneeSpec.Mode = PickMode::Lowest;
            out.Points[kneeKey] = pick(kneeSpec);

            const float kneeUp = (out.Points[kneeKey].z - foot.z) / height;

            // 髋: 膝上方到骨盆之间
            PickSpec thighSpec = specs[thighKey];
            thighSpec.UpMin = std::clamp(kneeUp + 0.04f, 0.34f, 0.62f);
            thighSpec.UpMax = 0.66f;
            thighSpec.Mode = PickMode::Nearest;
            out.Points[thighKey] = pick(thighSpec);
        }

        out.Valid = true;
        out.BoneCount = static_cast<int>(bones.World.size());
        out.Selector = bones.Selector;
    }

    void AlignToCenter(RawBones &bones, const Vec3 &center, float halfHeight) {
        if (bones.World.empty() || !center.IsFinite()) return;

        float height = halfHeight * 2.0f;
        if (!std::isfinite(height) || height < 80.0f || height > 260.0f) {
            height = 180.0f;
        }

        float lowZ = bones.World[0].z;
        float highZ = bones.World[0].z;
        for (const Vec3 &point : bones.World) {
            if (!std::isfinite(point.z)) continue;
            lowZ = std::min(lowZ, point.z);
            highZ = std::max(highZ, point.z);
        }
        if (!std::isfinite(lowZ) || !std::isfinite(highZ)) return;

        // 用包围盒中心对角色中心, 而不是最低点对脚底:
        // 跑动时抬腿会让最低骨骼整体上移, 按最低点校准会把整副骨架往下拽,
        // 越跑越错位。偏移不到 1/4 身高就当正常姿态, 不动。
        const float boneCenter = (lowZ + highZ) * 0.5f;
        const float delta = center.z - boneCenter;
        if (std::fabs(delta) < height * 0.08f) return;
        if (std::fabs(delta) > height * 1.5f) return;

        for (Vec3 &point : bones.World) {
            point.z += delta;
        }
    }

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
static void dump(const char *tag, const Skeleton::Pose &pose) {
    printf("[%s] valid=%d\n", tag, pose.Valid ? 1 : 0);
    for (int k = 0; k < Skeleton::KeyCount; ++k) {
        printf("  %-8s (%7.1f, %7.1f, %7.1f)\n", Skeleton::KeyNames[k],
               pose.Points[k].x, pose.Points[k].y, pose.Points[k].z);
    }
}

static int fails = 0;
static void near(const char *what, float got, float want, float tol) {
    const float d = std::fabs(got - want);
    if (d > tol) {
        printf("  FAIL %s: got %.1f want %.1f (diff %.1f)\n", what, got, want, d);
        ++fails;
    }
}

int main() {
    // 站姿, 面朝 +X (yaw=0), root=胶囊中心
    const Vec3 root(0, 0, 90);
    std::vector<Vec3> stand = {
        {0, 0, 165}, {0, 0, 140}, {0, 0, 95},
        {0, 15, 145}, {0, 35, 122}, {0, 50, 100},
        {0, -15, 145}, {0, -35, 122}, {0, -50, 100},
        {0, 10, 92}, {0, 12, 50}, {0, 12, 8},
        {0, -10, 92}, {0, -12, 50}, {0, -12, 8},
        {500, 500, 0},   // 远处场景骨, 应被半径过滤
    };

    Skeleton::RawBones bones;
    bones.World = stand;
    bones.Valid = true;

    Skeleton::Pose pose;
    Skeleton::DerivePose(bones, root, 90.0f, 0.0f, pose);
    dump("stand yaw=0", pose);
    near("head.z", pose.Points[Skeleton::KeyHead].z, 165, 2);
    near("Lshoulder.y", pose.Points[Skeleton::KeyLShoulder].y, 15, 2);
    near("Rshoulder.y", pose.Points[Skeleton::KeyRShoulder].y, -15, 2);
    near("Lankle.y", pose.Points[Skeleton::KeyLAnkle].y, 12, 2);
    near("Rankle.y", pose.Points[Skeleton::KeyRAnkle].y, -12, 2);
    near("Lelbow.z", pose.Points[Skeleton::KeyLElbow].z, 122, 2);
    near("Lwrist.z", pose.Points[Skeleton::KeyLWrist].z, 100, 2);

    // 转身: 整体绕 Z 转 90 度, 面朝 +Y
    std::vector<Vec3> turned;
    for (const Vec3 &p : stand) {
        turned.push_back(Vec3(-p.y, p.x, p.z));
    }
    bones.World = turned;
    Skeleton::DerivePose(bones, root, 90.0f, 90.0f, pose);
    dump("stand yaw=90", pose);
    near("Lshoulder.x", pose.Points[Skeleton::KeyLShoulder].x, -15, 2);
    near("Rshoulder.x", pose.Points[Skeleton::KeyRShoulder].x, 15, 2);
    near("Lankle.x", pose.Points[Skeleton::KeyLAnkle].x, -12, 2);

    // 跑姿: 左膝抬高、左脚离地、左腕前摆, 角色仍面朝 +X
    std::vector<Vec3> run = stand;
    run[10] = Vec3(15, 12, 80);   // 左膝抬起 (KeyLKnee)
    run[11] = Vec3(25, 12, 55);   // 左脚离地 (KeyLAnkle)
    run[5] = Vec3(20, 52, 105);   // 左腕前摆 (KeyLWrist)
    run[6] = Vec3(-15, -15, 148); // 右肩略后摆
    bones.World = run;
    Skeleton::DerivePose(bones, root, 90.0f, 0.0f, pose);
    dump("run yaw=0", pose);
    near("run Lankle.z", pose.Points[Skeleton::KeyLAnkle].z, 55, 3);
    near("run Lankle.y", pose.Points[Skeleton::KeyLAnkle].y, 12, 3);
    near("run Lwrist.x", pose.Points[Skeleton::KeyLWrist].x, 20, 4);
    near("run Lwrist.y", pose.Points[Skeleton::KeyLWrist].y, 52, 4);
    near("run Lelbow.z", pose.Points[Skeleton::KeyLElbow].z, 122, 6);
    near("run Lknee.z", pose.Points[Skeleton::KeyLKnee].z, 80, 6);

    // AlignToCenter: 整体偏高半身时拉回
    std::vector<Vec3> lifted;
    for (const Vec3 &p : run) lifted.push_back(Vec3(p.x, p.y, p.z + 90));
    bones.World = lifted;
    Skeleton::AlignToCenter(bones, root, 90.0f);
    float low = bones.World[0].z, high = bones.World[0].z;
    for (const Vec3 &p : bones.World) { low = std::fmin(low, p.z); high = std::fmax(high, p.z); }
    near("aligned center", (low + high) * 0.5f, 90, 2);

    // AlignToCenter: 正常跑姿(腿抬起)不能动
    bones.World = run;
    Skeleton::AlignToCenter(bones, root, 90.0f);
    near("run keeps Lankle.z", bones.World[11].z, 55, 1);

    printf(fails == 0 ? "ALL PASS\n" : "FAILED %d\n", fails);
    return fails == 0 ? 0 : 1;
}
