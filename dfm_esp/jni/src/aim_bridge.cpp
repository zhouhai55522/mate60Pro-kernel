// 自瞄集成层实现。
//
// 数据流:
//   Game::Players() -> Player::ReadEntity -> Player::Entity
//        -> 转成 aimcore::Target (骨骼/速度/队伍/人机/倒地)
//   CameraLocation/CameraRotation -> aimcore::World (相机位姿)
//   aimcore::Engine::Tick(World) -> Output (瞄点/角度/角速度)
//        -> 按 ApplyMode 写回视角

#include "aim_bridge.h"

#include "game/aim/AimCore.h"

#include "camera.h"
#include "config.h"
#include "game.h"
#include "globals.h"
#include "memory.h"
#include "offsets.h"
#include "player.h"

#include <android/log.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

namespace AimBridge {

    Settings Current;
    Status LastStatus;

    namespace {

        // 引擎实例: 只初始化一次, Reset 时清内部状态。
        aimcore::Engine &Engine() {
            static aimcore::Engine engine;
            static bool inited = false;
            if (!inited) {
                inited = true;
                aimcore::Config cfg;
                engine.SetConfig(cfg);
            }
            return engine;
        }

        double NowSeconds() {
            using namespace std::chrono;
            return duration<double>(steady_clock::now().time_since_epoch()).count();
        }

        // 把菜单参数同步到引擎配置。每帧都同步, 改滑条立刻生效。
        void SyncConfig() {
            aimcore::Config cfg = Engine().GetConfig();

            cfg.master = Current.Master;
            switch (Current.AimPart) {
                case 1: cfg.part = aimcore::AimPart::Head; break;
                case 2: cfg.part = aimcore::AimPart::Chest; break;
                case 3: cfg.part = aimcore::AimPart::Pelvis; break;
                default: cfg.part = aimcore::AimPart::Smart; break;
            }
            cfg.ignore_ai = Current.IgnoreAI;
            cfg.ignore_downed = Current.IgnoreDowned;

            cfg.fov_radius_px = Current.FovRadiusPx;
            cfg.hipfire_distance_m = Current.HipfireDistance;
            cfg.ads_distance_m = Current.AdsDistance;

            cfg.aim_speed_dps = Current.AimSpeed;
            cfg.deadzone_deg = Current.Deadzone;
            cfg.prediction_scale = Current.Prediction;
            cfg.latency_ms = Current.LatencyMs;

            cfg.humanize = Current.Humanize;
            cfg.humanize_strength = Current.HumanizeStrength;
            cfg.reaction_ms = Current.ReactionMs;

            cfg.recoil = Current.Recoil;
            cfg.recoil_strength = Current.RecoilStrength;

            // 这台设备没有可用的掩体几何场景, 关掉相关判断。
            // 否则 CheckVisible 会一直返回 Unknown, 候选全被剔除。
            cfg.cover_check = false;
            cfg.aim_ray = false;

            Engine().SetConfig(cfg);
        }

        // 从 Player::Entity 取骨骼点。
        // aimcore 的骨骼下标: 0 头 1 胸 2 骨盆, 其余不用。
        // 这里用胶囊高度推算, 不依赖骨骼树 —— 骨骼树本身还在修,
        // 自瞄不该被它拖住。
        void FillBones(const Player::Entity &e, aimcore::Target &t) {
            const float halfH = e.CapsuleHalfHeight > 10.0f ? e.CapsuleHalfHeight
                                                            : 90.0f;
            const float cx = e.WorldLocation.x;
            const float cy = e.WorldLocation.y;
            const float cz = e.WorldLocation.z;

            // 头: 胶囊顶端稍往下
            t.bone[aimcore::kBoneHead] =
                aimcore::Vec3(cx, cy, cz + halfH * 0.92f);
            // 胸: 中心偏上
            t.bone[aimcore::kBoneChest] =
                aimcore::Vec3(cx, cy, cz + halfH * 0.42f);
            // 骨盆: 中心偏下
            t.bone[aimcore::kBonePelvis] =
                aimcore::Vec3(cx, cy, cz - halfH * 0.15f);

            t.bone_mask = 0x7;  // 三个点都有了
        }

        aimcore::Target MakeTarget(const Player::Entity &e, int32_t myTeam) {
            aimcore::Target t;
            t.id = e.Address;
            t.center = aimcore::Vec3(e.WorldLocation.x, e.WorldLocation.y,
                                     e.WorldLocation.z);
            FillBones(e, t);

            t.dist_m = DistanceToSelf(e);
            t.hp = e.MaxHealth > 1.0f ? (e.Health / e.MaxHealth * 100.0f) : 100.0f;
            t.hp_valid = e.MaxHealth > 1.0f;
            t.ai = e.IsAI;
            t.downed = e.KnockedDown;
            t.dead = e.IsDead;
            t.firing = e.IsFiring;
            t.scoped = e.IsADS;

            // 队伍判定: 双方都必须是可信值才比较, 和 ESP 里的规则一致。
            t.enemy = true;
            if (myTeam > 0 && e.TeamId > 0 && e.TeamId == myTeam) {
                t.enemy = false;
            }
            return t;
        }

        // 当前相机指向的单位向量。
        aimcore::Vec3 CameraForward() {
            const float yaw = CameraRotation.y * aimcore::kDegToRad;
            const float pitch = CameraRotation.x * aimcore::kDegToRad;
            const float cp = std::cos(pitch);
            return aimcore::Vec3(cp * std::cos(yaw), cp * std::sin(yaw),
                                 std::sin(pitch));
        }

        // 把输出应用到视角。
        // ApplyMode 0: 直接覆盖 CameraRotation (瞬移, 用来验证算法)
        // ApplyMode 1: 按角速度步进 (有平滑, 手感正常)
        void ApplyOutput(const aimcore::Output &out, double dt) {
            if (!out.engage) return;

            if (Current.ApplyMode == 0) {
                CameraRotation.x = out.aim_pitch;
                CameraRotation.y = aimcore::Wrap180(out.aim_yaw);
                return;
            }

            const float stepYaw = out.cmd_yaw_dps * static_cast<float>(dt);
            const float stepPitch = out.cmd_pitch_dps * static_cast<float>(dt);
            CameraRotation.y = aimcore::Wrap180(CameraRotation.y + stepYaw);
            CameraRotation.x =
                aimcore::Clampf(CameraRotation.x + stepPitch, -89.0f, 89.0f);
        }

        uint64_t g_lastGeneration = 0;
        double g_lastTick = 0.0;

    }  // namespace

    float DistanceToSelf(const Player::Entity &e) {
        const float dx = e.WorldLocation.x - CameraLocation.x;
        const float dy = e.WorldLocation.y - CameraLocation.y;
        const float dz = e.WorldLocation.z - CameraLocation.z;
        const float cm = std::sqrt(dx * dx + dy * dy + dz * dz);
        return cm * Offset::UnitToMeter;
    }

    int32_t SelfTeam() {
        static int32_t cached = -1;
        static uint64_t cachedPawn = 0;
        const uint64_t self = static_cast<uint64_t>(MySelf);
        if (self == 0 || dr == nullptr) return -1;
        if (self == cachedPawn) return cached;
        cachedPawn = self;

        // 走 TeamComp 链: [pawn + TeamComp] + Team_TeamID
        cached = -1;
        uint64_t teamComp = 0;
        if (dr->Read(self + Offset::TeamComp, teamComp) &&
            Player::IsValidPointer(teamComp)) {
            int32_t team = -1;
            if (dr->Read(teamComp + Offset::Team_TeamID, team) && team >= 0 &&
                team < 256) {
                cached = team;
            }
        }
        return cached;
    }

    void Tick() {
        if (!Current.Master || dr == nullptr || !Game::IsAttached() ||
            CameraLocation.IsZero()) {
            LastStatus.Engaged = false;
            std::strcpy(LastStatus.State, "off");
            return;
        }

        const double now = NowSeconds();
        const double dt = (g_lastTick > 0.0) ? (now - g_lastTick) : 0.016;
        g_lastTick = now;

        SyncConfig();

        aimcore::World world;
        world.now_s = now;
        world.snapshot_s = now;
        world.cam_pos = aimcore::Vec3(CameraLocation.x, CameraLocation.y,
                                      CameraLocation.z);
        world.cam_yaw = CameraRotation.y;
        world.cam_pitch = CameraRotation.x;
        world.cam_roll = CameraRotation.z;
        world.fov_deg = 90.0f;
        world.screen_w = static_cast<float>(abs_ScreenX);
        world.screen_h = static_cast<float>(abs_ScreenY);
        world.scoped = false;   // 开镜状态暂时读不到, 按腰射处理
        world.firing = false;
        world.recoil_active = false;
        world.ammo = -1;
        world.ammo_max = -1;
        world.trigger_ok = true;
        world.geometry_available = false;

        // 快照代次: 同一帧数据只喂一次卡尔曼。
        // 用整秒毫秒当代次, 玩家列表每帧都读, 所以每帧都算新代次。
        world.generation = static_cast<uint64_t>(now * 1000.0);

        const int32_t myTeam = SelfTeam();
        const std::vector<uint64_t> &players = Game::Players();

        world.targets.reserve(players.size());
        for (uint64_t pawn : players) {
            if (pawn == 0 || pawn == static_cast<uint64_t>(MySelf)) continue;

            Player::Entity entity;
            if (!Player::ReadEntity(dr, pawn, entity, false)) {
                if (!Player::BuildEntityFromBones(dr, pawn, entity)) continue;
            }
            if (entity.WorldLocation.IsZero()) continue;

            // 距离粗筛: 超过开镜距离太多的直接丢, 省得引擎里算。
            const float dist = DistanceToSelf(entity);
            if (dist > Current.AdsDistance * 1.5f && Current.AdsDistance > 0.0f) {
                continue;
            }

            world.targets.push_back(MakeTarget(entity, myTeam));
        }

        aimcore::Output out = Engine().Tick(world);

        // 应用输出
        ApplyOutput(out, dt);

        // 回填状态
        LastStatus.Engaged = out.engage;
        LastStatus.Calibrated = out.calibrated;
        LastStatus.Calibrating = out.calibrating;
        LastStatus.TargetId = out.target_id;
        LastStatus.Part = static_cast<int>(out.part);
        LastStatus.DistM = out.dist_m;
        LastStatus.ErrYaw = out.err_yaw;
        LastStatus.ErrPitch = out.err_pitch;
        LastStatus.AimYaw = out.aim_yaw;
        LastStatus.AimPitch = out.aim_pitch;
        LastStatus.FovAngleDeg = out.fov_angle_deg;
        LastStatus.Candidates = out.candidates;
        LastStatus.TargetsTotal = out.targets_total;
        LastStatus.NearestDistM = out.nearest_dist_m;
        LastStatus.NearestAngleDeg = out.nearest_angle_deg;
        if (out.state != nullptr) {
            std::strncpy(LastStatus.State, out.state,
                         sizeof(LastStatus.State) - 1);
            LastStatus.State[sizeof(LastStatus.State) - 1] = '\0';
        }

        // 节流日志: 每 2 秒报一次, 便于确认引擎在跑。
        static uint64_t lastLogMs = 0;
        const uint64_t nowMs = static_cast<uint64_t>(now * 1000.0);
        if (nowMs - lastLogMs > 2000) {
            lastLogMs = nowMs;
            __android_log_print(
                ANDROID_LOG_INFO, "DFM_AIM",
                "eng=%d tgt=%zu cand=%d part=%d dist=%.1f err=%.2f/%.2f "
                "cmd=%.0f/%.0f near=%.1fm/%.1fdeg state=%s",
                out.engage ? 1 : 0, world.targets.size(), out.candidates,
                static_cast<int>(out.part), out.dist_m, out.err_yaw,
                out.err_pitch, out.cmd_yaw_dps, out.cmd_pitch_dps,
                out.nearest_dist_m, out.nearest_angle_deg, out.state);
        }
    }

    void Reset() {
        Engine().Reset();
        g_lastGeneration = 0;
        g_lastTick = 0.0;
        LastStatus = Status{};
    }

}  // namespace AimBridge