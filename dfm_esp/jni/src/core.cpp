#include "camera.h"
#include "bone.h"
#include "player.h"
#include "game.h"
#include "config.h"
#include "platform.h"
#include "globals.h"
#include "offsets.h"
#include "memory.h"
#include "itemdb.h"
#include "names.h"
#include "dfm/dfm_db.h"

#include "TouchHelperA.h"
#include "embedded_assets.h"
#include "imgui_internal.h"
#include "GraphicsManager.h"
#include "glass_menu.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <thread>
#include <unistd.h>
#include <android/log.h>
#include <fcntl.h>

namespace Camera {

    Projection Current;

    Matrix RotationToMatrix(const Rotator &rotation) {
        const float pitch = Angle::ToRadians(rotation.Pitch);
        const float yaw = Angle::ToRadians(rotation.Yaw);
        const float roll = Angle::ToRadians(rotation.Roll);

        const float SP = sinf(pitch), CP = cosf(pitch);
        const float SY = sinf(yaw), CY = cosf(yaw);
        const float SR = sinf(roll), CR = cosf(roll);

        Matrix m;

        m.M[0][0] = CP * CY;
        m.M[0][1] = CP * SY;
        m.M[0][2] = SP;
        m.M[0][3] = 0.0f;

        m.M[1][0] = SR * SP * CY - CR * SY;
        m.M[1][1] = SR * SP * SY + CR * CY;
        m.M[1][2] = -SR * CP;
        m.M[1][3] = 0.0f;

        m.M[2][0] = -(CR * SP * CY + SR * SY);
        m.M[2][1] = CY * SR - CR * SP * SY;
        m.M[2][2] = CR * CP;
        m.M[2][3] = 0.0f;

        m.M[3][0] = 0.0f;
        m.M[3][1] = 0.0f;
        m.M[3][2] = 0.0f;
        m.M[3][3] = 1.0f;

        return m;
    }

    static float AngleDeltaShortest(float current, float previous) {
        float delta = std::fmod(current - previous, 360.0f);
        if (delta > 180.0f) delta -= 360.0f;
        if (delta < -180.0f) delta += 360.0f;
        return delta;
    }

    void Setup(const ViewInfo &info, float screenWidth, float screenHeight) {
        static ViewInfo previous{};
        static std::chrono::steady_clock::time_point previousTime{};
        static bool hasPrevious = false;

        if (!info.IsValid() || screenWidth <= 0.0f || screenHeight <= 0.0f) {
            hasPrevious = false;
            Current.Ready = false;
            return;
        }

        const auto now = std::chrono::steady_clock::now();
        const int leadMs = std::clamp(ConfigManager::Current.MotionLeadMs, 0, 40);

        ViewInfo view = info;

        if (leadMs > 0 && hasPrevious) {
            const double elapsed =
                std::chrono::duration<double>(now - previousTime).count();

            if (elapsed > 0.001 && elapsed < 0.1) {
                const float lead = static_cast<float>(leadMs) / 1000.0f;
                const float inverse = 1.0f / static_cast<float>(elapsed);

                const Vec3 linear = (info.Location - previous.Location) * inverse;
                view.Location = info.Location + linear * lead;

                view.Rotation.Pitch += AngleDeltaShortest(
                                           info.Rotation.Pitch,
                                           previous.Rotation.Pitch) *
                                       inverse * lead;
                view.Rotation.Yaw += AngleDeltaShortest(
                                         info.Rotation.Yaw,
                                         previous.Rotation.Yaw) *
                                     inverse * lead;
                view.Rotation.Roll += AngleDeltaShortest(
                                          info.Rotation.Roll,
                                          previous.Rotation.Roll) *
                                      inverse * lead;

                view.Rotation.Pitch =
                    std::clamp(view.Rotation.Pitch, -89.0f, 89.0f);
                view.Rotation.Yaw = Angle::Normalize(view.Rotation.Yaw);

                view.Fov = std::clamp(
                    view.Fov + (info.Fov - previous.Fov) * inverse * lead, 1.0f,
                    179.0f);
            }
        }

        previous = info;
        previousTime = now;
        hasPrevious = true;

        const Matrix m = RotationToMatrix(view.Rotation);

        Current.AxisX = Vec3(m.M[0][0], m.M[0][1], m.M[0][2]);
        Current.AxisY = Vec3(m.M[1][0], m.M[1][1], m.M[1][2]);
        Current.AxisZ = Vec3(m.M[2][0], m.M[2][1], m.M[2][2]);

        Current.Location = view.Location;
        Current.HalfWidth = screenWidth * 0.5f;
        Current.HalfHeight = screenHeight * 0.5f;

        const float halfFov = tanf(view.Fov * (PI / 360.0f));
        if (!(halfFov > 0.0f) || !std::isfinite(halfFov)) {
            Current.Ready = false;
            return;
        }

        Current.Scale = Current.HalfWidth / halfFov;
        Current.Ready = std::isfinite(Current.Scale) && Current.Scale > 0.0f;
    }
}

Matrix TransformToMatrix(const BoneTransform &transform) {
    Matrix m;

    m.M[3][0] = transform.Translation.x;
    m.M[3][1] = transform.Translation.y;
    m.M[3][2] = transform.Translation.z;

    const float x2 = transform.Rotation.x + transform.Rotation.x;
    const float y2 = transform.Rotation.y + transform.Rotation.y;
    const float z2 = transform.Rotation.z + transform.Rotation.z;

    const float xx2 = transform.Rotation.x * x2;
    const float yy2 = transform.Rotation.y * y2;
    const float zz2 = transform.Rotation.z * z2;

    m.M[0][0] = (1.0f - (yy2 + zz2)) * transform.Scale3D.x;
    m.M[1][1] = (1.0f - (xx2 + zz2)) * transform.Scale3D.y;
    m.M[2][2] = (1.0f - (xx2 + yy2)) * transform.Scale3D.z;

    const float yz2 = transform.Rotation.y * z2;
    const float wx2 = transform.Rotation.w * x2;
    m.M[2][1] = (yz2 - wx2) * transform.Scale3D.z;
    m.M[1][2] = (yz2 + wx2) * transform.Scale3D.y;

    const float xy2 = transform.Rotation.x * y2;
    const float wz2 = transform.Rotation.w * z2;
    m.M[1][0] = (xy2 - wz2) * transform.Scale3D.y;
    m.M[0][1] = (xy2 + wz2) * transform.Scale3D.x;

    const float xz2 = transform.Rotation.x * z2;
    const float wy2 = transform.Rotation.w * y2;
    m.M[2][0] = (xz2 + wy2) * transform.Scale3D.z;
    m.M[0][2] = (xz2 - wy2) * transform.Scale3D.x;

    m.M[0][3] = 0.0f;
    m.M[1][3] = 0.0f;
    m.M[2][3] = 0.0f;
    m.M[3][3] = 1.0f;

    return m;
}

Matrix MultiplyMatrix(const Matrix &left, const Matrix &right) {
    Matrix result;

    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += left.M[row][k] * right.M[k][col];
            }
            result.M[row][col] = sum;
        }
    }

    return result;
}

Vec3 MatrixPosition(const Matrix &matrix) {
    return Vec3(matrix.M[3][0], matrix.M[3][1], matrix.M[3][2]);
}

Vec3 BoneLocalToWorld(const BoneTransform &bone,
                      const Matrix &componentMatrix) {
    return MatrixPosition(
        MultiplyMatrix(TransformToMatrix(bone), componentMatrix));
}

namespace Skeleton {

    static bool PlausibleTransform(const BoneTransform &transform) {
        return std::isfinite(transform.Translation.x) &&
               std::isfinite(transform.Translation.y) &&
               std::isfinite(transform.Translation.z) &&
               std::isfinite(transform.Rotation.x) &&
               std::isfinite(transform.Rotation.y) &&
               std::isfinite(transform.Rotation.z) &&
               std::isfinite(transform.Rotation.w) &&
               std::isfinite(transform.Scale3D.x) &&
               std::isfinite(transform.Scale3D.y) &&
               std::isfinite(transform.Scale3D.z);
    }

    bool ReadRawBones(Reader *reader, uint64_t mesh, const Vec3 &root,
                      RawBones &out) {
        out = RawBones{};
        if (reader == nullptr || mesh < Offset::MinValidPointer) return false;

        BoneTransform component;
        if (!reader->Read(mesh + Offset::Mesh_ComponentToWorld, component)) {
            return false;
        }
        if (!PlausibleTransform(component)) return false;

        int32_t selector = 0;
        reader->Read(mesh + Offset::Mesh_BoneSelector, selector);
        if (selector < 0 || selector >= Offset::BoneArraySlots) selector = 0;

        const Matrix componentMatrix = TransformToMatrix(component);
        const size_t stride = static_cast<size_t>(Offset::BoneStride);

        // 候选: 0x750 起两组 TArray 头, 每个头再按 selector / 反向槽尝试。
        const uint64_t bases[2] = {
            static_cast<uint64_t>(Offset::Mesh_BoneArrayBase),
            static_cast<uint64_t>(Offset::Mesh_BoneArrayBase) +
                static_cast<uint64_t>(Offset::BoneArraySlots) *
                    Offset::Mesh_BoneArrayStride,
        };

        struct Candidate {
            uint64_t data = 0;
            int32_t count = 0;
            int slot = -1;
            uint64_t header = 0;
        };

        Candidate candidates[4];
        int candidateCount = 0;

        for (int b = 0; b < 2; ++b) {
            for (int s = 0; s < Offset::BoneArraySlots; ++s) {
                const int slot = (selector + s) % Offset::BoneArraySlots;
                const uint64_t header = mesh + bases[b] +
                                        static_cast<uint64_t>(slot) *
                                            Offset::Mesh_BoneArrayStride;

                uint64_t data = 0;
                int32_t count = 0;
                if (!reader->Read(header, data)) continue;
                if (!reader->Read(header + 8, count)) continue;
                if (data < Offset::MinValidPointer ||
                    data > Offset::MaxValidPointer) {
                    continue;
                }
                if (count <= 0 || count > Offset::MaxBoneCount) continue;

                Candidate &candidate = candidates[candidateCount++];
                candidate.data = data;
                candidate.count = count;
                candidate.slot = slot;
                candidate.header = header;
            }
        }

        if (candidateCount == 0) return false;

        RawBones best;
        float bestScore = -1.0f;

        for (int i = 0; i < candidateCount; ++i) {
            const Candidate &candidate = candidates[i];
            const size_t total = stride * static_cast<size_t>(candidate.count);

            std::vector<uint8_t> raw(total);
            if (!reader->Read(candidate.data, raw.data(), total)) continue;

            RawBones current;
            current.Local.resize(static_cast<size_t>(candidate.count));
            current.World.resize(static_cast<size_t>(candidate.count));

            for (int32_t k = 0; k < candidate.count; ++k) {
                std::memcpy(&current.Local[static_cast<size_t>(k)],
                            raw.data() + static_cast<size_t>(k) * stride,
                            sizeof(BoneTransform));
            }
            for (int32_t k = 0; k < candidate.count; ++k) {
                current.World[static_cast<size_t>(k)] = BoneLocalToWorld(
                    current.Local[static_cast<size_t>(k)], componentMatrix);
            }

            current.ComponentMatrix = componentMatrix;
            current.Selector = candidate.slot;
            current.Valid = true;

            // 自评分: 骨骼包围盒应该是一个人的尺寸
            float selfScore = 0.0f;
            if (current.World.size() >= 8) {
                Vec3 low = current.World[0];
                Vec3 high = current.World[0];
                for (const Vec3 &point : current.World) {
                    low.x = std::min(low.x, point.x);
                    low.y = std::min(low.y, point.y);
                    low.z = std::min(low.z, point.z);
                    high.x = std::max(high.x, point.x);
                    high.y = std::max(high.y, point.y);
                    high.z = std::max(high.z, point.z);
                }
                const float height = high.z - low.z;
                const float spanX = high.x - low.x;
                const float spanY = high.y - low.y;
                if (std::isfinite(height) && std::isfinite(spanX) &&
                    std::isfinite(spanY) && height > 60.0f && height < 320.0f &&
                    spanX < 400.0f && spanY < 400.0f) {
                    selfScore = 1.0f;
                }
            }

            // 组件空间校验: 骨骼应围绕角色根部
            float rootScore = 0.0f;
            if (!root.IsZero()) {
                int inside = 0;
                for (const Vec3 &point : current.World) {
                    const float dz = point.z - root.z;
                    const float dx = point.x - root.x;
                    const float dy = point.y - root.y;
                    if (dz > -60.0f && dz < 260.0f &&
                        dx * dx + dy * dy < 300.0f * 300.0f) {
                        ++inside;
                    }
                }
                rootScore = static_cast<float>(inside) /
                            static_cast<float>(current.World.size());
            }

            const float score = root.IsZero()
                                    ? selfScore
                                    : rootScore * 0.7f + selfScore * 0.3f;

            if (score > bestScore) {
                bestScore = score;
                best = std::move(current);
            }

            if (score >= 0.5f) break;
        }

        if (!best.Valid) return false;
        if (bestScore < 0.2f) return false;

        out = std::move(best);
        return true;
    }

    // ---- 空间判定 ----
    // 判据很简单但要可靠:
    //   1) 如果骨骼已经在角色身边(距 root 半径在 1.2 倍身高内), 就是世界坐标;
    //   2) 如果骨骼整体挤在原点附近(半径小于 1/4 身高), 就是组件局部坐标;
    //   3) 如果骨骼离 root 极远(超过 20 倍身高), 又不像局部坐标, 也当成局部
    //      坐标处理 —— 但这类多半是读错了数组, 返回 false 更安全。
    BoneSpace DetectSpace(const RawBones &bones, const Vec3 &root,
                          float halfHeight) {
        if (bones.World.empty()) return BoneSpace::Unknown;

        float height = halfHeight * 2.0f;
        if (!std::isfinite(height) || height < 80.0f || height > 260.0f) {
            height = 180.0f;
        }

        // 骨架自身包围盒
        Vec3 low = bones.World[0];
        Vec3 high = bones.World[0];
        for (const Vec3 &point : bones.World) {
            if (!point.IsFinite()) continue;
            low.x = std::min(low.x, point.x);
            low.y = std::min(low.y, point.y);
            low.z = std::min(low.z, point.z);
            high.x = std::max(high.x, point.x);
            high.y = std::max(high.y, point.y);
            high.z = std::max(high.z, point.z);
        }

        const float span = high.z - low.z;
        if (!std::isfinite(span) || span <= 0.0f) return BoneSpace::Unknown;

        // 骨架中心
        const Vec3 center((low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f,
                          (low.z + high.z) * 0.5f);

        if (!root.IsZero() && root.IsFinite()) {
            const float distance = Vec3::Distance(center, root);
            if (distance < height * 1.2f) return BoneSpace::World;
            if (distance > height * 20.0f) return BoneSpace::Unknown;
            return BoneSpace::Local;
        }

        // 没有 root 可对比: 离原点近就是局部坐标, 否则当世界坐标
        const float originDistance = Vec3::Distance(center, Vec3::Zero());
        if (originDistance < height * 0.25f) return BoneSpace::Local;
        return BoneSpace::World;
    }

    bool NormalizeBones(RawBones &bones, const Vec3 &root, float halfHeight) {
        if (bones.World.empty() || bones.World.size() != bones.Local.size()) {
            return false;
        }

        float height = halfHeight * 2.0f;
        if (!std::isfinite(height) || height < 80.0f || height > 260.0f) {
            height = 180.0f;
        }

        const BoneSpace space = DetectSpace(bones, root, halfHeight);

        if (space == BoneSpace::Local) {
            // 局部坐标 → 世界坐标。用 ComponentToWorld 把每个骨骼重新算一遍,
            // 而不是在当前 World 上硬加偏移: 硬加只会平移, 不会修正缩放和旋转。
            for (size_t k = 0; k < bones.Local.size(); ++k) {
                bones.World[k] =
                    BoneLocalToWorld(bones.Local[k], bones.ComponentMatrix);
            }
        } else if (space == BoneSpace::Unknown) {
            return false;
        }

        // 归一化后再对齐一次中心。缩放到 100 倍的骨架也在这里被压回正常尺寸。
        AlignToCenter(bones, root, halfHeight);
        return true;
    }

    // ---- 拓扑连线 ----
    // UE4 里每个骨骼的 Local 变换是「相对父骨骼」的固定偏移:
    //     world_i = world_parent * local_i
    // 所以拿正确的父骨骼 j 去算，把 local_i 的平移经过 parent 的旋转逆变换
    // 后，长度应当等于「父骨骼到自己世界位置的距离」。换个错误的父骨骼，
    // 这个等式就不成立。用这个残差当判据，比纯距离靠谱得多。
    //
    // 残差 = | |R_parent^-1 * T_local_i| - |world_i - world_j| |
    static float RelativeResidual(const BoneTransform &parent,
                                  const BoneTransform &child, float worldDist) {
        // 四元数共轭 = 逆旋转
        const Quat &q = parent.Rotation;
        const Quat inv{-q.x, -q.y, -q.z, q.w};

        // v' = q^-1 * v * q
        const Vec3 v = child.Translation;
        const float vx = v.x, vy = v.y, vz = v.z;

        // q * v
        const float ix = inv.w * vx + inv.y * vz - inv.z * vy;
        const float iy = inv.w * vy + inv.z * vx - inv.x * vz;
        const float iz = inv.w * vz + inv.x * vy - inv.y * vx;
        const float iw = -inv.x * vx - inv.y * vy - inv.z * vz;

        // (q*v) * q^-1
        const float rx = ix * inv.w + iw * -inv.x + iy * -inv.z - iz * -inv.y;
        const float ry = iy * inv.w + iw * -inv.y + iz * -inv.x - ix * -inv.z;
        const float rz = iz * inv.w + iw * -inv.z + ix * -inv.y - iy * -inv.x;

        const float localLength = std::sqrt(rx * rx + ry * ry + rz * rz);
        return std::fabs(localLength - worldDist);
    }

    bool BuildBoneTree(const RawBones &bones, float halfHeight, BoneTree &out) {
        out = BoneTree{};
        if (!bones.Valid || bones.World.empty() ||
            bones.World.size() != bones.Local.size()) {
            return false;
        }

        float height = halfHeight * 2.0f;
        if (!std::isfinite(height) || height < 80.0f || height > 260.0f) {
            height = 180.0f;
        }

        const size_t count = bones.World.size();
        out.World = bones.World;
        out.Parent.assign(count, -1);

        // 一根骨头最长不会超过身高（手臂展开也就 1 倍身高）。
        // 之前放到 1.1 倍, 结果跨整个躯干的长链也被当合法边, 线会从脚连到
        // 手。0.75 倍身高能覆盖最长那根大腿骨, 又拦得住横跨身体的误连。
        const float maxEdge = height * 0.75f;

        for (size_t i = 0; i < count; ++i) {
            if (!bones.World[i].IsFinite()) continue;

            float bestResidual = std::numeric_limits<float>::max();
            int bestParent = -1;

            for (size_t j = 0; j < count; ++j) {
                if (i == j) continue;
                if (!bones.World[j].IsFinite()) continue;

                const float worldDist = Vec3::Distance(bones.World[j], bones.World[i]);
                if (worldDist > maxEdge) continue;
                if (worldDist < 0.05f) continue;

                const float residual = RelativeResidual(
                    bones.Local[j], bones.Local[i], worldDist);

                // 残差必须够小才算候选: 允许 25% 的误差（缩放/精度）
                if (residual > worldDist * 0.25f + 1.0f) continue;

                // 排除"对称配对": 左右手/左右脚在空间上完美对称, 残差会
                // 意外打平, 一根骨骼就会认对面的骨骼当爹, 画出来是一条横
                // 穿腹部的直线。判据: 两根骨骼高度几乎相同、且分处中轴两侧。
                {
                    const float dz = std::fabs(bones.World[i].z - bones.World[j].z);
                    if (dz < height * 0.06f) {
                        // 中轴方向: 用两点的水平连线判断是否横跨身体
                        const float dx = bones.World[i].x - bones.World[j].x;
                        const float dy = bones.World[i].y - bones.World[j].y;
                        const float lateral = std::sqrt(dx * dx + dy * dy);
                        // 横向距离够大, 说明是左右两侧的对称骨, 不能连
                        if (lateral > height * 0.12f) continue;
                    }
                }

                // 候选里挑残差最小的; 残差打平时选更近的父
                const float score = residual + worldDist * 0.01f;
                if (score < bestResidual) {
                    bestResidual = score;
                    bestParent = static_cast<int>(j);
                }
            }

            out.Parent[i] = bestParent;
        }

        // ---- 断环 ----
        // 每个点沿父链最多走 count 步, 走不完就是有环, 切断它。
        // (对称互连已在打分阶段排除, 这里只处理成环) 
        for (size_t i = 0; i < count; ++i) {
            int cursor = static_cast<int>(i);
            int steps = 0;
            while (cursor >= 0 && steps <= static_cast<int>(count)) {
                cursor = out.Parent[static_cast<size_t>(cursor)];
                ++steps;
            }
            if (steps > static_cast<int>(count)) out.Parent[i] = -1;
        }

        // ---- 选根 ----
        // 之前选"z 最低"是错的: 脚骨 z 最低, 结果整副骨架都往两脚之间汇。
        // 真正的根骨(骨盆/root)特征是:
        //   1) 没有父;
        //   2) 高度接近骨架中段偏下 (骨盆大约在 45%~60% 高度);
        //   3) 以它为根能覆盖最多骨骼 —— 这一条最关键。
        // 所以先算每个候选根的覆盖数量, 再挑"覆盖最多 + 高度合理"的那个。
        int rootIndex = -1;
        int bestCoverage = -1;
        float bestRootScore = std::numeric_limits<float>::max();

        // 骨架自身的高度范围, 用来判断"中段"
        float lowZ = std::numeric_limits<float>::max();
        float highZ = -std::numeric_limits<float>::max();
        for (const Vec3 &point : out.World) {
            if (!point.IsFinite()) continue;
            lowZ = std::min(lowZ, point.z);
            highZ = std::max(highZ, point.z);
        }
        const float heightSpan =
            (std::isfinite(lowZ) && std::isfinite(highZ)) ? (highZ - lowZ) : height;
        const float footZ = std::isfinite(lowZ) ? lowZ : 0.0f;

        for (size_t i = 0; i < count; ++i) {
            if (out.Parent[i] != -1) continue;
            if (!out.World[i].IsFinite()) continue;

            // 覆盖数: 有多少骨骼的父链最终走到 i
            int coverage = 0;
            for (size_t k = 0; k < count; ++k) {
                int cursor = static_cast<int>(k);
                int steps = 0;
                while (cursor >= 0 && steps <= static_cast<int>(count)) {
                    if (cursor == static_cast<int>(i)) {
                        ++coverage;
                        break;
                    }
                    cursor = out.Parent[static_cast<size_t>(cursor)];
                    ++steps;
                }
            }

            // 高度分: 骨盆位置最理想, 偏离越多罚得越多
            const float rel = (out.World[i].z - footZ) / heightSpan;
            const float heightPenalty =
                std::fabs(rel - 0.52f) * heightSpan * 2.0f;

            // 覆盖数优先, 覆盖相同再比高度
            const float score = -static_cast<float>(coverage) * 1000.0f +
                                heightPenalty;

            if (coverage > bestCoverage ||
                (coverage == bestCoverage && score < bestRootScore)) {
                bestCoverage = coverage;
                bestRootScore = score;
                rootIndex = static_cast<int>(i);
            }
        }

        // 兜底: 一个"无父"的都没有说明整条父链断了, 退化到几何推导
        if (rootIndex < 0) {
            out.Valid = false;
            return false;
        }

        out.RootIndex = rootIndex;
        out.Valid = true;

        // ---- 接回孤儿骨骼 ----
        // 残差筛得太狠时, 一部分骨骼会变成"无父孤儿", 各自成簇 ——
        // 画面上就是「左右手各自连成一条线, 剩下的各自汇聚到一个点」。
        // 这里把孤儿挂到最近的、已经连上主树的骨骼上, 保证整副骨架是一棵树。
        for (size_t i = 0; i < count; ++i) {
            if (out.Parent[i] != -1) continue;
            if (static_cast<int>(i) == rootIndex) continue;
            if (!out.World[i].IsFinite()) continue;

            float bestDist = std::numeric_limits<float>::max();
            int bestHost = -1;

            for (size_t j = 0; j < count; ++j) {
                if (i == j) continue;
                if (out.Parent[j] == -1 && static_cast<int>(j) != rootIndex) {
                    continue; // 只挂到已经连上主树的骨骼上
                }
                if (!out.World[j].IsFinite()) continue;

                const float dist = Vec3::Distance(out.World[i], out.World[j]);
                if (!std::isfinite(dist) || dist <= 0.01f) continue;
                if (dist > height * 0.35f) continue; // 太远的不硬接

                // 同样排除对称配对, 避免又连出横穿身体的线
                const float dz = std::fabs(out.World[i].z - out.World[j].z);
                if (dz < height * 0.06f) {
                    const float dx = out.World[i].x - out.World[j].x;
                    const float dy = out.World[i].y - out.World[j].y;
                    if (std::sqrt(dx * dx + dy * dy) > height * 0.12f) continue;
                }

                if (dist < bestDist) {
                    bestDist = dist;
                    bestHost = static_cast<int>(j);
                }
            }

            if (bestHost >= 0) out.Parent[i] = bestHost;
        }

        return true;
    }

    // ---- 真实父索引 ----
    // 按 s12 全数据 §七 的链路直读, 不做盲目扫描:
    //   MeshComponent + 0x718 -> USkeletalMesh
    //   SkeletalMesh  + 0x1C8 -> FMeshBoneInfo[] 数据
    //   SkeletalMesh  + 0x1D0 -> 数量
    // 每个条目 0x0C 字节, +0x08 是父骨索引。
    bool ReadParentIndex(Reader *reader, uint64_t mesh, ParentScanResult &out) {
        out = ParentScanResult{};
        if (reader == nullptr || mesh < Offset::MinValidPointer) return false;

        uint64_t skeletalMesh = 0;
        if (!reader->Read(mesh + Offset::Mesh_SkeletalMesh, skeletalMesh)) {
            return false;
        }
        if (skeletalMesh < Offset::MinValidPointer ||
            skeletalMesh > Offset::MaxValidPointer) {
            return false;
        }

        uint64_t data = 0;
        int32_t count = 0;
        if (!reader->Read(skeletalMesh + Offset::SkeletalMesh_RefBones, data)) {
            return false;
        }
        if (!reader->Read(skeletalMesh + Offset::SkeletalMesh_RefBoneCount,
                          count)) {
            return false;
        }

        if (data < Offset::MinValidPointer || data > Offset::MaxValidPointer) {
            return false;
        }
        if (count < 16 || count > Offset::MaxBoneCount) return false;

        // 抽查前几个条目的父索引是否合法, 拦住"读到了一块无关内存"
        const size_t stride = static_cast<size_t>(Offset::RefBone_Stride);
        int rootCount = 0;
        int rootIndex = -1;
        for (int32_t i = 0; i < count && i < 16; ++i) {
            int32_t parent = -2;
            const uint64_t address =
                data + static_cast<uint64_t>(i) * stride +
                Offset::RefBone_ParentOffset;
            if (!reader->Read(address, parent)) return false;
            if (parent < -1 || parent >= count) return false;
            if (parent == -1) {
                ++rootCount;
                rootIndex = i;
            }
        }
        // 前 16 个里最多只能有一个根, 且必须是第 0 个
        if (rootCount > 1) return false;
        if (rootCount == 1 && rootIndex != 0) return false;

        out.SkeletalMesh = skeletalMesh;
        out.Data = data;
        out.Count = count;
        out.RootIndex = rootCount == 1 ? 0 : -1;
        return true;
    }

    bool BuildBoneTreeFromParent(Reader *reader, const RawBones &bones,
                                 const ParentScanResult &scan, BoneTree &out) {
        out = BoneTree{};
        if (reader == nullptr || scan.Count <= 0 || scan.Data == 0) return false;
        if (!bones.Valid || bones.World.empty()) return false;

        // 姿态变换数组和骨架定义数组的骨骼数必须一致, 否则索引对不上,
        // 硬连只会更乱 —— 这种情况直接放弃, 让它退回几何推导。
        if (static_cast<size_t>(scan.Count) != bones.World.size()) return false;

        const size_t stride = static_cast<size_t>(Offset::RefBone_Stride);
        std::vector<int32_t> parents(static_cast<size_t>(scan.Count), -1);

        // 逐条读父索引(每条 4 字节, 条目之间隔 0x0C)
        for (int32_t i = 0; i < scan.Count; ++i) {
            int32_t parent = -1;
            const uint64_t address = scan.Data +
                                     static_cast<uint64_t>(i) * stride +
                                     Offset::RefBone_ParentOffset;
            if (!reader->Read(address, parent)) return false;
            if (parent < -1 || parent >= scan.Count) return false;
            parents[static_cast<size_t>(i)] = parent;
        }

        // 校验: 恰好一个根, 且根在下标 0
        int rootCount = 0;
        int rootIndex = -1;
        for (int32_t i = 0; i < scan.Count; ++i) {
            if (parents[static_cast<size_t>(i)] == -1) {
                ++rootCount;
                if (rootIndex < 0) rootIndex = i;
            }
        }
        if (rootCount != 1 || rootIndex != 0) return false;

        out.World = bones.World;
        out.Parent = std::move(parents);
        out.RootIndex = rootIndex;
        out.Valid = true;
        return true;
    }

    bool ValidateBoneTree(const BoneTree &tree, float halfHeight) {
        if (!tree.Valid || tree.World.empty() ||
            tree.World.size() != tree.Parent.size()) {
            return false;
        }

        float height = halfHeight * 2.0f;
        if (!std::isfinite(height) || height < 80.0f || height > 260.0f) {
            height = 180.0f;
        }

        // 1) 每条边不能太长
        int edges = 0;
        int badEdges = 0;
        for (size_t i = 0; i < tree.Parent.size(); ++i) {
            const int parent = tree.Parent[i];
            if (parent < 0 || static_cast<size_t>(parent) >= tree.World.size()) {
                continue;
            }
            ++edges;
            const float distance =
                Vec3::Distance(tree.World[i], tree.World[static_cast<size_t>(parent)]);
            if (!std::isfinite(distance) || distance > height * 1.5f) ++badEdges;
        }
        if (edges == 0) return false;
        if (static_cast<float>(badEdges) / static_cast<float>(edges) > 0.35f) {
            return false;
        }

        // 2) 骨架总高度得像个成年人
        float lowZ = tree.World[0].z;
        float highZ = tree.World[0].z;
        for (const Vec3 &point : tree.World) {
            if (!point.IsFinite()) continue;
            lowZ = std::min(lowZ, point.z);
            highZ = std::max(highZ, point.z);
        }
        const float span = highZ - lowZ;
        if (!std::isfinite(span) || span < height * 0.45f ||
            span > height * 1.8f) {
            return false;
        }

        // 3) 根覆盖度: 从根沿父链能走到的骨骼占多少。
        //    整副骨架应该是一棵树, 根覆盖 80% 以上才算健康。
        //    覆盖率低说明父链碎成一堆小簇, 画出来就是「各自连成一条线,
        //    各自汇聚一点」那种样子 —— 之前脚部当根时就是这个症状。
        int reachable = 0;
        for (size_t i = 0; i < tree.Parent.size(); ++i) {
            int cursor = static_cast<int>(i);
            int steps = 0;
            while (cursor >= 0 && steps <= static_cast<int>(tree.Parent.size())) {
                if (cursor == tree.RootIndex) {
                    ++reachable;
                    break;
                }
                cursor = tree.Parent[static_cast<size_t>(cursor)];
                ++steps;
            }
        }
        const float coverage =
            static_cast<float>(reachable) / static_cast<float>(tree.Parent.size());
        if (coverage < 0.80f) return false;

        return true;
    }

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

    void BuildPose(const RawBones &bones, const Vec3 &root, float halfHeight,
                   float yawDeg, Pose &out) {
        DerivePose(bones, root, halfHeight, yawDeg, out);
        if (!out.Valid) return;

        // 手动索引覆盖
        for (int k = 0; k < KeyCount; ++k) {
            const int index = ManualBones[k];
            if (index < 0) continue;
            if (static_cast<size_t>(index) >= bones.World.size()) continue;
            out.Points[k] = bones.World[static_cast<size_t>(index)];
            out.Sources[k] = index;
        }
    }
}

namespace Player {

    bool IsValidPointer(uint64_t address) {
        return address > Offset::MinValidPointer &&
               address < Offset::MaxValidPointer && (address % 4) == 0;
    }

    bool ReadArmors(Reader *reader, uint64_t pawn, Entity &out) {
        out.Armors.clear();
        out.HeadLevel = 0;
        out.BodyLevel = 0;

        if (reader == nullptr || pawn < Offset::MinValidPointer) return false;

        uint64_t equipValue = 0;
        if (!reader->Read(pawn + Offset::EquipComp, equipValue)) return false;

        // 组件可能是对象指针, 也可能是内联缓存: 两种基址都试
        uintptr_t bases[2] = {0, 0};
        int baseCount = 0;

        // 数据包 0x25A0+0x1E8 是纯加法, 内联优先; 指针解释留作备用。
        if (equipValue != 0) {
            bases[baseCount++] = pawn + Offset::EquipComp;
        }
        if (equipValue >= Offset::MinValidPointer &&
            equipValue <= Offset::MaxValidPointer) {
            bases[baseCount++] = static_cast<uintptr_t>(equipValue);
        }
        if (baseCount == 0) return false;

        for (int b = 0; b < baseCount; ++b) {
            const uintptr_t equip = bases[b];

            uint64_t data = 0;
            int32_t count = 0;
            if (!reader->Read(equip + Offset::Equip_ArmorArray, data)) continue;
            if (!reader->Read(equip + Offset::Equip_ArmorArray + 8, count)) {
                count = 0;
            }

            if (data < Offset::MinValidPointer ||
                data > Offset::MaxValidPointer) {
                continue;
            }
            if (count <= 0 || count > Offset::MaxEquipSlots) {
                count = Offset::MaxEquipSlots;
            }

            std::vector<ArmorSlot> slots;
            for (int32_t i = 0; i < count; ++i) {
                const uint64_t address =
                    data + static_cast<uint64_t>(i) * Offset::ArmorInfo_Stride;

                uint8_t buffer[Offset::ArmorInfo_Stride] = {};
                if (!reader->Read(address, buffer, sizeof(buffer))) break;

                ArmorSlot slot;
                std::memcpy(&slot.Type, buffer + Offset::ArmorInfo_Type, 4);
                std::memcpy(&slot.ItemId, buffer + Offset::ArmorInfo_ItemID, 4);
                std::memcpy(&slot.Durability,
                            buffer + Offset::ArmorInfo_Durability, 4);
                std::memcpy(&slot.MaxDurability,
                            buffer + Offset::ArmorInfo_MaxDurability, 4);
                std::memcpy(&slot.Level, buffer + Offset::ArmorInfo_Level, 4);

                if (slot.ItemId == 0) continue;
                if (slot.ItemId > 0x10000000u) continue;
                if (slot.Level < 0 || slot.Level > 10) continue;
                if (slot.Durability < 0 || slot.Durability > 500000) continue;
                if (slot.MaxDurability < 0 ||
                    slot.MaxDurability > 500000) {
                    continue;
                }

                slots.push_back(slot);
            }

            if (slots.empty()) continue;

            out.Armors = std::move(slots);

            // 头盔 / 护甲等级: 按 s12 全数据的 EEquipmentType 判定。
            //   Helmet = 1, BreastPlate = 5, None = 0 (None 不是槽位, 必须忽略)
            // 旧实现把 0 当头盔、1 当护甲, 等于永远读不到护甲, 且头盔等级
            // 会被算成护甲。这里改成显式枚举, 未知类型不参与统计。
            int bestHead = 0;
            int bestBody = 0;
            bool anyTyped = false;
            for (const ArmorSlot &slot : out.Armors) {
                if (slot.Level <= 0) continue;
                if (slot.Type == Offset::EquipType_Helmet) {
                    bestHead = std::max(bestHead, slot.Level);
                    anyTyped = true;
                } else if (slot.Type == Offset::EquipType_BreastPlate) {
                    bestBody = std::max(bestBody, slot.Level);
                    anyTyped = true;
                }
            }

            // 类型完全没命中(数据源给了非标准枚举值)时, 才退回按槽位顺序。
            if (!anyTyped) {
                int index = 0;
                for (const ArmorSlot &slot : out.Armors) {
                    if (slot.Level <= 0) continue;
                    if (index == 0) {
                        bestHead = slot.Level;
                    } else {
                        bestBody = slot.Level;
                    }
                    ++index;
                }
            }

            out.HeadLevel = bestHead;
            out.BodyLevel = bestBody;
            return true;
        }

        return false;
    }

    // ---- 干员名标定 ----
    // 数据包没给干员偏移。三套 ID 都试:
    //   1) 白狐外观 ID (88000000030 这类, 按 8 字节扫);
    //   2) ii 旧表 2100654xxx;
    //   3) 白狐干员编号 (10007 这类)。
    // 命中即记住 (基准 + 偏移 + 宽度), 之后按偏移直读。失败 30 秒冷却。
    static int32_t g_heroOffset = -2; // -2 未标定, -1 上次失败, >=0 已标定
    static bool g_heroFromPawn = false;
    static int g_heroWidth = 4; // 4 = 32 位编号, 8 = 64 位外观 ID
    static uint64_t g_heroProbeTimeMs = 0;

    static uint64_t HeroClockMs() {
        using namespace std::chrono;
        return static_cast<uint64_t>(
            duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
                .count());
    }

    bool ProbeHero(Reader *reader, Entity &out) {
        if (reader == nullptr) return false;

        if (g_heroOffset >= 0) {
            const uint64_t base = g_heroFromPawn ? out.Address : out.PlayerState;
            if (base < Offset::MinValidPointer ||
                base > Offset::MaxValidPointer) {
                return false;
            }
            if (g_heroWidth == 8) {
                int64_t appearance = 0;
                if (!reader->Read(base + static_cast<uintptr_t>(g_heroOffset),
                                  appearance)) {
                    return false;
                }
                const std::string *name = DFM::HeroNameByAppearance(appearance);
                if (name == nullptr) return false;
                out.HeroAppearance = appearance;
                out.HeroName = *name;
                return true;
            }
            int32_t code = 0;
            if (!reader->Read(base + static_cast<uintptr_t>(g_heroOffset),
                              code)) {
                return false;
            }
            if (!DFM::IsKnownHero(code)) return false;
            out.HeroId = code;
            if (const std::string *name = DFM::HeroName(code)) {
                out.HeroName = *name;
            }
            return true;
        }

        const uint64_t now = HeroClockMs();
        if (g_heroOffset == -1 && now - g_heroProbeTimeMs < 30000) return false;
        if (g_heroProbeTimeMs != 0 && now - g_heroProbeTimeMs < 3000) {
            return false;
        }
        g_heroProbeTimeMs = now;

        struct Candidate {
            uint64_t base;
            bool fromPawn;
            uintptr_t limit;
        };
        const Candidate candidates[] = {
            {out.PlayerState, false, 0x1000},
            {out.Address, true, 0x2000},
        };

        // 先扫 64 位外观 ID: 11 位数独特性高, 误报最少。
        for (const Candidate &candidate : candidates) {
            if (candidate.base < Offset::MinValidPointer ||
                candidate.base > Offset::MaxValidPointer) {
                continue;
            }
            for (uintptr_t off = 0; off + sizeof(int64_t) <= candidate.limit;
                 off += 4) {
                int64_t appearance = 0;
                if (!reader->Read(candidate.base + off, appearance)) continue;
                const std::string *name = DFM::HeroNameByAppearance(appearance);
                if (name == nullptr) continue;

                g_heroOffset = static_cast<int32_t>(off);
                g_heroFromPawn = candidate.fromPawn;
                g_heroWidth = 8;
                out.HeroAppearance = appearance;
                out.HeroName = *name;
                __android_log_print(
                    ANDROID_LOG_INFO, "DFM_HERO",
                    "干员标定(外观): %s+0x%lx id=%lld name=%s",
                    candidate.fromPawn ? "pawn" : "ps",
                    static_cast<unsigned long>(off),
                    static_cast<long long>(appearance),
                    out.HeroName.c_str());
                return true;
            }
        }

        // 再扫 32 位代号: 旧表 2100654xxx + 白狐编号。
        for (const Candidate &candidate : candidates) {
            if (candidate.base < Offset::MinValidPointer ||
                candidate.base > Offset::MaxValidPointer) {
                continue;
            }
            for (uintptr_t off = 0; off + sizeof(int32_t) <= candidate.limit;
                 off += 4) {
                int32_t code = 0;
                if (!reader->Read(candidate.base + off, code)) continue;
                if (!DFM::IsKnownHero(code)) continue;

                g_heroOffset = static_cast<int32_t>(off);
                g_heroFromPawn = candidate.fromPawn;
                g_heroWidth = 4;
                out.HeroId = code;
                if (const std::string *name = DFM::HeroName(code)) {
                    out.HeroName = *name;
                }
                __android_log_print(
                    ANDROID_LOG_INFO, "DFM_HERO",
                    "干员标定(编号): %s+0x%lx code=%d name=%s",
                    candidate.fromPawn ? "pawn" : "ps",
                    static_cast<unsigned long>(off), code,
                    out.HeroName.c_str());
                return true;
            }
        }

        g_heroOffset = -1;
        __android_log_print(ANDROID_LOG_INFO, "DFM_HERO",
                            "PlayerState/Pawn 前段没有干员 ID, 30 秒后重试");
        return false;
    }

    // 根坐标不可用时, 用 Mesh 的骨骼包围盒兜底定位 (只依赖 Mesh)
    bool BuildEntityFromBones(Reader *reader, uint64_t pawn, Entity &out) {
        out = Entity{};
        if (reader == nullptr || !IsValidPointer(pawn)) return false;

        uint64_t mesh = 0;
        if (!reader->Read(pawn + Offset::Mesh, mesh)) return false;
        if (!IsValidPointer(mesh)) return false;

        float halfHeight = 0.0f;
        uint64_t capsule = 0;
        if (reader->Read(pawn + Offset::CapsuleComponent, capsule) &&
            capsule >= Offset::MinValidPointer) {
            reader->Read(capsule + Offset::CapsuleHalfHeight, halfHeight);
        }
        if (!std::isfinite(halfHeight) || halfHeight < 10.0f ||
            halfHeight > 400.0f) {
            halfHeight = 90.0f;
        }

        // 首选骨骼包围盒: 位置和画出来的骨架用同一份数据, 不会出现
        // 框贴在身上、骨架却偏半身的情况。
        Skeleton::RawBones bones;
        if (Skeleton::ReadRawBones(reader, mesh, Vec3::Zero(), bones) &&
            bones.World.size() >= 8) {
            Vec3 low = bones.World[0];
            Vec3 high = bones.World[0];
            for (const Vec3 &point : bones.World) {
                low.x = std::min(low.x, point.x);
                low.y = std::min(low.y, point.y);
                low.z = std::min(low.z, point.z);
                high.x = std::max(high.x, point.x);
                high.y = std::max(high.y, point.y);
                high.z = std::max(high.z, point.z);
            }

            const float height = high.z - low.z;
            if (std::isfinite(height) && height > 60.0f && height < 320.0f) {
                out.Address = pawn;
                out.Mesh = mesh;
                // 统一语义: WorldLocation 是角色中心, 不是脚底
                out.WorldLocation =
                    Vec3((low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f,
                         (low.z + high.z) * 0.5f);
                out.CapsuleHalfHeight =
                    std::clamp(height * 0.5f, 50.0f, 150.0f);
                return true;
            }
        }

        // 兜底: Mesh 的 ComponentToWorld 平移。UE 里 Mesh 相对胶囊下移半个
        // 身高, 平移落在脚底, 这里加回半身高换成交付坐标。
        BoneTransform component;
        if (reader->Read(mesh + Offset::Mesh_ComponentToWorld, component) &&
            std::isfinite(component.Translation.x) &&
            std::isfinite(component.Translation.y) &&
            std::isfinite(component.Translation.z) &&
            !component.Translation.IsZero()) {
            out.Address = pawn;
            out.Mesh = mesh;
            out.WorldLocation = component.Translation;
            out.WorldLocation.z += halfHeight;
            out.CapsuleHalfHeight = halfHeight;
            return true;
        }

        return false;
    }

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

    bool ReadEntity(Reader *reader, uint64_t pawn, Entity &out, bool full) {
        out = Entity{};
        if (reader == nullptr || !IsValidPointer(pawn)) return false;

        uint64_t root = 0;
        if (!reader->Read(pawn + Offset::RootComponent, root)) return false;
        if (!IsValidPointer(root)) return false;

        Vec3 location;
        if (!reader->Read(root + Offset::RelativeLocation, location)) return false;
        if (!location.IsFinite() || location.IsZero()) return false;

        out.Address = pawn;
        out.RootComponent = root;
        out.WorldLocation = location;

        Rotator facing;
        if (reader->Read(root + Offset::RelativeRotation, facing) &&
            facing.IsFinite()) {
            out.Facing = facing;
        }

        uint64_t capsule = 0;
        if (reader->Read(pawn + Offset::CapsuleComponent, capsule) &&
            IsValidPointer(capsule)) {
            out.CapsuleComponent = capsule;

            float halfHeight = 0.0f;
            if (reader->Read(capsule + Offset::CapsuleHalfHeight, halfHeight) &&
                std::isfinite(halfHeight) && halfHeight > 40.0f &&
                halfHeight < 150.0f) {
                out.CapsuleHalfHeight = halfHeight;
            }

            float radius = 0.0f;
            if (reader->Read(capsule + Offset::CapsuleRadius, radius) &&
                std::isfinite(radius) && radius > 1.0f && radius < 300.0f) {
                out.CapsuleRadius = radius;
            }
        }

        uint64_t mesh = 0;
        if (reader->Read(pawn + Offset::Mesh, mesh) && IsValidPointer(mesh)) {
            out.Mesh = mesh;
        }

        if (full) ReadDetail(reader, out);
        return true;
    }

    // ---- 名字偏移自标定 ----
    // 旧数据 名字 = pawn+0x390 -> +0x378 (FString)。版本一换这里就失效,
    // 所以固定偏移读不到时, 在前段扫 FString, 命中一次就缓存偏移+宽度。
    static int32_t g_nameOffset = -2; // -2 未标定, -1 上次失败, >=0 已标定
    static int g_nameWidth = 0;       // 4 / 2 字节 TCHAR
    static bool g_nameFromPawn = false;
    static uint64_t g_nameProbeMs = 0;

    static bool ProbeName(Reader *reader, Entity &out) {
        if (reader == nullptr) return false;

        const uint64_t now = HeroClockMs();
        if (g_nameOffset == -1 && now - g_nameProbeMs < 30000) return false;
        if (g_nameProbeMs != 0 && now - g_nameProbeMs < 2000) return false;
        g_nameProbeMs = now;

        struct Source {
            uint64_t base;
            uint32_t range;
            bool fromPawn;
        };
        const Source sources[] = {
            {out.PlayerState, 0x800, false},
            {out.Address, 0x2000, true},
        };

        for (const Source &source : sources) {
            if (source.base < Offset::MinValidPointer ||
                source.base > Offset::MaxValidPointer) {
                continue;
            }

            // 一个 PlayerState 里往往有好几个 FString ([Def] 这类状态标签),
            // 逐个试, 只认像玩家名的那个。
            uint32_t cursor = 0;
            for (int guard = 0; guard < 24 && cursor + 0x10 < source.range;
                 ++guard) {
                int width = 0;
                const int32_t off = Names::ProbeFString(
                    reader, source.base + cursor, source.range - cursor, width);
                if (off < 0) break;

                const uint32_t fieldOffset = cursor + static_cast<uint32_t>(off);
                std::string name;
                if (Names::ReadFString(reader, source.base + fieldOffset, name,
                                       width) &&
                    Names::PlausiblePlayerName(name)) {
                    g_nameOffset = static_cast<int32_t>(fieldOffset);
                    g_nameWidth = width;
                    g_nameFromPawn = source.fromPawn;
                    out.Name = name;
                    out.HasName = true;
                    __android_log_print(
                        ANDROID_LOG_INFO, "DFM_NAME",
                        "名字偏移标定: %s+0x%x width=%d name=%s",
                        source.fromPawn ? "pawn" : "ps", fieldOffset, width,
                        name.c_str());
                    return true;
                }
                cursor = fieldOffset + 0x10;
            }
        }

        g_nameOffset = -1;
        __android_log_print(ANDROID_LOG_INFO, "DFM_NAME",
                            "PlayerState/Pawn 前段没扫到 FString, 30 秒后重试");
        return false;
    }

    // ---- 血量偏移自标定 ----
    // 旧数据 血量 = pawn+0x10E8+0x280+0x3C, 上限 = +0x54。版本一换就对不上,
    // 所以在 Pawn 内联区和它前段的组件对象里扫「当前值 + 上限」的 float 对,
    // 按整数上限 / 满血 / 旧偏移 0x13A4 三个特征打分, 取最高分的组合并缓存。
    static int32_t g_healthOffset = -2;     // 当前血量相对基址的偏移
    static uint32_t g_healthMaxDelta = 0;   // 上限相对当前值的正向偏移
    static int32_t g_healthPointerOff = -1; // Pawn 内组件指针偏移, -1 = 内联
    static uint64_t g_healthProbeMs = 0;

    static bool ProbeHealth(Reader *reader, uint64_t pawn, Entity &out) {
        if (reader == nullptr || pawn == 0) return false;

        const uint64_t now = HeroClockMs();
        if (g_healthOffset == -1 && now - g_healthProbeMs < 30000) return false;
        if (g_healthProbeMs != 0 && now - g_healthProbeMs < 2000) return false;
        g_healthProbeMs = now;

        struct Best {
            int32_t off = -1;
            uint32_t delta = 0;
            int32_t pointerOff = -1;
            float current = 0.0f;
            float maxHealth = 0.0f;
            int score = -1000;
        } best;

        auto consider = [&](int32_t pointerOff, int32_t off, uint32_t delta,
                            float current, float maxHealth) {
            int score = 0;
            const float rounded = std::round(maxHealth);
            // 上限一般是 100 / 150 / 200 这类整数
            if (std::fabs(maxHealth - rounded) < 0.01f) score += 3;
            // 满血时两个值相等
            if (std::fabs(maxHealth - current) < 0.5f) score += 2;
            // 旧偏移 0x13A4 一带优先 (只对 Pawn 内联)
            if (pointerOff < 0 && off > 0x1000 && off < 0x1800) score += 2;
            if (rounded == 100.0f || rounded == 120.0f ||
                rounded == 150.0f || rounded == 200.0f) {
                score += 1;
            }
            if (score > best.score) {
                best.pointerOff = pointerOff;
                best.off = off;
                best.delta = delta;
                best.current = current;
                best.maxHealth = maxHealth;
                best.score = score;
            }
        };

        auto scan = [&](int32_t pointerOff, uint64_t base, int32_t limit) {
            for (int32_t off = 0; off + 0x60 < limit; off += 4) {
                float current = 0.0f;
                if (!reader->Read(base + static_cast<uint64_t>(off), current)) {
                    continue;
                }
                if (!(current > 0.5f && current < 300.0f)) continue;

                for (uint32_t delta = 0x8; delta <= 0x40; delta += 4) {
                    float maxHealth = 0.0f;
                    if (!reader->Read(
                            base + static_cast<uint64_t>(off) + delta,
                            maxHealth)) {
                        continue;
                    }
                    if (!(maxHealth >= 50.0f && maxHealth <= 400.0f)) continue;
                    if (maxHealth + 0.01f < current) continue;
                    consider(pointerOff, off, delta, current, maxHealth);
                }
            }
        };

        // 1) Pawn 内联区
        scan(-1, pawn, 0x2000);

        // 2) Pawn 前段里像指针的字段: 组件的属性集可能挂在对象里
        if (best.score < 6) {
            std::vector<uint64_t> objects;
            for (int32_t off = 0; off + 8 <= 0x2000 && objects.size() < 16;
                 off += 8) {
                uint64_t ptr = 0;
                if (!reader->Read(pawn + static_cast<uint64_t>(off), ptr)) {
                    continue;
                }
                if (ptr < Offset::MinValidPointer ||
                    ptr > Offset::MaxValidPointer) {
                    continue;
                }
                if (std::find(objects.begin(), objects.end(), ptr) !=
                    objects.end()) {
                    continue;
                }
                objects.push_back(ptr);
                scan(off, ptr, 0x800);
            }
        }

        if (best.off < 0 || best.score < 4) {
            g_healthOffset = -1;
            __android_log_print(
                ANDROID_LOG_INFO, "DFM_HEALTH",
                "Pawn 前段没扫到血量对, 30 秒后重试 (best off=0x%x score=%d)",
                best.off, best.score);
            return false;
        }

        g_healthOffset = best.off;
        g_healthMaxDelta = best.delta;
        g_healthPointerOff = best.pointerOff;
        out.Health = best.current;
        out.MaxHealth = best.maxHealth;
        __android_log_print(
            ANDROID_LOG_INFO, "DFM_HEALTH",
            "血量偏移标定: %s+0x%x 字段=0x%x current=%.0f max=%.0f score=%d",
            best.pointerOff < 0 ? "pawn" : "ptr",
            best.pointerOff < 0 ? best.off : best.pointerOff, best.off,
            best.current, best.maxHealth, best.score);
        return true;
    }

    static bool ReadHealthValue(Reader *reader, uint64_t pawn, Entity &out) {
        if (reader == nullptr || g_healthOffset < 0) return false;

        uint64_t base = pawn;
        if (g_healthPointerOff >= 0) {
            uint64_t ptr = 0;
            if (!reader->Read(pawn + static_cast<uint64_t>(g_healthPointerOff),
                              ptr)) {
                return false;
            }
            if (ptr < Offset::MinValidPointer || ptr > Offset::MaxValidPointer) {
                return false;
            }
            base = ptr;
        }

        float current = 0.0f;
        if (!reader->Read(base + static_cast<uint64_t>(g_healthOffset),
                          current)) {
            return false;
        }
        if (!std::isfinite(current) || current < 0.0f || current > 5000.0f) {
            return false;
        }

        float maxHealth = 0.0f;
        reader->Read(base + static_cast<uint64_t>(g_healthOffset) +
                         g_healthMaxDelta,
                     maxHealth);
        if (!std::isfinite(maxHealth) || maxHealth < 0.0f ||
            maxHealth > 5000.0f) {
            maxHealth = 0.0f;
        }

        out.Health = current;
        out.MaxHealth = maxHealth;
        return true;
    }

    bool ReadDetail(Reader *reader, Entity &out) {
        if (reader == nullptr || out.Address == 0) return false;

        const uint64_t pawn = out.Address;

        uint64_t playerState = 0;
        if (reader->Read(pawn + Offset::PlayerState, playerState) &&
            IsValidPointer(playerState)) {
            out.PlayerState = playerState;

            uint8_t dead = 0;
            if (reader->Read(playerState + Offset::PS_bDead, dead)) {
                out.IsDead = dead != 0;
            }

        }

        // 名字: s12 全数据核对 PlayerState+0x470 是 FString 昵称。
        // 依次: 自标定偏移 > +0x470 > 旧版 +0x378 > 前段扫描。
        if (!out.HasName) {
            std::string name;
            if (g_nameOffset >= 0) {
                const uint64_t base = g_nameFromPawn ? out.Address : out.PlayerState;
                if (base >= Offset::MinValidPointer &&
                    Names::ReadFString(
                        reader, base + static_cast<uint64_t>(g_nameOffset),
                        name, g_nameWidth) &&
                    !name.empty()) {
                    out.Name = std::move(name);
                    out.HasName = true;
                }
            } else if (out.PlayerState != 0 &&
                       Names::ReadFString(
                           reader, out.PlayerState + Offset::PS_PlayerName,
                           name) &&
                       Names::PlausiblePlayerName(name)) {
                out.Name = std::move(name);
                out.HasName = true;
            } else if (out.PlayerState != 0 &&
                       Names::ReadFString(
                           reader, out.PlayerState + Offset::PS_PlayerNameOld,
                           name) &&
                       Names::PlausiblePlayerName(name)) {
                // 旧版昵称位置, s12 已迁到 +0x470, 这里只做兜底
                out.Name = std::move(name);
                out.HasName = true;
            } else {
                ProbeName(reader, out);
            }
        }

        // 人机/倒地是 1.201 版本里 Pawn 上的内联字段
        uint8_t ai = 0;
        if (reader->Read(pawn + Offset::bIsPlayerAI, ai)) {
            out.IsAI = ai != 0;
        }

        uint8_t knocked = 0;
        if (reader->Read(pawn + Offset::bIsKnockedDown, knocked)) {
            out.KnockedDown = knocked != 0;
        }

        // 数据包: 队伍 0x10F0+0x108, 阵营 0x10F0+0x10C —— 纯偏移加法。
        {
            const uint64_t teamBlock = pawn + Offset::TeamComp;
            int32_t teamId = -1;
            if (reader->Read(teamBlock + Offset::Team_TeamID, teamId)) {
                out.TeamId = teamId;
            }
            int32_t camp = -1;
            if (reader->Read(teamBlock + Offset::Team_CampId, camp)) {
                out.Camp = camp;
            }
        }

        // 数据包: 血量 = pawn+0x10E8+0x280+0x3C, 上限 = +0x54, 头盔耐久 = +0x9C,
        // 护甲耐久 = +0x74。整条链是纯偏移加法 —— 0x10E8 是内联组件, 不能
        // 用 MaybeDeref: 内联结构首字段是 ClassPrivate 指针, 解引用后读到的是垃圾。
        bool healthRead = false;
        auto readHealthAt = [&](uint64_t set) -> bool {
            float current = 0.0f;
            float maxHealth = 0.0f;
            if (!reader->Read(set + Offset::Health_Current, current)) {
                return false;
            }
            if (!reader->Read(set + Offset::Health_Max, maxHealth)) {
                return false;
            }
            if (!std::isfinite(current) || !std::isfinite(maxHealth)) {
                return false;
            }
            if (current < 0.0f || current > 5000.0f) return false;
            if (maxHealth < 0.0f || maxHealth > 5000.0f) return false;
            if (maxHealth > 0.0f && current > maxHealth * 1.05f) return false;

            out.Health = current;
            out.MaxHealth = maxHealth;

            float value = 0.0f;
            if (reader->Read(set + Offset::Health_HeadAttr, value) &&
                std::isfinite(value)) {
                out.HeadAttr = value;
            }
            if (reader->Read(set + Offset::Health_BodyAttr, value) &&
                std::isfinite(value)) {
                out.BodyAttr = value;
            }
            return true;
        };

        // 1) 数据原意: 组件内联在 Pawn 里
        healthRead = readHealthAt(pawn + Offset::HealthComp + Offset::HealthSet);

        // 2) 版本把组件改成指针时: *(pawn+0x10E8) + 0x280
        if (!healthRead) {
            uint64_t component = 0;
            if (reader->Read(pawn + Offset::HealthComp, component) &&
                component >= Offset::MinValidPointer &&
                component <= Offset::MaxValidPointer) {
                healthRead = readHealthAt(component + Offset::HealthSet);
            }
        }

        // 3) 之前自标定出来的偏移
        if (!healthRead) {
            healthRead = ReadHealthValue(reader, pawn, out);
        }

        // 4) 全试完都没有: 扫 Pawn 前段自己找
        if (!healthRead) {
            ProbeHealth(reader, pawn, out);
        }

        // 数据包: 开镜判断 0x1048+0x37A —— Blackboard 内联, 纯加法。
        {
            uint8_t ads = 0;
            if (reader->Read(pawn + Offset::Blackboard + Offset::BB_bIsInADS,
                             ads)) {
                out.IsADS = ads != 0;
            }
        }

        // 数据包: 开火判断 0x1358+0x108 —— 纯加法。
        {
            uint8_t firing = 0;
            if (reader->Read(
                    pawn + Offset::FireComp + Offset::FireComp_bIsFiring,
                    firing)) {
                out.IsFiring = firing != 0;
            }
        }

        // 数据包: 武器对象 = *(pawn+0x1048+0x5A8), 武器号 = *(武器+0x838)。
        // Blackboard 是内联结构, 直接加偏移读指针, 不能先 MaybeDeref。
        std::string className;
        uintptr_t bbWeapon = 0;
        {
            uint64_t value = 0;
            if (reader->Read(pawn + Offset::Blackboard + Offset::BB_WeaponPtr,
                             value) &&
                value >= Offset::MinValidPointer &&
                value <= Offset::MaxValidPointer) {
                bbWeapon = static_cast<uintptr_t>(value);
            }
            // 备用: Blackboard 本身是对象指针的写法
            if (bbWeapon == 0) {
                const uintptr_t blackboard =
                    Offset::MaybeDeref(reader, pawn + Offset::Blackboard);
                if (blackboard != 0) {
                    bbWeapon = Offset::MaybeDeref(
                        reader, blackboard + Offset::BB_WeaponPtr);
                }
            }
        }

        uint64_t cachedValue = 0;
        reader->Read(pawn + Offset::CacheCurWeapon, cachedValue);
        const uintptr_t cacheWeapon =
            (cachedValue >= Offset::MinValidPointer &&
             cachedValue <= Offset::MaxValidPointer)
                ? static_cast<uintptr_t>(cachedValue)
                : 0;

        const uintptr_t weaponSources[2] = {bbWeapon, cacheWeapon};
        for (uintptr_t source : weaponSources) {
            if (source < Offset::MinValidPointer ||
                source > Offset::MaxValidPointer) {
                continue;
            }

            uint64_t rawWeapon = 0;
            if (reader->Read(source + Offset::Weapon_ItemID, rawWeapon)) {
                int64_t weaponCode = static_cast<int64_t>(rawWeapon);
                // 完整 11 位命中不了时, 按低 32 位的 9 位旧代号再试一次。
                if (DFM::WeaponName(weaponCode) == nullptr) {
                    const int64_t low =
                        static_cast<int64_t>(static_cast<int32_t>(rawWeapon));
                    if (low != 0 && DFM::WeaponName(low) != nullptr) {
                        weaponCode = low;
                    }
                }
                if (DFM::WeaponName(weaponCode) != nullptr) {
                    out.WeaponId = weaponCode;
                } else if (out.WeaponId == 0 && weaponCode != 0) {
                    out.WeaponId = weaponCode;
                }
            }

            if (className.empty()) {
                const std::string *name = UObject::ClassName(reader, source);
                // 只认武器类名, 避免 CacheCurWeapon / Blackboard 里别的对象
                // 把类名带进来, 屏幕上出现一串和手持无关的字。
                const bool looksLikeWeapon =
                    name != nullptr &&
                    (name->find("Weapon") != std::string::npos ||
                     name->find("Knife") != std::string::npos ||
                     name->find("Melee") != std::string::npos ||
                     name->find("Gun") != std::string::npos);
                if (looksLikeWeapon) {
                    className = *name;
                    // BP_Weapon_M4A1_C -> M4A1
                    if (className.size() > 3 &&
                        className.compare(className.size() - 2, 2, "_C") == 0) {
                        className.resize(className.size() - 2);
                    }
                    if (className.rfind("BP_", 0) == 0) {
                        className.erase(0, 3);
                    }
                    if (className.rfind("Weapon_", 0) == 0) {
                        className.erase(0, 7);
                    }
                    for (char &c : className) {
                        if (c == '_') c = ' ';
                    }
                }
            }

            if (DFM::WeaponName(out.WeaponId) != nullptr) break;
        }

        ReadArmors(reader, pawn, out);

        // 手持: 玩家自填的物品表 > DFM 武器表(1248+白狐补充) > 武器对象类名。
        // 都查不到就留空, 绘制层显示「未知武器」。
        if (out.WeaponId != 0 && out.WeaponId > 0 &&
            out.WeaponId <= 0xFFFFFFFFLL &&
            ItemDB::FindWeapon(static_cast<uint32_t>(out.WeaponId)) != nullptr) {
            out.WeaponName =
                ItemDB::WeaponName(static_cast<uint32_t>(out.WeaponId));
        }
        if (out.WeaponName.empty()) {
            if (const std::string *dfmName = DFM::WeaponName(out.WeaponId)) {
                out.WeaponName = *dfmName;
            }
        }
        if (out.WeaponName.empty() && !className.empty()) {
            out.WeaponName = className;
        }
        if (out.Name.empty()) {
            out.Name = "玩家";
        }

        // 干员名: 只有真人(有 PlayerState、非人机)才值得标定/读取
        if (out.PlayerState != 0 && !out.IsAI) {
            ProbeHero(reader, out);
        }

        // 实机排查: 5 秒打一条完整字段样本, 看哪一项是空的。
        static uint64_t lastDetailLogMs = 0;
        const uint64_t detailNow = HeroClockMs();
        if (detailNow - lastDetailLogMs > 5000) {
            lastDetailLogMs = detailNow;
            __android_log_print(
                ANDROID_LOG_INFO, "DFM_DETAIL",
                "name=%s hero=%s code=%d skin=%lld weapon=%s id=%lld "
                "hp=%.0f/%.0f head=%d body=%d",
                out.Name.c_str(), out.HeroName.c_str(), out.HeroId,
                static_cast<long long>(out.HeroAppearance),
                out.WeaponName.c_str(), static_cast<long long>(out.WeaponId),
                out.Health, out.MaxHealth, out.HeadLevel, out.BodyLevel);
        }

        return true;
    }
}

namespace Game {

    Context Current;

    static std::vector<uint64_t> playerList;
    static std::vector<uint64_t> actorList;

    static constexpr int MaxPlayers = 256;
    static constexpr int MaxActors = 8192;

    const std::vector<uint64_t> &Players() { return playerList; }

    const std::vector<uint64_t> &Actors() { return actorList; }

    bool InitDriver() {
        DriverReady = Memory::DriverReady();
        if (!DriverReady) {
            snprintf(StatusText, sizeof(StatusText),
                     "未检测到 Paradise 驱动, 请先刷入内核驱动");
        }
        return DriverReady;
    }

    bool Attach(const char *package) {
        if (!InitDriver()) return false;

        if (dr == nullptr) {
            dr = new Reader();
            if (dr == nullptr) return false;
        }

        const char *target = (package != nullptr) ? package : Offset::ProcessName;

        const int pid = dr->Attach(target, Offset::ModuleName);
        if (pid <= 0) {
            // 分清两种失败：进程占位但模块没加载（还在启动画面），
            // 和进程都没有。两者重试节奏完全不同，日志要写清楚。
            const int found = Memory::FindPid(target);
            if (found <= 0) {
                snprintf(StatusText, sizeof(StatusText),
                         "未找到 <%s> 进程", target);
                __android_log_print(ANDROID_LOG_INFO, "DFM_INIT",
                                    "attach failed: process <%s> not found",
                                    target);
            } else {
                snprintf(StatusText, sizeof(StatusText),
                         "进程 %d 存在, 但 %s 尚未加载", found,
                         Offset::ModuleName);
                __android_log_print(ANDROID_LOG_INFO, "DFM_INIT",
                                    "attach failed: pid=%d but %s not loaded yet",
                                    found, Offset::ModuleName);
            }
            return false;
        }

        const uintptr_t moduleBase = dr->ModuleBase();
        if (moduleBase < Offset::MinModuleBase) return false;

        libUE4 = static_cast<long int>(moduleBase);
        Gname = static_cast<long int>(moduleBase + Offset::GNamePool);
        Current.Module = moduleBase;

        FName::Init(static_cast<uint64_t>(Gname));
        UObject::ClearClassNameCache();
        ItemDB::Load();

        Initialized = true;
        snprintf(StatusText, sizeof(StatusText), "已附加 PID %d, 模块 0x%llx", pid,
                 static_cast<unsigned long long>(moduleBase));
        return true;
    }

    bool IsAttached() {
        return Initialized && dr != nullptr && dr->IsReady() &&
               Current.Module > Offset::MinModuleBase;
    }

    // ---------------- 自动初始化 ----------------
    // 思路：把「能不能用」拆成一条可逐项检查的链，
    //   驱动 → 进程 → 模块 → World → Level → Actors → GameState
    //   → Controller → 自身 Pawn → 自身坐标 → 相机
    // 每轮把整条链重新走一遍，任何一项挂掉就记下原因、本轮判失败，
    // 下一轮重来。所有项都过才算 Ready，此时才允许出画。
    // 这样偏移过期时看到的是「卡在哪一项」，而不是一片空屏。
    static ProbeReport g_probe;
    static uint64_t g_probeLastMs = 0;
    static int g_probeFailStreak = 0;   // 连续失败次数
    static uint64_t g_probeOkMs = 0;    // 校验通过的时刻

    static uint64_t ProbeNowMs() {
        using namespace std::chrono;
        return static_cast<uint64_t>(
            duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
                .count());
    }

    static void SetFail(const char *reason) {
        if (reason == nullptr) return;
        snprintf(g_probe.FailReason, sizeof(g_probe.FailReason), "%s", reason);
    }

    // 走一遍完整校验链。返回 true 表示所有项都通过。
    static bool VerifyChain(bool log) {
        // 静默标志跨轮次保留：ProbeReport 每次重建，这里先记下来再写回，
        // 否则每次 VerifyChain 都会把 Silent 清掉，界面就又开始弹窗了。
        const bool wasSilent = g_probe.Silent;
        const int silentAfter = g_probe.SilentAfter;

        g_probe = ProbeReport{};
        g_probe.Silent = wasSilent;
        g_probe.SilentAfter = silentAfter;
        g_probe.Attempt = g_probeFailStreak;

        if (!Memory::DriverReady()) {
            g_probe.State = ProbeState::Searching;
            SetFail("内核驱动未就绪");
            return false;
        }
        g_probe.Driver = true;

        if (dr == nullptr || !dr->IsReady()) {
            g_probe.State = ProbeState::Searching;
            SetFail("未附加到游戏进程");
            return false;
        }
        g_probe.Process = true;

        if (Current.Module <= Offset::MinModuleBase) {
            g_probe.State = ProbeState::Searching;
            SetFail("libUE4.so 基址无效");
            return false;
        }
        g_probe.Module = true;

        Reader *reader = dr;
        g_probe.State = ProbeState::Verifying;

        uint64_t world = 0;
        if (!reader->Read(Current.Module + Offset::GWorld, world) ||
            world < Offset::MinValidPointer ||
            world > Offset::MaxValidPointer) {
            SetFail("GWorld 读不到");
            return false;
        }
        g_probe.World = true;

        uint64_t level = 0;
        if (!reader->Read(world + Offset::WorldPersistentLevel, level) ||
            level < Offset::MinValidPointer ||
            level > Offset::MaxValidPointer) {
            SetFail("PersistentLevel 读不到");
            return false;
        }
        g_probe.Level = true;

        uint64_t actors = 0;
        int32_t actorCount = 0;
        reader->Read(level + Offset::LevelActors, actors);
        reader->Read(level + Offset::LevelActorsCount, actorCount);
        g_probe.ActorsCount = actorCount;
        if (actors < Offset::MinValidPointer ||
            actors > Offset::MaxValidPointer ||
            actorCount <= 0 || actorCount > MaxActors * 4) {
            SetFail("Actors 数组无效");
            return false;
        }
        g_probe.Actors = true;

        uint64_t gameState = 0;
        if (reader->Read(world + Offset::WorldGameState, gameState) &&
            gameState >= Offset::MinValidPointer &&
            gameState <= Offset::MaxValidPointer) {
            g_probe.GameState = true;
            int32_t psCount = 0;
            reader->Read(gameState + Offset::GameStatePlayerArrayCount, psCount);
            g_probe.PlayerCount = psCount;
        }

        static constexpr uintptr_t ControllerChain[] = {
            Offset::WorldOwningGameInstance,
            Offset::GameInstanceLocalPlayers,
            0x0,
            Offset::LocalPlayerController,
        };
        const uintptr_t controller =
            Offset::ReadChain(reader, world, ControllerChain);
        if (controller < Offset::MinValidPointer ||
            controller > Offset::MaxValidPointer) {
            SetFail("PlayerController 链断");
            return false;
        }
        g_probe.Controller = true;

        uint64_t self = 0;
        if (!reader->Read(controller + Offset::PC_AcknowledgedPawn, self) ||
            self < Offset::MinValidPointer || self > Offset::MaxValidPointer) {
            SetFail("自身 Pawn 为空（可能还在大厅 / 加载中）");
            return false;
        }
        g_probe.SelfPawn = true;

        // 自身坐标：根组件 + 相对坐标，必须是一个合理的大世界数值
        uint64_t selfRoot = 0;
        Vec3 selfLocation;
        const bool rootOk =
            reader->Read(self + Offset::RootComponent, selfRoot) &&
            selfRoot >= Offset::MinValidPointer &&
            selfRoot <= Offset::MaxValidPointer;
        const bool locOk =
            rootOk &&
            reader->Read(selfRoot + Offset::RelativeLocation, selfLocation) &&
            selfLocation.IsFinite() && !selfLocation.IsZero();

        if (locOk) {
            g_probe.SelfLocation = true;
        } else {
            // 分清两种「读不到」：
            //   A) 大厅 / 加载中：Pawn 有了但还没挂到关卡，坐标确实为空
            //   B) 偏移过期：RootComponent 指针本身就不像指针
            // 判据：RootComponent 指针是否有效。像指针 = 在加载中；
            // 不像指针 = 偏移可能不对（或 Pawn 还是 CDO 空壳）。
            if (rootOk) {
                SetFail("自身坐标为空（可能还在大厅 / 加载中）");
            } else {
                SetFail("RootComponent 指针无效（未进对局 或 偏移已过期）");
            }
            return false;
        }

        uint64_t cameraManager = 0;
        if (!reader->Read(controller + Offset::PC_CameraManager, cameraManager) ||
            cameraManager < Offset::MinValidPointer ||
            cameraManager > Offset::MaxValidPointer) {
            SetFail("CameraManager 为空");
            return false;
        }

        Vec3 camLocation;
        Rotator camRotation;
        float camFov = 0.0f;
        bool cameraOk = false;
        const uintptr_t locOffsets[2] = {Offset::CameraLocation,
                                         Offset::CameraLocationOld};
        const uintptr_t rotOffsets[2] = {Offset::CameraRotation,
                                         Offset::CameraRotationOld};
        const uintptr_t fovOffsets[2] = {Offset::CameraFov, Offset::CameraFovOld};
        for (int i = 0; i < 2 && !cameraOk; ++i) {
            Vec3 loc;
            Rotator rot;
            float fov = 0.0f;
            if (!reader->Read(cameraManager + locOffsets[i], loc)) continue;
            if (!loc.IsFinite() || loc.IsZero()) continue;
            if (!reader->Read(cameraManager + rotOffsets[i], rot)) continue;
            if (!rot.IsFinite()) continue;
            reader->Read(cameraManager + fovOffsets[i], fov);
            camLocation = loc;
            camRotation = rot;
            camFov = fov;
            cameraOk = true;
        }
        if (!cameraOk) {
            SetFail("相机位置 / 朝向读不到");
            return false;
        }
        g_probe.Camera = true;

        // 自身到相机距离：正常第一人称是几十到几百 UE 单位。
        // 差得离谱说明世界链和自身链不是同一个场景（例如还在登录世界），
        // 这种时候放过去只会画出一堆错位方框。
        const float distance = Vec3::Distance(selfLocation, camLocation);
        g_probe.SelfToCamera = distance;
        if (std::isfinite(distance) && distance > 5000.0f) {
            SetFail("自身与相机不在同一场景");
            return false;
        }

        g_probe.State = ProbeState::Ready;
        g_probe.FailReason[0] = '\0';
        if (log) {
            __android_log_print(
                ANDROID_LOG_INFO, "DFM_INIT",
                "校验通过: world=%llx level=%llx actors=%d players=%d "
                "cam=%.1f/%.1f/%.1f fov=%.1f dist=%.0f",
                static_cast<unsigned long long>(world),
                static_cast<unsigned long long>(level), actorCount,
                g_probe.PlayerCount, camLocation.x, camLocation.y, camLocation.z,
                camFov, distance);
        }
        return true;
    }

    const ProbeReport &Probe() { return g_probe; }

    bool DataReady() { return g_probe.State == ProbeState::Ready; }

    bool ProcessPresent() {
        // 只问驱动拿 pid，不读内存、不建 Reader。
        // 每次调用都是一次 ioctl，500ms 轮询一次完全扛得住。
        const int pid = Memory::FindPid(Offset::ProcessName);
        return pid > 0;
    }

    void RestartAutoInit() {
        g_probeFailStreak = 0;
        g_probeLastMs = 0;
        g_probeOkMs = 0;
        g_probe = ProbeReport{};
        g_probe.State = ProbeState::Searching;
        __android_log_print(ANDROID_LOG_INFO, "DFM_INIT", "手动重启自动初始化");
    }

    void TickAutoInit(int maxAttempts, int intervalMs) {
        if (intervalMs < 50) intervalMs = 50;
        const uint64_t now = ProbeNowMs();

        // 已经就绪：不再反复校验，只是保持状态
        if (g_probe.State == ProbeState::Ready) {
            return;
        }

        if (g_probe.State == ProbeState::GaveUp) return;

        if (g_probeLastMs != 0 && now - g_probeLastMs < (uint64_t)intervalMs) {
            return;
        }
        g_probeLastMs = now;

        if (maxAttempts > 0 && g_probeFailStreak >= maxAttempts) {
            // 关键：只要游戏进程还活着，就不真放弃。
            // 用户在大厅、看开场动画、排队的时间很容易超过 60 秒，
            // 一超就 GaveUp 会导致「进了对局也不出画」。
            // 这里的语义改成：降级为「慢速重试」，日志与界面都会说明原因。
            if (!ProcessPresent()) {
                g_probe.State = ProbeState::GaveUp;
                g_probe.MaxAttempts = maxAttempts;
                __android_log_print(
                    ANDROID_LOG_WARN, "DFM_INIT",
                    "连续 %d 次校验失败且进程已退出, 停止自动初始化 (最后原因: %s)",
                    g_probeFailStreak, g_probe.FailReason);
                snprintf(StatusText, sizeof(StatusText),
                         "游戏已退出, 等待重新启动");
                return;
            }

            // 进程还在：把失败计数回退到上限的一半，进入慢速重试。
            // 这样既不会每 500ms 空转烧驱动 IO, 也不会永久放弃。
            g_probeFailStreak = maxAttempts / 2;
            g_probe.MaxAttempts = maxAttempts;
            __android_log_print(
                ANDROID_LOG_INFO, "DFM_INIT",
                "已尝试 %d 次仍未就绪 (%s), 转入慢速重试",
                maxAttempts, g_probe.FailReason);
            // 慢速：本轮回退，下一次按 intervalMs * 4 再试
            g_probeLastMs = now + (uint64_t)intervalMs * 3;
        }

        g_probe.State = ProbeState::Searching;
        g_probe.MaxAttempts = maxAttempts;

        // 1) 没附加就尝试附加 —— 每一步失败都要写清原因，
        //    否则界面上只有「第 N 次尝试」，看不出到底卡在哪。
        if (!IsAttached()) {
            if (!Memory::DriverReady()) {
                SetFail("内核驱动未就绪");
                ++g_probeFailStreak;
                g_probe.Attempt = g_probeFailStreak;
                return;
            }
            if (!ProcessPresent()) {
                SetFail("未找到游戏进程 com.tencent.tmgp.dfm");
                ++g_probeFailStreak;
                g_probe.Attempt = g_probeFailStreak;
                return;
            }
            if (!Attach()) {
                // Attach 内部会区分：找不到进程 / 找不到 libUE4.so
                SetFail("已找到进程但附加失败（libUE4.so 未加载？）");
                ++g_probeFailStreak;
                g_probe.Attempt = g_probeFailStreak;
                return;
            }
            __android_log_print(ANDROID_LOG_INFO, "DFM_INIT",
                                "附加成功 pid=%d module=0x%llx", dr->Pid(),
                                static_cast<unsigned long long>(libUE4));
        }

        // 2) 附加成功但世界还没出来时，Update 会走一遍世界链；
        //    VerifyChain 再逐项确认。
        if (!VerifyChain(true)) {
            ++g_probeFailStreak;
            g_probe.Attempt = g_probeFailStreak;
            return;
        }

        // 校验通过：清零失败计数，提交初始化结果
        g_probeFailStreak = 0;
        g_probe.Attempt = 0;
        g_probeOkMs = now;
        Initialized = true;
        // 数据一旦就绪，静默模式自动解除（界面重新接管显示）
        if (g_probe.Silent) {
            g_probe.Silent = false;
            __android_log_print(ANDROID_LOG_INFO, "DFM_INIT",
                                "数据就绪, 退出静默模式");
        }
    }

    void ApplySilentPolicy(int silentAfter) {
        if (silentAfter < 1) silentAfter = 1;
        g_probe.SilentAfter = silentAfter;
        const bool want = g_probeFailStreak >= silentAfter;
        if (want == g_probe.Silent) return;
        g_probe.Silent = want;
        __android_log_print(ANDROID_LOG_INFO, "DFM_INIT",
                            want ? "连续失败 %d 次, 进入静默检测（后台继续）"
                                 : "退出静默检测",
                            g_probeFailStreak);
    }

    void LogState() {
        using Clock = std::chrono::steady_clock;
        static Clock::time_point last{};

        const auto now = Clock::now();
        if (last != Clock::time_point{} && now - last < std::chrono::seconds(2)) {
            return;
        }
        last = now;

        __android_log_print(
            ANDROID_LOG_INFO, "DFM_DIAG",
            "attached=%d world=%llx level=%llx actors=%d pstates=%d ctrl=%llx "
            "self=%llx camMgr=%llx cam=(%.1f,%.1f,%.1f) rot=(%.1f,%.1f,%.1f) "
            "fov=%.2f ready=%d players=%zu",
            IsAttached() ? 1 : 0, static_cast<unsigned long long>(Uworld),
            static_cast<unsigned long long>(Uleve), Count, PlayerCount,
            static_cast<unsigned long long>(PlayerController),
            static_cast<unsigned long long>(MySelf),
            static_cast<unsigned long long>(CameraManagerPtr), CameraLocation.x,
            CameraLocation.y, CameraLocation.z, CameraRotation.x,
            CameraRotation.y, CameraRotation.z, CameraFov,
            Camera::IsReady() ? 1 : 0, playerList.size());
    }

    static bool IsNearCamera(const Vec3 &point, const Vec3 &camera) {
        return point.IsFinite() && !point.IsZero() &&
               Vec3::Distance(point, camera) < 2000.0f;
    }

    static void ProbeSelfOffsets(Reader *reader, uint64_t self) {
        if (reader == nullptr || self == 0) return;

        const Vec3 camera = Current.CameraLocation;
        if (camera.IsZero()) return;

        // 当前偏移能用就不动
        uint64_t root = 0;
        Vec3 location;
        if (reader->Read(self + Offset::RootComponent, root) &&
            root >= Offset::MinValidPointer &&
            root <= Offset::MaxValidPointer &&
            reader->Read(root + Offset::RelativeLocation, location) &&
            IsNearCamera(location, camera)) {
            return;
        }

        static const uintptr_t rootCandidates[] = {
            0x180, 0x188, 0x158, 0x1A0, 0x130, 0x1B8,
            0x1C0, 0x170, 0x148, 0x128, 0x1D0, 0x138,
        };
        static const uintptr_t locCandidates[] = {
            0x220, 0x168, 0x158, 0x1B0, 0x1A0, 0x170,
            0x1B8, 0x1C8, 0x150, 0x140, 0x1D0, 0x130,
        };

        uintptr_t bestRoot = 0;
        uintptr_t bestLoc = 0;
        float bestDistance = 2000.0f;

        for (uintptr_t rootOffset : rootCandidates) {
            uint64_t candidateRoot = 0;
            if (!reader->Read(self + rootOffset, candidateRoot)) continue;
            if (candidateRoot < Offset::MinValidPointer ||
                candidateRoot > Offset::MaxValidPointer) {
                continue;
            }

            for (uintptr_t locOffset : locCandidates) {
                Vec3 candidate;
                if (!reader->Read(candidateRoot + locOffset, candidate)) continue;
                if (!candidate.IsFinite() || candidate.IsZero()) continue;

                const float distance =
                    Vec3::Distance(candidate, camera);
                if (distance < bestDistance) {
                    bestDistance = distance;
                    bestRoot = rootOffset;
                    bestLoc = locOffset;
                }
            }
        }

        if (bestRoot != 0 &&
            (bestRoot != Offset::RootComponent ||
             bestLoc != Offset::RelativeLocation)) {
            __android_log_print(
                ANDROID_LOG_INFO, "DFM_DIAG",
                "auto offset: root=0x%lx loc=0x%lx nearest=%.0fcm",
                static_cast<unsigned long>(bestRoot),
                static_cast<unsigned long>(bestLoc), bestDistance);
            Offset::RootComponent = bestRoot;
            Offset::RelativeLocation = bestLoc;
        }
    }

    void Update() {
        if (!IsAttached()) return;

        Reader *reader = dr;

        uint64_t world = 0;
        if (!reader->Read(Current.Module + Offset::GWorld, world) || world == 0) {
            Initialized = false;
            snprintf(StatusText, sizeof(StatusText), "世界指针丢失, 等待重新附加");
            return;
        }
        Uworld = static_cast<long int>(world);
        Current.World = world;

        uint64_t level = 0;
        if (!reader->Read(world + Offset::WorldPersistentLevel, level) ||
            level == 0) {
            return;
        }
        Uleve = static_cast<long int>(level);
        Current.Level = level;

        uint64_t actors = 0;
        int actorCount = 0;
        reader->Read(level + Offset::LevelActors, actors);
        reader->Read(level + Offset::LevelActorsCount, actorCount);

        if (actors >= Offset::MinValidPointer &&
            actors <= Offset::MaxValidPointer && actorCount > 0) {
            Arrayaddr = static_cast<long int>(actors);
            Count = actorCount;

            const int count = std::min(actorCount, MaxActors);
            actorList.resize(static_cast<size_t>(count));
            if (reader->ReadArray(actors, actorList.data(),
                                  static_cast<size_t>(count)) !=
                static_cast<size_t>(count)) {
                actorList.clear();
                Count = 0;
            }
        } else {
            actorList.clear();
            Arrayaddr = 0;
            Count = 0;
        }

        uint64_t gameState = 0;
        if (reader->Read(world + Offset::WorldGameState, gameState) &&
            gameState != 0) {
            GameStatePtr = static_cast<long int>(gameState);
            Current.GameState = gameState;

            uint64_t array = 0;
            int32_t count = 0;
            reader->Read(gameState + Offset::GameStatePlayerArray, array);
            reader->Read(gameState + Offset::GameStatePlayerArrayCount, count);

            playerList.clear();
            PlayerCount = 0;

            if (array >= Offset::MinValidPointer &&
                array <= Offset::MaxValidPointer && count > 0) {
                const int limit = std::min(static_cast<int>(count), MaxPlayers);
                std::vector<uint64_t> states(static_cast<size_t>(limit), 0);
                if (reader->ReadArray(array, states.data(),
                                      static_cast<size_t>(limit)) ==
                    static_cast<size_t>(limit)) {
                    PlayerArrayPtr = static_cast<long int>(array);
                    PlayerCount = limit;

                    for (uint64_t state : states) {
                        if (state < Offset::MinValidPointer ||
                            state > Offset::MaxValidPointer) {
                            continue;
                        }
                        uint64_t pawn = 0;
                        if (!reader->Read(state + Offset::PlayerStatePawn, pawn)) {
                            continue;
                        }
                        if (pawn >= Offset::MinValidPointer &&
                            pawn <= Offset::MaxValidPointer) {
                            playerList.push_back(pawn);
                        }
                    }
                }
            }
        }

        // 角色补充: PlayerArray 只装带 PlayerState 的单位, 训练场假人 / PVE AI
        // 不在这里。用游标每帧扫一小段 Actor 列表, 扫完一轮换一份缓存:
        // 既不漏人, 也不会一帧读几千个对象把帧率拖死。
        if (!actorList.empty()) {
            static std::vector<uint64_t> sweepPawns;    // 上一轮完整结果
            static std::vector<uint64_t> pendingPawns;  // 本轮已扫到的
            static size_t sweepCursor = 0;

            constexpr size_t kActorsPerFrame = 48;

            if (sweepCursor == 0) pendingPawns.clear();

            const size_t end =
                std::min(actorList.size(), sweepCursor + kActorsPerFrame);
            for (; sweepCursor < end; ++sweepCursor) {
                const uint64_t actor = actorList[sweepCursor];
                if (actor < Offset::MinValidPointer ||
                    actor > Offset::MaxValidPointer) {
                    continue;
                }

                // 角色特征: 根组件 + SkeletalMesh 同时有效。
                // 不要求 PlayerState, 假人/人机也能进列表。
                uint64_t root = 0;
                if (!reader->Read(actor + Offset::RootComponent, root) ||
                    root < Offset::MinValidPointer ||
                    root > Offset::MaxValidPointer) {
                    continue;
                }

                uint64_t mesh = 0;
                if (!reader->Read(actor + Offset::Mesh, mesh) ||
                    mesh < Offset::MinValidPointer ||
                    mesh > Offset::MaxValidPointer) {
                    continue;
                }

                pendingPawns.push_back(actor);
            }

            if (sweepCursor >= actorList.size()) {
                sweepPawns.swap(pendingPawns);
                pendingPawns.clear();
                sweepCursor = 0;
            }

            const uint64_t selfPawn = static_cast<uint64_t>(MySelf);
            for (uint64_t pawn : sweepPawns) {
                if (pawn == selfPawn) continue;
                if (std::find(playerList.begin(), playerList.end(), pawn) !=
                    playerList.end()) {
                    continue;
                }
                playerList.push_back(pawn);
                if (playerList.size() >= static_cast<size_t>(MaxPlayers)) break;
            }
        }

        static constexpr uintptr_t ControllerChain[] = {
            Offset::WorldOwningGameInstance,
            Offset::GameInstanceLocalPlayers,
            0x0,
            Offset::LocalPlayerController,
        };

        const uintptr_t controller =
            Offset::ReadChain(reader, world, ControllerChain);
        if (controller == 0) return;

        PlayerController = static_cast<long int>(controller);
        Current.PlayerController = controller;

        uint64_t self = 0;
        if (reader->Read(controller + Offset::PC_AcknowledgedPawn, self) &&
            self != 0) {
            MySelf = static_cast<long int>(self);
            Current.Self = self;
        }

        uint64_t cameraManager = 0;
        if (!reader->Read(controller + Offset::PC_CameraManager, cameraManager) ||
            cameraManager == 0) {
            return;
        }

        CameraManagerPtr = static_cast<long int>(cameraManager);
        Current.CameraManager = cameraManager;

        // 相机主偏移先按当前构建的新值读; 读不到再回退 s12 全数据的 +0x2DB0。
        // 两条都试之后把"命中的那条"记进日志, 实机看 DFM_DIAG camSrc= 就能
        // 确认当前对局到底走哪一套, 之后可以把命中的那条提成主值。
        // 注意: 这组字段不是连续布局 (位置 0x10 / 旋转 0x10 / FOV 0x1C),
        // 必须按各自偏移单独读, 不能当一个结构体打包。
        static int camSource = 0; // 0=未定, 1=新偏移, 2=s12 旧偏移

        Vec3 cameraLocation;
        int hitSource = 0;
        if (reader->Read(cameraManager + Offset::CameraLocation, cameraLocation) &&
            cameraLocation.IsFinite() && !cameraLocation.IsZero()) {
            hitSource = 1;
        } else if (reader->Read(cameraManager + Offset::CameraLocationOld,
                                cameraLocation) &&
                   cameraLocation.IsFinite() && !cameraLocation.IsZero()) {
            hitSource = 2;
        }
        if (hitSource != 0) {
            if (camSource != hitSource) {
                camSource = hitSource;
                __android_log_print(
                    ANDROID_LOG_INFO, "DFM_DIAG",
                    "相机命中偏移: %s (0x%lx)",
                    hitSource == 1 ? "当前构建" : "s12 全数据",
                    static_cast<unsigned long>(hitSource == 1
                                                   ? Offset::CameraLocation
                                                   : Offset::CameraLocationOld));
            }
            CameraLocation = cameraLocation;
            Current.CameraLocation = cameraLocation;
        }

        Rotator cameraRotation;
        const uintptr_t rotOffset =
            (hitSource == 2) ? Offset::CameraRotationOld : Offset::CameraRotation;
        if (!reader->Read(cameraManager + rotOffset, cameraRotation) ||
            !cameraRotation.IsFinite()) {
            const uintptr_t alt = (rotOffset == Offset::CameraRotation)
                                      ? Offset::CameraRotationOld
                                      : Offset::CameraRotation;
            reader->Read(cameraManager + alt, cameraRotation);
        }
        if (cameraRotation.IsFinite()) {
            CameraRotation = Vec3(cameraRotation.Pitch, cameraRotation.Yaw,
                                  cameraRotation.Roll);
            Current.CameraRotation = cameraRotation;
        }

        float cameraFov = 0.0f;
        const uintptr_t fovOrder[2] = {
            (hitSource == 2) ? Offset::CameraFovOld : Offset::CameraFov,
            (hitSource == 2) ? Offset::CameraFov : Offset::CameraFovOld,
        };
        for (uintptr_t fovOffset : fovOrder) {
            if (reader->Read(cameraManager + fovOffset, cameraFov) &&
                std::isfinite(cameraFov) && cameraFov > 1.0f &&
                cameraFov < 179.0f) {
                CameraFov = cameraFov;
                Current.Fov = cameraFov;
                break;
            }
        }

        // 根组件/坐标偏移自检: 当前组合读不到近身坐标时, 扫候选偏移
        static std::chrono::steady_clock::time_point lastProbe{};
        const auto now = std::chrono::steady_clock::now();
        if (self != 0 && !Current.CameraLocation.IsZero() &&
            (lastProbe == std::chrono::steady_clock::time_point{} ||
             now - lastProbe > std::chrono::seconds(5))) {
            lastProbe = now;
            ProbeSelfOffsets(reader, self);
        }
    }
}

namespace ConfigManager {

    Config Current;

    static constexpr uint8_t Key[] = {
        0x8B, 0x8F, 0xD3, 0xDF, 0x7B, 0xF7, 0x0D, 0x9F
    };
    static constexpr size_t KeyLength = sizeof(Key);

    static constexpr const char *ConfigPath = "/data/dfm_config";

    static void Obfuscate(uint8_t *data, size_t length) {
        for (size_t i = 0; i < length; ++i) {
            data[i] ^= Key[i % KeyLength];
        }
    }

    // 前置声明: Sanitize 在 Load 之后定义，但 Load 里要用
    static void Sanitize();

    bool Load() {
        const int fd = open(ConfigPath, O_RDONLY);
        if (fd < 0) return false;

        Config loaded;
        const ssize_t n = read(fd, &loaded, sizeof(loaded));
        close(fd);

        if (n != static_cast<ssize_t>(sizeof(loaded))) return false;

        Obfuscate(reinterpret_cast<uint8_t *>(&loaded), sizeof(loaded));

        if (loaded.Magic != ConfigMagic) return false;
        if (loaded.Version != ConfigVersion) return false;
        if (loaded.StructSize != sizeof(Config)) return false;

        Current = loaded;

        // ---- 读取后统一做一次合法性校正 ----
        // 配置文件是二进制直读的, 任何一个字段被写坏(旧版本残留、写入中断、
        // 内存越界)都会直接变成运行参数。没有这层校验时, 结果可能就是
        // "某个绘制开关被写成 0 / 距离被写成负数" → 屏幕上什么都不画,
        // 而且从界面看开关是开着的, 极难定位。
        Sanitize();

        // 忽略死亡 / 忽略队友 固定开启, 不提供开关
        Current.IgnoreDead = true;
        Current.IgnoreTeam = true;
        return true;
    }

    // 把配置里所有可能让绘制"静默失效"的字段夹回合法范围。
    static void Sanitize() {
        Config &c = Current;

        // 距离: 非法值会让所有目标被过滤掉
        if (c.MaxDrawDistance < 50 || c.MaxDrawDistance > 1000) {
            c.MaxDrawDistance = 500;
        }

        // 线宽: 0 或负值会让线条不可见
        if (c.LineWidthPercent < 50 || c.LineWidthPercent > 400) {
            c.LineWidthPercent = 100;
        }
        if (c.BoneLineWidthPercent < 30 || c.BoneLineWidthPercent > 500) {
            c.BoneLineWidthPercent = 100;
        }
        if (c.BoxLineWidthPercent < 30 || c.BoxLineWidthPercent > 500) {
            c.BoxLineWidthPercent = 100;
        }

        // 文字: 字号/透明度为 0 等于没画
        if (c.FontSizePercent < 60 || c.FontSizePercent > 200) {
            c.FontSizePercent = 100;
        }
        if (c.FontWeightPercent < 50 || c.FontWeightPercent > 300) {
            c.FontWeightPercent = 100;
        }
        if (c.FontBlur < 0 || c.FontBlur > 8) c.FontBlur = 0;
        if (c.TextAlpha < 0 || c.TextAlpha > 255) c.TextAlpha = 255;

        // 血条位置: 只认 0/1 两个合法值
        if (c.HealthBarPos != 0 && c.HealthBarPos != 1) c.HealthBarPos = 0;

        // 摆放位置: 越界会让文字跑到屏幕外
        auto clampPos = [](int &x, int &y) {
            if (x < -200 || x > 200) x = 0;
            if (y < -200 || y > 300) y = 0;
        };
        clampPos(c.NameX, c.NameY);
        clampPos(c.HeroX, c.HeroY);
        clampPos(c.WeaponX, c.WeaponY);
        clampPos(c.ArmorX, c.ArmorY);
        clampPos(c.DistanceX, c.DistanceY);
        clampPos(c.HealthX, c.HealthY);

        // 自定义图片路径: 必须是一个绝对路径, 且以 0 结尾。
        // 被写坏成没有结束符的数组会让 strlen 越界读。
        c.CustomImagePath[sizeof(c.CustomImagePath) - 1] = '\0';
        if (c.CustomImagePath[0] != '\0' && c.CustomImagePath[0] != '/') {
            c.CustomImagePath[0] = '\0';
        }
    }

    bool Save() {
        Config out = Current;
        out.Magic = ConfigMagic;
        out.Version = ConfigVersion;
        out.StructSize = sizeof(Config);

        Obfuscate(reinterpret_cast<uint8_t *>(&out), sizeof(out));

        const int fd = open(ConfigPath, O_WRONLY | O_CREAT | O_TRUNC, 0660);
        if (fd < 0) return false;

        const ssize_t n = write(fd, &out, sizeof(out));
        close(fd);
        return n == static_cast<ssize_t>(sizeof(out));
    }
}

namespace Platform {

    static double g_refreshPeriod = 0.0;

    static bool LoadFont(float size) {
        ImGuiIO &io = ImGui::GetIO();

        ImFontConfig fontConfig;
        fontConfig.FontDataOwnedByAtlas = false;
        fontConfig.SizePixels = size;
        fontConfig.OversampleH = 2;
        fontConfig.OversampleV = 1;

        zh_font = io.Fonts->AddFontFromMemoryTTF(
            const_cast<unsigned char *>(g_heiti_ttf_data),
            static_cast<int>(EmbeddedAssets::HeitiSize()), size, &fontConfig,
            io.Fonts->GetGlyphRangesChineseFull());

        if (zh_font == nullptr) return false;

        io.FontDefault = zh_font;
        return true;
    }

    void InitRenderEnv() {
        ImGui::StyleColorsLight();
        LoadFont(25.0f);
        ImGui::GetStyle().ScaleAllSizes(3.0f);
    }

    void RefreshDisplay() {
        static std::chrono::steady_clock::time_point last{};
        const auto now = std::chrono::steady_clock::now();
        if (now - last < std::chrono::milliseconds(250)) return;

        const auto info = android::ANativeWindowCreator::GetDisplayInfo();
        if (info.width > 0 && info.height > 0) {
            displayInfo = info;
        }

        // 过录制: eSkipScreenshot 只能在创建 surface 时带上, 运行中改不了。
        // 开关一变就重建窗口, 否则勾了等于没勾。
        static bool lastHideFromCapture = false;
        static bool hideInitialized = false;
        const bool hideFromCapture = ConfigManager::Current.HideFromCapture;
        if (hideInitialized && hideFromCapture != lastHideFromCapture) {
            NeedRecreateOverlay = true;
            __android_log_print(ANDROID_LOG_INFO, "DFM_PLATFORM",
                                "过录制切换: %d, 重建悬浮窗",
                                hideFromCapture ? 1 : 0);
        }
        lastHideFromCapture = hideFromCapture;
        hideInitialized = true;

        android::ANativeWindowCreator::SetMirrorEnabled(!hideFromCapture);
        android::ANativeWindowCreator::ProcessMirrorDisplay();

        last = now;
    }

    static double RefreshPeriod() {
        using Clock = std::chrono::steady_clock;

        static Clock::time_point last{};
        static int samples = 0;

        const auto now = Clock::now();
        if (last != Clock::time_point{}) {
            const double dt = std::chrono::duration<double>(now - last).count();
            if (dt > 0.002 && dt < 0.1) {
                if (g_refreshPeriod <= 0.0 || dt < g_refreshPeriod) {
                    g_refreshPeriod = dt;
                }
            }
        }
        last = now;

        if (++samples >= 600) {
            samples = 0;
            g_refreshPeriod = 0.0;
        }

        return g_refreshPeriod > 0.0 ? g_refreshPeriod : (1.0 / 60.0);
    }

    float DisplayRefreshRate() {
        return g_refreshPeriod > 0.0 ? static_cast<float>(1.0 / g_refreshPeriod)
                                     : 0.0f;
    }

    void LimitFrameRate() {
        using Clock = std::chrono::steady_clock;

        const double refreshPeriod = RefreshPeriod();
        const int targetFps = std::clamp(ConfigManager::Current.GuiFps, 30, 240);

        const double want = 1.0 / static_cast<double>(targetFps);
        const int step =
            std::max(1, static_cast<int>(std::lround(want / refreshPeriod)));

        const auto period = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(static_cast<double>(step) *
                                          refreshPeriod));

        static Clock::time_point anchor{};

        const auto now = Clock::now();
        if (anchor == Clock::time_point{}) anchor = now;

        const auto earliest = anchor + period;
        if (now < earliest) {
            std::this_thread::sleep_until(earliest);
        }

        anchor = Clock::now();
    }

    void SyncRotation() {
        static int32_t last = -1;
        if (last == displayInfo.orientation) return;

        last = displayInfo.orientation;
        Touch::setOrientation(displayInfo.orientation);
        // 方向变了，触摸轴与屏幕像素的对应关系也变了，勾选框/开关会整体偏移。
        // 尺寸以当前窗口为准（旋转时 displayInfo 可能滞后一帧）。
        if (native_window_screen_x > 0 && native_window_screen_y > 0) {
            Touch::UpdateDisplaySize(
                {static_cast<float>(native_window_screen_x),
                 static_cast<float>(native_window_screen_y)});
        }
    }

    void RecreateOverlay() {
        if (g_window != nullptr) {
            LastWindow.PosX = g_window->Pos.x;
            LastWindow.PosY = g_window->Pos.y;
            LastWindow.Width = g_window->Size.x;
            LastWindow.Height = g_window->Size.y;
        }

        const bool sizeChanged =
            displayInfo.width > 0 && displayInfo.height > 0 &&
            (native_window_screen_x != displayInfo.width ||
             native_window_screen_y != displayInfo.height);

        if (sizeChanged) {
            native_window_screen_x = displayInfo.width;
            native_window_screen_y = displayInfo.height;
            abs_ScreenX = displayInfo.width;
            abs_ScreenY = displayInfo.height;
        }

        // 旋转 / 窗口被回收时的正确姿势：
        //   旧窗口销毁 → 建新窗口 → 把渲染链「重绑」到新窗口。
        // 原来先 graphics->Shutdown() 再 Init_Render，会把 ImGui 上下文、字体
        // 图集、纹理描述符、Vulkan 设备全部拆掉再重建；中间任何一步失败
        // （surface 尚未就绪、交换链拿不到图、描述符池未及重建）就是直接宕进程。
        // 现在设备与 ImGui 上下文全程保留，只换 surface 与交换链。
        ANativeWindow *newWindow = android::ANativeWindowCreator::Create(
            "test_sysGui", native_window_screen_x, native_window_screen_y,
            ConfigManager::Current.HideFromCapture);

        if (newWindow == nullptr) {
            // 建窗失败：不让进程死，下帧再试。
            __android_log_print(ANDROID_LOG_WARN, "DFM_PLATFORM",
                                "recreate overlay: create window failed, retry later");
            return;
        }

        if (window != nullptr) {
            android::ANativeWindowCreator::Destroy(window);
            window = nullptr;
        }
        window = newWindow;

        bool rebound = false;
        if (graphics) {
            rebound = graphics->RebindWindow(window,
                                             static_cast<float>(native_window_screen_x),
                                             static_cast<float>(native_window_screen_y));
        }

        if (!rebound) {
            // 真走到这一步说明设备级资源也废了（设备丢失/OOM），只能整条重建。
            // 这条兜底路径同样不允许退出进程：失败就把渲染层置空，主循环降级成
            // 「只跑逻辑不出画」，等下次重试。
            __android_log_print(ANDROID_LOG_WARN, "DFM_PLATFORM",
                                "rebind failed, rebuilding whole graphics chain");
            if (graphics) graphics->Shutdown();
            graphics = GraphicsManager::getGraphicsInterface();
            if (graphics) {
                rebound = graphics->Init_Render(window, native_window_screen_x,
                                                native_window_screen_y);
            }
            if (rebound) {
                InitRenderEnv();
                GlassMenu::OnRenderContextChanged();
            }
        }

        g_window = nullptr;
        NeedRestoreWindow = true;
        NeedRecreateOverlay = false;

        Touch::UpdateDisplaySize({static_cast<float>(native_window_screen_x),
                                  static_cast<float>(native_window_screen_y)});
    }

    void UpdateScreenCenter() {
        px = static_cast<float>(abs_ScreenX) * 0.5f;
        py = static_cast<float>(abs_ScreenY) * 0.5f;
    }

    void BeginFrame() {
        RefreshDisplay();

        // 旋转过程中 dumpsys / SurfaceFlinger 会来回抖几帧（先报 0，再报旧尺寸，
        // 最后才是新尺寸）。直接按变化就重建会产生连环重建，每轮都要销毁交换链，
        // 而 Vulkan 交换链一次没接住就崩。这里要求新尺寸连续保持若干帧才动手。
        static int pendingW = 0, pendingH = 0, stableFrames = 0;
        static uint64_t lastRecreateMs = 0;

        const int wantW = displayInfo.width;
        const int wantH = displayInfo.height;
        const bool validDisplay = wantW > 0 && wantH > 0;

        if (validDisplay && (wantW != native_window_screen_x ||
                             wantH != native_window_screen_y)) {
            if (wantW == pendingW && wantH == pendingH) {
                ++stableFrames;
            } else {
                pendingW = wantW;
                pendingH = wantH;
                stableFrames = 1;
            }
        } else {
            stableFrames = 0;
            pendingW = pendingH = 0;
        }

        // 约 3 帧（按 60Hz 算 50ms）确认尺寸稳定；两次重建之间至少隔 400ms。
        bool sizeChanged = validDisplay && stableFrames >= 3 &&
                           (wantW != native_window_screen_x ||
                            wantH != native_window_screen_y);

        if (sizeChanged) {
            const uint64_t nowMs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch())
                    .count());
            if (lastRecreateMs != 0 && nowMs - lastRecreateMs < 400) {
                sizeChanged = false;
            } else {
                lastRecreateMs = nowMs;
                stableFrames = 0;
            }
        }

        if (NeedRecreateOverlay || sizeChanged) {
            RecreateOverlay();
            NeedRecreateOverlay = false;
        }

        SyncRotation();
        UpdateScreenCenter();
    }
}