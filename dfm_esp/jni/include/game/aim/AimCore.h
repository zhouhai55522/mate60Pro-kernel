#pragma once

// 陀螺仪自瞄算法核心 (与平台无关, 可在 PC 上单测)。
//
// 设计目标: 把「看到谁 / 打哪里 / 什么时候打 / 怎么把准星移过去 / 怎么把移动
// 变成陀螺仪样本」拆成可独立验证的几层, 每层都有明确的不变量:
//
//   1. Track      : 每个目标的 3D 常量速度卡尔曼滤波 (位置 + 速度观测),
//                   自适应过程噪声, 机动检测由 NIS 驱动。
//   2. Ballistics : 弹道解算。目标移动 + 弹速 + 重力 + 延迟 -> 迭代求交会点,
//                   输出世界坐标瞄点与飞行时间 (TOF)。
//   3. Hitbox     : 头/胸/骨盆的解析碰撞体 (球 + 胶囊), 用于射线命中校验;
//                   与游戏内骨骼一一对应, 不依赖网格。
//   4. Cover      : 由外部注入遮挡查询 (Embree/PhysX 场景), 只信「射线没被
//                   掩体挡住」的那一个部位; 打不到露出的部位就不开枪。
//   5. Humanizer  : 人类运动模型 —— 反应延迟 (对数正态) + Fitts 定律决定动作
//                   时长 + 二阶欠阻尼电机 (钟形速度/轻微过冲) + 生理震颤。
//   6. Servo      : 角度闭环。P+I+D + 目标角速度前馈 + 死区滞回 + 加速度限幅,
//                   输出「期望视角角速度 (deg/s)」。
//   7. GyroMap    : 视角角速度 -> 陀螺仪注入值。2x2 映射矩阵由实机校准得到
//                   (轴向/符号/增益), 陀螺仪灵敏度只在映射里体现, 控制器不关心。
//   8. Recoil     : 压枪。按武器类别的后坐力曲线 + 用闭环指令积分自适应修正
//                   曲线强度; 开火时把补偿量叠加到瞄准设定点。
//
// 该文件不包含任何 Android / ImGui / 驱动依赖, 方便在主机上跑量化回归。

#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aimcore {

// ---------------------------------------------------------------------------
// 基础数学
// ---------------------------------------------------------------------------
constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 57.29577951308232f;
constexpr float kDegToRad = 0.017453292519943295f;

struct Vec2 {
  float x = 0.0f;
  float y = 0.0f;
  Vec2() = default;
  Vec2(float x_, float y_) : x(x_), y(y_) {}
};

struct Vec3 {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  Vec3() = default;
  Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
};

inline Vec3 operator+(const Vec3 &a, const Vec3 &b) {
  return Vec3(a.x + b.x, a.y + b.y, a.z + b.z);
}
inline Vec3 operator-(const Vec3 &a, const Vec3 &b) {
  return Vec3(a.x - b.x, a.y - b.y, a.z - b.z);
}
inline Vec3 operator*(const Vec3 &a, float s) {
  return Vec3(a.x * s, a.y * s, a.z * s);
}
inline Vec3 &operator+=(Vec3 &a, const Vec3 &b) {
  a.x += b.x;
  a.y += b.y;
  a.z += b.z;
  return a;
}
inline float Dot(const Vec3 &a, const Vec3 &b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline float LengthSq(const Vec3 &a) { return Dot(a, a); }
inline float Length(const Vec3 &a) { return sqrtf(LengthSq(a)); }
inline float Length2D(const Vec3 &a) { return sqrtf(a.x * a.x + a.y * a.y); }
inline Vec3 Normalize(const Vec3 &a) {
  const float len = Length(a);
  return len > 1.0e-6f ? a * (1.0f / len) : Vec3(0.0f, 0.0f, 0.0f);
}
inline bool Finite(const Vec3 &a) {
  return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z);
}

inline float Clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

// 把角度差归一到 (-180, 180]。
float Wrap180(float deg);

// UE 角度约定: yaw 从 +X 转向 +Y, pitch 向上为正, 单位度。
Vec3 DirectionFromAngles(float yaw_deg, float pitch_deg);
void AnglesFromDirection(const Vec3 &dir, float &yaw_deg, float &pitch_deg);

// 两条单位方向向量之间的夹角 (度)。
float AngleBetweenDeg(const Vec3 &a, const Vec3 &b);

// 人类运动模型用的最小冲击轨迹 (0..1 -> 0..1, 起止速度/加速度为 0)。
float MinJerk(float t);

// Fitts 定律: 动作时长 (秒)。distance_deg = 需要转过的角度,
// width_deg = 目标角直径, speed_scale > 1 表示更快。
float FittsDuration(float distance_deg, float width_deg, float speed_scale);

// 可复现的近似高斯噪声 (Box-Muller, xorshift128 状态由调用方持有)。
struct Rng {
  uint32_t s0 = 0x9E3779B9u;
  uint32_t s1 = 0x243F6A88u;
  uint32_t s2 = 0xB7E15162u;
  uint32_t s3 = 0xDEADBEEFu;
  explicit Rng(uint32_t seed = 0x9E3779B9u);
  uint32_t Next();
  float Uniform();          // [0, 1)
  float Symmetric();        // [-1, 1)
  float Gaussian();         // N(0, 1)
  float Range(float lo, float hi);
};

// ---------------------------------------------------------------------------
// 武器 / 自瞄部位
// ---------------------------------------------------------------------------
enum class AimPart : int {
  Smart = 0,  // 依次尝试头 -> 胸 -> 骨盆, 取第一个没有被掩体挡住的
  Head = 1,
  Chest = 2,
  Pelvis = 3,
  Count = 4,
};

const char *AimPartName(AimPart part);

enum class TriggerMode : int {
  Always = 0,     // 常开: 圈内有目标就吸
  OnFire = 1,     // 开火时: 只有按住开火键才吸
  OnAds = 2,      // 开镜时: 只有开镜状态才吸
  FireOrAds = 3,  // 开火或开镜
};

struct WeaponProfile {
  int category = 0;              // 1 步枪 2 冲锋枪 3 霰弹 4 机枪 5 射手 6 狙击 7 手枪 8 发射器
  int rpm = 600;                 // 循环射速, 用于压枪节拍
  float muzzle_speed_mps = 780;  // 弹速 (米/秒)
  float recoil_scale = 1.0f;     // 后坐力强度系数
  float hipfire_spread_deg = 1.0f;
  const char *name = "unknown";
};

// 武器号 -> 类别/弹速。武器号形如 18010000001 (基础枪) / 28010020001 (皮肤),
// 取 11 位里的 4 位品类前缀判断: 1801 步枪, 1802 冲锋枪 ... 2801 步枪皮肤。
WeaponProfile WeaponProfileForId(int64_t weapon_id);

// ---------------------------------------------------------------------------
// 目标 / 世界快照
// ---------------------------------------------------------------------------
// 骨骼下标与 dfm_esp 的 BonePt 一致: 0 头 1 胸 2 骨盆, 其余为四肢。
constexpr int kBoneHead = 0;
constexpr int kBoneChest = 1;
constexpr int kBonePelvis = 2;
constexpr int kBoneCount = 15;

struct Target {
  uint64_t id = 0;
  Vec3 bone[kBoneCount];
  uint32_t bone_mask = 0;
  Vec3 center;                         // 胶囊中心 (根坐标)
  Vec3 velocity;                       // cm/s, 内存直读; 无效时为零
  bool velocity_valid = false;
  float dist_m = 0.0f;
  float hp = 100.0f;                   // 0..100, 无效时 100
  bool hp_valid = false;
  bool ai = false;                     // 人机
  bool downed = false;                 // 倒地
  bool dead = false;
  bool firing = false;                 // 目标正在开火 (威胁加权)
  bool scoped = false;
  bool enemy = true;                   // 由集成层按队伍/阵营判定
};

struct World {
  double now_s = 0.0;          // steady_clock 秒
  double snapshot_s = 0.0;     // 目标快照的采集时刻
  uint64_t generation = 0;     // 快照代次: 相同代次不重复喂卡尔曼
  Vec3 cam_pos;
  float cam_yaw = 0.0f;
  float cam_pitch = 0.0f;
  float cam_roll = 0.0f;
  float fov_deg = 90.0f;       // 水平 FOV
  float screen_w = 1080.0f;    // 物理像素
  float screen_h = 2400.0f;
  bool scoped = false;         // 自身开镜
  bool firing = false;         // 自身开火 (扳机触发)
  bool recoil_active = false;  // 压枪: 开火位或弹匣减少
  int ammo = -1;               // 弹匣余弹, -1 = 未知
  int ammo_max = -1;
  bool trigger_ok = true;      // 触发方式判定结果 (集成层算)
  WeaponProfile weapon;
  bool geometry_available = false;
  std::vector<Target> targets;
};

enum class Vis : int {
  Unknown = -1,
  Clear = 0,
  Blocked = 1,
};

// 遮挡查询: 返回 1 被掩体挡住, 0 露出, -1 无法判定。原点/终点为世界坐标 cm。
using OccludeFn = std::function<int(const Vec3 &, const Vec3 &)>;

// ---------------------------------------------------------------------------
// 输出
// ---------------------------------------------------------------------------
struct Output {
  bool engage = false;
  bool gyro_active = false;  // 本帧是否需要注入陀螺仪样本
  uint64_t target_id = 0;
  AimPart part = AimPart::Chest;
  Vec3 aim_point;        // 世界坐标最终瞄点 (含预判/重力补偿)
  Vec3 predicted_point;  // 目标原始预测位置 (调试)
  float aim_yaw = 0.0f;
  float aim_pitch = 0.0f;
  float setpoint_yaw = 0.0f;
  float setpoint_pitch = 0.0f;
  float err_yaw = 0.0f;
  float err_pitch = 0.0f;
  float cmd_yaw_dps = 0.0f;
  float cmd_pitch_dps = 0.0f;
  float gyro_x = 0.0f;
  float gyro_y = 0.0f;
  float tof_s = 0.0f;
  float dist_m = 0.0f;
  float target_width_deg = 0.0f;
  float fov_angle_deg = 0.0f;
  float recoil_pitch = 0.0f;
  float recoil_yaw = 0.0f;
  bool occluded = false;
  bool calibrated = false;
  bool calibrating = false;
  bool gyro_probe = false;     // 本帧输出是校准探针
  bool cover_checked = false;
  bool ray_ok = false;
  int candidates = 0;
  float gain_dps_per_unit = 0.0f;
  const char *state = "idle";

  // ---- 诊断: 为什么没锁上 ------------------------------------------------
  // 这些计数只描述本帧的候选目标, 供菜单显示过滤原因, 不参与控制。
  int targets_total = 0;
  int reject_ai = 0;
  int reject_downed = 0;
  int reject_distance = 0;
  int reject_fov = 0;
  int reject_bone = 0;
  int reject_ray = 0;
  int reject_cover = 0;
  bool trigger_blocked = false;
  float nearest_dist_m = 0.0f;
  float nearest_angle_deg = 0.0f;
  // 实际视角角速度 / 指令角速度 的比值。≈1 说明映射准确; ≈0 说明注入没被
  // 游戏消费 (陀螺仪没开/驱动没生效)。
  float gyro_response = 1.0f;
  int gyro_samples = 0;
};

// ---------------------------------------------------------------------------
// 几何: 解析碰撞体
// ---------------------------------------------------------------------------
bool RaySphere(const Vec3 &origin, const Vec3 &dir, const Vec3 &center,
               float radius, float &t);
bool RayCapsule(const Vec3 &origin, const Vec3 &dir, const Vec3 &a,
                const Vec3 &b, float radius, float &t);
float PointSegmentDistance(const Vec3 &p, const Vec3 &a, const Vec3 &b);

// 射线是否命中目标碰撞体。max_t 是最大距离 (cm)。返回命中的部位。
bool RayHitsTarget(const Vec3 &origin, const Vec3 &dir, const Target &target,
                   float max_t, float &hit_t, int &bone_index);

// ---------------------------------------------------------------------------
// 配置
// ---------------------------------------------------------------------------
struct Config {
  bool master = true;

  AimPart part = AimPart::Smart;
  bool ignore_ai = true;
  bool ignore_downed = true;
  TriggerMode trigger = TriggerMode::Always;

  float fov_radius_px = 260.0f;     // 自瞄圈半径 (物理像素)
  float hipfire_distance_m = 25.0f; // 腰射距离: 之内不要求开镜
  float ads_distance_m = 300.0f;    // 开镜距离: 之外不瞄
  bool require_scope_beyond_hipfire = true;
  bool hipfire_body_aim = true;     // 腰射时智能部位从胸开始 (散布大, 不打头)

  float aim_speed_dps = 240.0f;     // 瞄准速度: 最大视角角速度
  float deadzone_deg = 0.08f;       // 死区: 误差小于此值不动

  float prediction_scale = 1.0f;    // 预判强度 0..1.5
  float latency_ms = 30.0f;         // 网络/管线延迟补偿
  float gravity_scale = 1.0f;       // 重力下坠系数 (0 = 无下坠)

  bool cover_check = true;          // 掩体判断
  bool aim_ray = true;              // 瞄准射线 (遮挡强校验 + 绘制)

  bool humanize = true;             // 伪人手
  float humanize_strength = 65.0f;  // 0..100, 越大越像人 (更慢/更抖/有反应)
  float reaction_ms = 150.0f;       // 基础反应时间

  bool recoil = true;               // 压枪
  float recoil_strength = 1.0f;     // 0..1.5

  // 陀螺仪映射。gain = 每个注入单位带来的视角角速度 (deg/s)。
  // 默认按「驱动单位 = rad/s, 1 单位 ≈ 57.3 deg/s」估算, 实机由校准修正。
  float gyro_gain_dps_per_unit = 45.0f;  // 未校准时的基础增益
  float gyro_gain_multiplier = 1.0f;     // 校准后仍然生效的倍率
  float gyro_invert_x = 0.0f;  // 0/1, 翻转注入轴 X
  float gyro_invert_y = 1.0f;  // 0/1, 翻转注入轴 Y
  bool auto_calibrate = true;

  // 控制器增益 (一般不用改)。
  float servo_kp = 11.0f;
  float servo_ki = 42.0f;
  float servo_kd = 0.45f;
  float servo_max_accel_dps2 = 4000.0f;
  float tracking_rate_mix = 1.0f;

  // 目标的瞄准部位角直径估计 (cm), 用于 Fitts 时长。
  float head_width_cm = 24.0f;
  float torso_width_cm = 46.0f;
};

// ---------------------------------------------------------------------------
// 卡尔曼跟踪
// ---------------------------------------------------------------------------
struct Track {
  uint64_t id = 0;
  bool init = false;
  double t = 0.0;
  double last_seen = 0.0;
  Vec3 p, v, a;
  float P[6][6] = {};
  int samples = 0;
  float accel_sigma = 600.0f;  // 过程噪声: 加速度标准差 cm/s^2
  float q_boost = 1.0f;        // NIS 自适应过程噪声倍率

  void Init(const Vec3 &position, const Vec3 &velocity, bool has_velocity,
            double now, float pos_sigma, float vel_sigma);
  void PredictTo(double target_time);
  void Update(const Vec3 &z, const Vec3 &z_vel, bool has_vel, double now,
              float pos_sigma, float vel_sigma);
  Vec3 PositionAt(double target_time) const;
  Vec3 VelocityAt(double target_time) const;
};

// ---------------------------------------------------------------------------
// 人类运动模型
// ---------------------------------------------------------------------------
struct Humanizer {
  bool active = false;
  uint64_t id = 0;
  Vec2 pos;   // 当前设定点 (yaw, pitch)
  Vec2 vel;   // 设定点角速度
  Vec2 desired_prev;
  double t_engage = 0.0;
  double t_start = 0.0;
  float omega = 9.0f;
  float zeta = 0.93f;
  float tremor_amp = 0.035f;
  float speed_scale = 1.0f;
  float reaction_s = 0.15f;
  float phase[3] = {0.0f, 2.1f, 4.2f};  // 震颤相位
  Rng rng{0x51ED270Bu};

  void Disengage();
  void Engage(uint64_t target_id, const Vec2 &current, double now,
              const Config &cfg, float error_deg, float target_width_deg);
  Vec2 Step(double now, float dt, const Vec2 &desired,
            const Vec2 &desired_rate, const Config &cfg);
};

// ---------------------------------------------------------------------------
// 闭环伺服
// ---------------------------------------------------------------------------
struct Servo {
  float integ_yaw = 0.0f;
  float integ_pitch = 0.0f;
  float out_yaw = 0.0f;
  float out_pitch = 0.0f;
  float cam_rate_yaw = 0.0f;
  float cam_rate_pitch = 0.0f;
  bool holding = false;

  void Reset();
  // 返回期望视角角速度 (deg/s)。deadzone 在内部处理。
  void Step(float dt, float err_yaw, float err_pitch, float ff_yaw,
            float ff_pitch, const Config &cfg);
};

// ---------------------------------------------------------------------------
// 后坐力
// ---------------------------------------------------------------------------
struct Recoil {
  bool was_firing = false;
  int prev_ammo = -1;
  double last_shot_s = 0.0;
  double next_shot_s = 0.0;
  int shot_index = 0;
  float accum_pitch_cmd = 0.0f;   // 两次射击之间闭环指令积分, 自适应用
  float pattern_scale = 1.0f;     // 学习到的后坐力强度系数
  int learn_samples = 0;
  float adapt_timer = 0.0f;
  float comp_yaw = 0.0f;
  float comp_pitch = 0.0f;

  void Reset();
  // 返回本帧需要叠加到设定点的补偿角 (度)。firing 为自身开火状态,
  // ammo 为弹匣余弹 (-1 未知), engaged 表示当前是否在追瞄目标。
  void Step(double now, float dt, bool firing, int ammo,
            const WeaponProfile &weapon, bool engaged, const Config &cfg,
            float cmd_pitch_dps, float cmd_yaw_dps);
};

enum class RejectReason : int {
  None = 0,
  NoTrack,
  NoBone,
  OutsideFov,
  RayMiss,
  Occluded,
};

// ---------------------------------------------------------------------------
// 自瞄引擎
// ---------------------------------------------------------------------------
class Engine {
 public:
  Engine();

  void Reset();
  void SetConfig(const Config &cfg);
  const Config &GetConfig() const { return cfg_; }

  void SetOccluder(OccludeFn fn) { occluder_ = std::move(fn); }

  // 主入口。每帧调用一次 (控制频率建议 120~500Hz)。
  Output Tick(const World &world);

  // 校准。
  void RequestCalibration(double now_s);
  bool IsCalibrating() const { return calib_active_; }
  bool Calibrated() const { return gyro_calibrated_; }
  int CalibrationAttempts() const { return calib_attempts_; }
  float GainEstimate() const;
  const char *CalibrationState() const { return calib_state_; }
  // 单测用: 直接写入映射矩阵 (view_dps = m * units)。
  void SetGyroMapping(float m00, float m01, float m10, float m11);

  const Output &LastOutput() const { return last_; }
  // 当前锁定目标的世界瞄点 (供覆盖层绘制), 没有目标时 engage=false。
  bool LockedAimPoint(Vec3 &out) const;

  // 调试: 当前所有跟踪目标。
  const std::unordered_map<uint64_t, Track> &Tracks() const { return tracks_; }

 private:
  struct Candidate {
    const Target *target = nullptr;
    Track *track = nullptr;
    AimPart part = AimPart::Chest;
    Vec3 aim_point;
    Vec3 predicted;
    Vec3 predicted_center;
    Vec3 aim_dir;
    float tof = 0.0f;
    float yaw = 0.0f;
    float pitch = 0.0f;
    float angle_deg = 0.0f;
    float dist_m = 0.0f;
    float width_deg = 0.0f;
    float score = 0.0f;
    bool visible = true;
    bool occluded = false;
    bool ray_ok = true;
    float fov_angle_deg = 0.0f;
    uint64_t id = 0;
  };

  struct VisCache {
    double t = -1.0e9;
    Vis vis[3] = {Vis::Unknown, Vis::Unknown, Vis::Unknown};
  };

  bool UpdateTracks(const World &world);
  void PruneTracks(const World &world);
  float FovAngleDeg(const World &world) const;
  bool DistanceAllowed(const World &world, float dist_m) const;
  bool TargetAllowed(const World &world, const Target &target) const;
  bool BuildCandidate(const World &world, const Target &target, AimPart part,
                      Candidate &out, RejectReason *reason);
  bool CheckVisible(const World &world, uint64_t id, AimPart part,
                    const Vec3 &aim_point);
  void ScoreCandidates(const World &world, std::vector<Candidate> &list);
  const Track *FindTrack(uint64_t id) const;

  void TickCalibration(const World &world, Output &out);
  void CommandToGyro(const World &world, float yaw_dps, float pitch_dps,
                     Output &out) const;

  Config cfg_;
  std::unordered_map<uint64_t, Track> tracks_;
  std::unordered_map<uint64_t, VisCache> vis_cache_;
  OccludeFn occluder_;

  Humanizer humanizer_;
  Servo servo_;
  Recoil recoil_;
  std::vector<Candidate> candidates_;

  double last_tick_s_ = 0.0;
  uint64_t last_generation_ = 0;
  float cam_prev_yaw_ = 0.0f;
  float cam_prev_pitch_ = 0.0f;
  bool cam_prev_valid_ = false;
  float desired_prev_yaw_ = 0.0f;
  float desired_prev_pitch_ = 0.0f;
  bool desired_prev_valid_ = false;
  uint64_t locked_id_ = 0;
  double lock_since_s_ = 0.0;
  double last_target_seen_s_ = 0.0;
  float last_aim_yaw_ = 0.0f;
  float last_aim_pitch_ = 0.0f;
  float recoil_prev_pitch_ = 0.0f;
  float recoil_prev_yaw_ = 0.0f;

  // 陀螺仪映射: view_dps = m * units。
  float map_[2][2] = {{57.2958f, 0.0f}, {0.0f, -57.2958f}};
  float map_inv_[2][2] = {{0.0174533f, 0.0f}, {0.0f, -0.0174533f}};
  bool gyro_calibrated_ = false;
  float map_scale_ = 1.0f;  // 闭环自适应增益 (对校准值的微调)
  float gain_multiplier_ = 1.0f;
  float base_map_[2][2] = {{45.0f, 0.0f}, {0.0f, -45.0f}};
  float base_inv_[2][2] = {{0.0222f, 0.0f}, {0.0f, -0.0222f}};
  bool have_base_map_ = false;
  float response_ = 1.0f;   // 实测响应比 (仅诊断/显示)
  int response_samples_ = 0;

  // 校准状态机。
  bool calib_pending_ = false;
  bool calib_active_ = false;
  int calib_phase_ = 0;
  int calib_attempts_ = 0;
  double calib_phase_t0_ = 0.0;
  double calib_retry_at_ = -1.0;
  Vec2 calib_start_;
  float calib_delta_[4][2] = {};  // +x,-x,+y,-y 的 Δ(yaw,pitch)
  float calib_cmd_x_ = 0.0f;
  float calib_cmd_y_ = 0.0f;
  char calib_state_[48] = "uncalibrated";

  Output last_;
};

// 供集成层/测试使用的辅助: 把 2x2 矩阵求逆, 失败返回 false。
bool Invert2x2(const float m[2][2], float out[2][2]);

}  // namespace aimcore
