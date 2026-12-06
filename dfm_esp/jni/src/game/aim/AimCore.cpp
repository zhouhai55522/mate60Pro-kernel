// 陀螺仪自瞄算法核心实现。见 AimCore.h 顶部的分层说明。

#include "game/aim/AimCore.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimcore {
namespace {

constexpr float kGravity = 980.0f;  // UE 默认重力, cm/s^2

bool Inv3(const float m[3][3], float out[3][3]) {
  const float det =
      m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
      m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
      m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
  if (!std::isfinite(det) || fabsf(det) < 1.0e-9f)
    return false;
  const float inv = 1.0f / det;
  out[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * inv;
  out[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * inv;
  out[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * inv;
  out[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) * inv;
  out[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * inv;
  out[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * inv;
  out[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * inv;
  out[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * inv;
  out[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * inv;
  return true;
}

float AimCategoryBaseKick(int category) {
  switch (category) {
  case 1: return 0.46f;   // 步枪
  case 2: return 0.30f;   // 冲锋枪
  case 3: return 1.25f;   // 霰弹
  case 4: return 0.52f;   // 机枪
  case 5: return 0.95f;   // 射手步枪
  case 6: return 1.85f;   // 狙击
  case 7: return 0.62f;   // 手枪
  case 8: return 0.30f;   // 发射器
  default: return 0.45f;
  }
}

void PatternKick(const WeaponProfile &weapon, int shot_index, float scale,
                 float &pitch, float &yaw) {
  const float base = AimCategoryBaseKick(weapon.category) * weapon.recoil_scale;
  const int idx = shot_index < 1 ? 1 : shot_index;
  const float decay = powf(0.93f, (float)(idx - 1));
  pitch = base * decay * scale;
  yaw = 0.11f * sinf((float)idx * 1.9f + (float)weapon.category * 0.7f) *
        decay * scale;
}

}  // namespace

// ---------------------------------------------------------------------------
// 基础数学
// ---------------------------------------------------------------------------
float Wrap180(float deg) {
  float d = fmodf(deg + 180.0f, 360.0f);
  if (d < 0.0f)
    d += 360.0f;
  return d - 180.0f;
}

Vec3 DirectionFromAngles(float yaw_deg, float pitch_deg) {
  const float yaw = yaw_deg * kDegToRad;
  const float pitch = pitch_deg * kDegToRad;
  const float cp = cosf(pitch);
  return Vec3(cp * cosf(yaw), cp * sinf(yaw), sinf(pitch));
}

void AnglesFromDirection(const Vec3 &dir, float &yaw_deg, float &pitch_deg) {
  yaw_deg = atan2f(dir.y, dir.x) * kRadToDeg;
  pitch_deg = atan2f(dir.z, sqrtf(dir.x * dir.x + dir.y * dir.y)) * kRadToDeg;
}

float AngleBetweenDeg(const Vec3 &a, const Vec3 &b) {
  const float len = Length(a) * Length(b);
  if (len < 1.0e-9f)
    return 180.0f;
  const float c = Clampf(Dot(a, b) / len, -1.0f, 1.0f);
  return acosf(c) * kRadToDeg;
}

float MinJerk(float t) {
  t = Clampf(t, 0.0f, 1.0f);
  const float t3 = t * t * t;
  const float t4 = t3 * t;
  const float t5 = t4 * t;
  return 10.0f * t3 - 15.0f * t4 + 6.0f * t5;
}

float FittsDuration(float distance_deg, float width_deg, float speed_scale) {
  const float d = std::max(0.05f, distance_deg);
  const float w = std::max(0.15f, width_deg);
  // Fitts: MT = a + b * log2(2D/W + 1)。a/b 取人手在触屏上的经验值。
  const float mt = 0.075f + 0.105f * log2f(2.0f * d / w + 1.0f);
  const float scale = std::max(0.25f, speed_scale);
  return Clampf(mt / scale, 0.05f, 0.9f);
}

Rng::Rng(uint32_t seed) {
  s0 = seed | 1u;
  s1 = 0x243F6A88u ^ (seed << 1);
  s2 = 0xB7E15162u ^ (seed >> 1);
  s3 = 0xDEADBEEFu ^ (seed * 2654435761u);
  if (s1 == 0)
    s1 = 1;
  if (s2 == 0)
    s2 = 1;
  if (s3 == 0)
    s3 = 1;
}

uint32_t Rng::Next() {
  const uint32_t t = s1 << 9;
  s2 ^= s0;
  s3 ^= s1;
  s1 ^= s2;
  s0 ^= s3;
  s2 ^= t;
  s3 = (s3 << 11) | (s3 >> 21);
  return s0 + s3;
}

float Rng::Uniform() {
  return (float)(Next() >> 8) * (1.0f / 16777216.0f);
}

float Rng::Symmetric() { return Uniform() * 2.0f - 1.0f; }

float Rng::Range(float lo, float hi) { return lo + (hi - lo) * Uniform(); }

float Rng::Gaussian() {
  // Box-Muller, 避免 log(0)。
  float u1 = Uniform();
  const float u2 = Uniform();
  if (u1 < 1.0e-6f)
    u1 = 1.0e-6f;
  return sqrtf(-2.0f * logf(u1)) * cosf(2.0f * kPi * u2);
}

const char *AimPartName(AimPart part) {
  switch (part) {
  case AimPart::Smart: return "smart";
  case AimPart::Head: return "head";
  case AimPart::Chest: return "chest";
  case AimPart::Pelvis: return "pelvis";
  default: return "?";
  }
}

// ---------------------------------------------------------------------------
// 武器
// ---------------------------------------------------------------------------
WeaponProfile WeaponProfileForId(int64_t weapon_id) {
  WeaponProfile p;
  if (weapon_id <= 0) {
    p.name = "default";
    return p;
  }
  // 11 位武器号: 18010000001 -> 前缀 1801; 28010020001 -> 前缀 2801。
  const int64_t prefix = (weapon_id / 10000000LL) % 10000LL;
  int category = 0;
  if (prefix == 1899)
    category = 4;  // 固定机枪
  else if (prefix >= 1800 && prefix < 1900)
    category = (int)(prefix % 100);
  else if (prefix >= 2800 && prefix < 2810)
    category = (int)(prefix % 100);
  else
    category = 0;

  p.category = category;
  switch (category) {
  case 1:  // 步枪
    p.muzzle_speed_mps = 790.0f;
    p.rpm = 650;
    p.recoil_scale = 1.0f;
    p.hipfire_spread_deg = 1.05f;
    p.name = "rifle";
    break;
  case 2:  // 冲锋枪
    p.muzzle_speed_mps = 430.0f;
    p.rpm = 800;
    p.recoil_scale = 0.72f;
    p.hipfire_spread_deg = 1.35f;
    p.name = "smg";
    break;
  case 3:  // 霰弹枪
    p.muzzle_speed_mps = 400.0f;
    p.rpm = 90;
    p.recoil_scale = 1.6f;
    p.hipfire_spread_deg = 3.6f;
    p.name = "shotgun";
    break;
  case 4:  // 机枪
    p.muzzle_speed_mps = 830.0f;
    p.rpm = 700;
    p.recoil_scale = 1.15f;
    p.hipfire_spread_deg = 1.5f;
    p.name = "lmg";
    break;
  case 5:  // 射手步枪
    p.muzzle_speed_mps = 840.0f;
    p.rpm = 300;
    p.recoil_scale = 1.35f;
    p.hipfire_spread_deg = 1.2f;
    p.name = "dmr";
    break;
  case 6:  // 狙击
    p.muzzle_speed_mps = 900.0f;
    p.rpm = 45;
    p.recoil_scale = 2.0f;
    p.hipfire_spread_deg = 2.2f;
    p.name = "sniper";
    break;
  case 7:  // 手枪
    p.muzzle_speed_mps = 380.0f;
    p.rpm = 350;
    p.recoil_scale = 0.85f;
    p.hipfire_spread_deg = 1.7f;
    p.name = "pistol";
    break;
  case 8:  // 发射器
    p.muzzle_speed_mps = 120.0f;
    p.rpm = 30;
    p.recoil_scale = 1.0f;
    p.hipfire_spread_deg = 2.0f;
    p.name = "launcher";
    break;
  default:
    p.muzzle_speed_mps = 780.0f;
    p.rpm = 600;
    p.recoil_scale = 1.0f;
    p.hipfire_spread_deg = 1.2f;
    p.name = "default";
    break;
  }
  return p;
}

// ---------------------------------------------------------------------------
// 解析碰撞体
// ---------------------------------------------------------------------------
bool RaySphere(const Vec3 &origin, const Vec3 &dir, const Vec3 &center,
               float radius, float &t) {
  const Vec3 oc = origin - center;
  const float b = Dot(oc, dir);
  const float c = Dot(oc, oc) - radius * radius;
  const float disc = b * b - c;
  if (disc < 0.0f)
    return false;
  const float sq = sqrtf(disc);
  float hit = -b - sq;
  if (hit < 0.0f)
    hit = -b + sq;
  if (hit < 0.0f)
    return false;
  t = hit;
  return true;
}

float PointSegmentDistance(const Vec3 &p, const Vec3 &a, const Vec3 &b) {
  const Vec3 ab = b - a;
  const float denom = LengthSq(ab);
  if (denom < 1.0e-6f)
    return Length(p - a);
  float t = Dot(p - a, ab) / denom;
  t = Clampf(t, 0.0f, 1.0f);
  return Length(p - (a + ab * t));
}

bool RayCapsule(const Vec3 &origin, const Vec3 &dir, const Vec3 &a,
                const Vec3 &b, float radius, float &t) {
  // 射线 vs 胶囊: 先按无限圆柱求交, 再判断投影是否落在段内; 段外退化为球。
  const Vec3 ba = b - a;
  const Vec3 oa = origin - a;
  const float baba = Dot(ba, ba);
  if (baba < 1.0e-6f)
    return RaySphere(origin, dir, a, radius, t);
  const float bard = Dot(ba, dir);
  const float baoa = Dot(ba, oa);
  const float rdoa = Dot(dir, oa);
  const float oaoa = Dot(oa, oa);
  const float aa = baba - bard * bard;
  const float bb = baba * rdoa - baoa * bard;
  const float cc = baba * oaoa - baoa * baoa - radius * radius * baba;
  if (fabsf(aa) > 1.0e-9f) {
    const float h = bb * bb - aa * cc;
    if (h >= 0.0f) {
      const float sq = sqrtf(h);
      float hit = (-bb - sq) / aa;
      const float y = baoa + hit * bard;
      if (hit > 0.0f && y > 0.0f && y < baba) {
        t = hit;
        return true;
      }
      hit = (-bb + sq) / aa;
      const float y2 = baoa + hit * bard;
      if (hit > 0.0f && y2 > 0.0f && y2 < baba) {
        t = hit;
        return true;
      }
    }
  }
  float best = 1.0e30f;
  float hit = 0.0f;
  if (RaySphere(origin, dir, a, radius, hit) && hit < best)
    best = hit;
  if (RaySphere(origin, dir, b, radius, hit) && hit < best)
    best = hit;
  if (best < 1.0e29f) {
    t = best;
    return true;
  }
  return false;
}

bool RayHitsTarget(const Vec3 &origin, const Vec3 &dir, const Target &target,
                   float max_t, float &hit_t, int &bone_index) {
  const Vec3 d = Normalize(dir);
  if (!Finite(d) || LengthSq(d) < 0.5f)
    return false;
  bool found = false;
  float best = max_t;
  int best_bone = -1;

  const bool head_ok = (target.bone_mask & (1u << kBoneHead)) != 0;
  const bool chest_ok = (target.bone_mask & (1u << kBoneChest)) != 0;
  const bool pelvis_ok = (target.bone_mask & (1u << kBonePelvis)) != 0;

  float t = 0.0f;
  if (head_ok && RaySphere(origin, d, target.bone[kBoneHead], 13.0f, t) &&
      t < best) {
    best = t;
    best_bone = kBoneHead;
    found = true;
  }
  if (chest_ok && pelvis_ok &&
      RayCapsule(origin, d, target.bone[kBoneChest], target.bone[kBonePelvis],
                 17.5f, t) &&
      t < best) {
    best = t;
    best_bone = kBoneChest;
    found = true;
  }
  if (pelvis_ok && RaySphere(origin, d, target.bone[kBonePelvis], 15.0f, t) &&
      t < best) {
    best = t;
    best_bone = kBonePelvis;
    found = true;
  }
  if (!found)
    return false;
  hit_t = best;
  bone_index = best_bone;
  return true;
}

bool Invert2x2(const float m[2][2], float out[2][2]) {
  const float det = m[0][0] * m[1][1] - m[0][1] * m[1][0];
  if (!std::isfinite(det) || fabsf(det) < 1.0e-9f)
    return false;
  const float inv = 1.0f / det;
  out[0][0] = m[1][1] * inv;
  out[0][1] = -m[0][1] * inv;
  out[1][0] = -m[1][0] * inv;
  out[1][1] = m[0][0] * inv;
  return true;
}

// ---------------------------------------------------------------------------
// 卡尔曼
// ---------------------------------------------------------------------------
void Track::Init(const Vec3 &position, const Vec3 &velocity, bool has_velocity,
                 double now, float pos_sigma, float vel_sigma) {
  init = true;
  t = now;
  last_seen = now;
  p = position;
  v = has_velocity ? velocity : Vec3();
  a = Vec3();
  samples = 1;
  accel_sigma = 600.0f;
  q_boost = 1.0f;
  memset(P, 0, sizeof(P));
  const float ps2 = pos_sigma * pos_sigma;
  const float vs2 = vel_sigma * vel_sigma;
  for (int i = 0; i < 3; ++i) {
    P[i][i] = ps2;
    P[i + 3][i + 3] = vs2;
  }
}

void Track::PredictTo(double target_time) {
  if (!init)
    return;
  const double dt_raw = target_time - t;
  if (dt_raw <= 0.0)
    return;
  const float dt = (float)std::min(dt_raw, 2.0);
  p += v * dt;
  v += a * dt;
  t = target_time;

  // P = F P F^T + Q, F = [[I, dt I], [0, I]]
  float fp[6][6];
  for (int i = 0; i < 6; ++i) {
    for (int j = 0; j < 6; ++j) {
      float value = P[i][j];
      if (i < 3)
        value += dt * P[i + 3][j];
      fp[i][j] = value;
    }
  }
  for (int i = 0; i < 6; ++i) {
    for (int j = 0; j < 6; ++j) {
      float value = fp[i][j];
      if (j < 3)
        value += dt * fp[i][j + 3];
      P[i][j] = value;
    }
  }

  const float q = accel_sigma * accel_sigma * q_boost;
  const float dt2 = dt * dt;
  const float dt3 = dt2 * dt;
  for (int i = 0; i < 3; ++i) {
    P[i][i] += q * dt3 / 3.0f;
    P[i + 3][i + 3] += q * dt;
    P[i][i + 3] += q * dt2 * 0.5f;
    P[i + 3][i] += q * dt2 * 0.5f;
  }
}

void Track::Update(const Vec3 &z, const Vec3 &z_vel, bool has_vel, double now,
                   float pos_sigma, float vel_sigma) {
  if (!init) {
    Init(z, z_vel, has_vel, now, pos_sigma, vel_sigma);
    return;
  }
  const float prev_vx = v.x, prev_vy = v.y, prev_vz = v.z;
  const double prev_t = t;
  PredictTo(now);
  if (!std::isfinite(z.x) || !std::isfinite(z.y) || !std::isfinite(z.z))
    return;

  // 位置更新
  const Vec3 y = z - p;
  float S[3][3];
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j)
      S[i][j] = P[i][j] + (i == j ? pos_sigma * pos_sigma : 0.0f);
  float Sinv[3][3];
  if (!Inv3(S, Sinv))
    return;
  float nis = 0.0f;
  for (int i = 0; i < 3; ++i) {
    const float yi = i == 0 ? y.x : (i == 1 ? y.y : y.z);
    for (int j = 0; j < 3; ++j) {
      const float yj = j == 0 ? y.x : (j == 1 ? y.y : y.z);
      nis += yi * Sinv[i][j] * yj;
    }
  }
  if (std::isfinite(nis)) {
    if (nis > 9.0f)
      q_boost = Clampf(q_boost * 1.6f, 0.3f, 30.0f);
    else if (nis < 1.5f)
      q_boost = Clampf(q_boost * 0.97f, 0.3f, 30.0f);
  }

  float K[6][3];
  for (int i = 0; i < 6; ++i) {
    for (int k = 0; k < 3; ++k) {
      float value = 0.0f;
      for (int j = 0; j < 3; ++j)
        value += P[i][j] * Sinv[j][k];
      K[i][k] = value;
    }
  }
  p += Vec3(K[0][0] * y.x + K[0][1] * y.y + K[0][2] * y.z,
            K[1][0] * y.x + K[1][1] * y.y + K[1][2] * y.z,
            K[2][0] * y.x + K[2][1] * y.y + K[2][2] * y.z);
  v += Vec3(K[3][0] * y.x + K[3][1] * y.y + K[3][2] * y.z,
            K[4][0] * y.x + K[4][1] * y.y + K[4][2] * y.z,
            K[5][0] * y.x + K[5][1] * y.y + K[5][2] * y.z);

  for (int i = 0; i < 6; ++i) {
    for (int j = 0; j < 6; ++j) {
      float value = P[i][j];
      for (int k = 0; k < 3; ++k)
        value -= K[i][k] * P[k][j];
      P[i][j] = value;
    }
  }

  // 速度直读 (内存里的 CharacterMovement::Velocity) 作为第二观测源。
  if (has_vel && samples >= 2 && Finite(z_vel)) {
    const Vec3 yv = z_vel - v;
    float Sv[3][3];
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j)
        Sv[i][j] = P[i + 3][j + 3] + (i == j ? vel_sigma * vel_sigma : 0.0f);
    float Svinv[3][3];
    if (Inv3(Sv, Svinv)) {
      float Kv[6][3];
      for (int i = 0; i < 6; ++i)
        for (int k = 0; k < 3; ++k) {
          float value = 0.0f;
          for (int j = 0; j < 3; ++j)
            value += P[i][j + 3] * Svinv[j][k];
          Kv[i][k] = value;
        }
      p += Vec3(Kv[0][0] * yv.x + Kv[0][1] * yv.y + Kv[0][2] * yv.z,
                Kv[1][0] * yv.x + Kv[1][1] * yv.y + Kv[1][2] * yv.z,
                Kv[2][0] * yv.x + Kv[2][1] * yv.y + Kv[2][2] * yv.z);
      v += Vec3(Kv[3][0] * yv.x + Kv[3][1] * yv.y + Kv[3][2] * yv.z,
                Kv[4][0] * yv.x + Kv[4][1] * yv.y + Kv[4][2] * yv.z,
                Kv[5][0] * yv.x + Kv[5][1] * yv.y + Kv[5][2] * yv.z);
      for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 6; ++j) {
          float value = P[i][j];
          for (int k = 0; k < 3; ++k)
            value -= Kv[i][k] * P[k + 3][j];
          P[i][j] = value;
        }
    }
  }

  // 加速度估计: 速度变化率的一阶低通, 用于短时外推。
  const float dtv = (float)std::max(1.0e-3, now - prev_t);
  const Vec3 accel((v.x - prev_vx) / dtv, (v.y - prev_vy) / dtv,
                   (v.z - prev_vz) / dtv);
  if (Finite(accel)) {
    a = a * 0.7f + accel * 0.3f;
    const float mag = Length(a);
    if (mag > 900.0f)
      a = a * (900.0f / mag);
  }
  // 数值对称化: 协方差必须对称, 否则长时间运行后特征值会漂。
  for (int i = 0; i < 6; ++i)
    for (int j = i + 1; j < 6; ++j) {
      const float sym = 0.5f * (P[i][j] + P[j][i]);
      P[i][j] = sym;
      P[j][i] = sym;
    }
  ++samples;
  last_seen = now;
}

Vec3 Track::PositionAt(double target_time) const {
  if (!init)
    return p;
  double dt_raw = target_time - t;
  dt_raw = std::max(-0.25, std::min(dt_raw, 1.5));
  const float dt = (float)dt_raw;
  const float decay = expf(-fabsf(dt) / 0.45f);
  return p + v * dt + a * (0.5f * dt * dt * decay);
}

Vec3 Track::VelocityAt(double target_time) const {
  if (!init)
    return v;
  double dt_raw = target_time - t;
  dt_raw = std::max(-0.25, std::min(dt_raw, 1.5));
  const float dt = (float)dt_raw;
  const float decay = expf(-fabsf(dt) / 0.45f);
  return v + a * (dt * decay);
}

// ---------------------------------------------------------------------------
// 人类运动模型
// ---------------------------------------------------------------------------
void Humanizer::Disengage() {
  active = false;
  id = 0;
  vel = Vec2();
}

void Humanizer::Engage(uint64_t target_id, const Vec2 &current, double now,
                       const Config &cfg, float error_deg,
                       float target_width_deg) {
  active = true;
  id = target_id;
  pos = current;
  vel = Vec2();
  desired_prev = current;
  t_engage = now;
  // 瞄准速度也作用在人类运动模型上: 否则开着伪人手时, 滑条只改伺服上限,
  // 实际动作时长由 Fitts 决定, 用户会觉得"改了没用"。
  const float user_speed =
      Clampf(cfg.aim_speed_dps / 180.0f, 0.35f, 2.5f);
  speed_scale = user_speed * (0.9f + 0.2f * rng.Uniform());

  const float strength = Clampf(cfg.humanize_strength, 0.0f, 100.0f);
  // 反应时间: 对数正态, 反应越"像人"越慢; 关闭伪人手时几乎是 0。
  const float base_reaction = cfg.reaction_ms * 0.001f;
  reaction_s = base_reaction * (0.65f + 0.0075f * strength) *
               expf(0.22f * rng.Gaussian());
  reaction_s = Clampf(reaction_s, 0.0f, 0.75f);
  if (!cfg.humanize)
    reaction_s = 0.0f;

  const float duration =
      FittsDuration(std::max(0.4f, error_deg), std::max(0.3f, target_width_deg),
                    speed_scale) *
      (0.85f + 0.35f * (strength / 100.0f));
  omega = Clampf(2.6f / std::max(0.06f, duration), 4.0f, 34.0f);
  zeta = 0.945f - 0.0006f * strength;  // 0.885 ~ 0.945, 留一点点过冲
  tremor_amp = cfg.humanize ? (0.008f + 0.00042f * strength) : 0.0f;
  t_start = now + reaction_s;
}

Vec2 Humanizer::Step(double now, float dt, const Vec2 &desired,
                     const Vec2 &desired_rate, const Config &cfg) {
  if (!active)
    return desired;
  desired_prev = desired;

  if (!cfg.humanize) {
    pos = desired;
    vel = Vec2();
    return pos;
  }

  if (now < t_start) {
    // 反应期内手还没动, 但视角由玩家自己控制; 设定点保持在原处。
    return pos;
  }

  const float omega2 = omega * omega;
  const float two_z_omega = 2.0f * zeta * omega;
  // yaw 必须按最短路径算: 目标在 ±180° 边界换边时, 直接相减会得到 358°,
  // 人手模型会把准星往反方向甩一整圈。
  const float dx = Wrap180(desired.x - pos.x);
  const float dy = desired.y - pos.y;
  float ax = omega2 * dx + two_z_omega * (desired_rate.x - vel.x);
  float ay = omega2 * dy + two_z_omega * (desired_rate.y - vel.y);
  const float a_max = 16000.0f;
  ax = Clampf(ax, -a_max, a_max);
  ay = Clampf(ay, -a_max, a_max);
  vel.x += ax * dt;
  vel.y += ay * dt;
  const float v_max = 900.0f;
  vel.x = Clampf(vel.x, -v_max, v_max);
  vel.y = Clampf(vel.y, -v_max, v_max);
  pos.x = Wrap180(pos.x + vel.x * dt);
  pos.y = Clampf(pos.y + vel.y * dt, -89.0f, 89.0f);

  // 生理震颤: 8~12Hz 的确定性正弦叠加 + 少量白噪声。对命中无影响, 但让
  // 陀螺仪样本和真人操作在频谱上更接近。
  const float t = (float)(now - t_engage);
  const float amp = tremor_amp;
  if (amp > 0.0f) {
    const float tremor_x =
        amp * (0.62f * sinf(2.0f * kPi * 8.3f * t + phase[0]) +
               0.28f * sinf(2.0f * kPi * 11.7f * t + phase[1]) +
               0.14f * sinf(2.0f * kPi * 5.1f * t + phase[2]));
    const float tremor_y =
        amp * (0.55f * sinf(2.0f * kPi * 9.1f * t + phase[1] + 1.7f) +
               0.30f * sinf(2.0f * kPi * 12.9f * t + phase[2] + 0.4f) +
               0.15f * sinf(2.0f * kPi * 6.7f * t + phase[0] + 2.1f));
    return Vec2(pos.x + tremor_x, pos.y + tremor_y);
  }
  return pos;
}

// ---------------------------------------------------------------------------
// 伺服
// ---------------------------------------------------------------------------
void Servo::Reset() {
  integ_yaw = 0.0f;
  integ_pitch = 0.0f;
  out_yaw = 0.0f;
  out_pitch = 0.0f;
  cam_rate_yaw = 0.0f;
  cam_rate_pitch = 0.0f;
  holding = false;
}

void Servo::Step(float dt, float err_yaw, float err_pitch, float ff_yaw,
                 float ff_pitch, const Config &cfg) {
  const float dz = std::max(0.0f, cfg.deadzone_deg);
  const float abs_yaw = fabsf(err_yaw);
  const float abs_pitch = fabsf(err_pitch);
  const float max_rate = std::max(20.0f, cfg.aim_speed_dps);

  // 死区滞回: 进入死区后要超出 1.6 倍才重新介入, 避免在边界上来回抖。
  const bool inside = abs_yaw < dz && abs_pitch < dz;
  if (holding) {
    if (abs_yaw > dz * 1.6f || abs_pitch > dz * 1.6f)
      holding = false;
  } else if (inside && fabsf(cam_rate_yaw) < 6.0f &&
             fabsf(cam_rate_pitch) < 6.0f) {
    holding = true;
  }

  if (holding) {
    integ_yaw *= 0.92f;
    integ_pitch *= 0.92f;
    const float decay = 18.0f * dt;
    out_yaw += Clampf(-out_yaw, -decay * 60.0f, decay * 60.0f);
    out_pitch += Clampf(-out_pitch, -decay * 60.0f, decay * 60.0f);
    return;
  }

  // 积分项只在贴近目标时累积: 大角度转移阶段灌积分是过冲的主要来源。
  // 同时做条件积分 (anti-windup): 输出已经饱和时不再累积, 否则实际角速度
  // 被陀螺仪增益/驱动 ±1.5 限幅卡住, 积分会一路涨到解饱和后猛冲。
  float next_i_yaw = integ_yaw;
  float next_i_pitch = integ_pitch;
  if (abs_yaw < 3.0f && abs_pitch < 3.0f) {
    next_i_yaw += err_yaw * dt;
    next_i_pitch += err_pitch * dt;
    const float limit = max_rate * 0.25f / std::max(1.0f, cfg.servo_ki);
    next_i_yaw = Clampf(next_i_yaw, -limit, limit);
    next_i_pitch = Clampf(next_i_pitch, -limit, limit);
  }

  const float u_yaw_raw = cfg.servo_kp * err_yaw + cfg.servo_ki * next_i_yaw +
                          cfg.servo_kd * (ff_yaw - cam_rate_yaw);
  const float u_pitch_raw = cfg.servo_kp * err_pitch +
                            cfg.servo_ki * next_i_pitch +
                            cfg.servo_kd * (ff_pitch - cam_rate_pitch);
  if (fabsf(u_yaw_raw) <= max_rate)
    integ_yaw = next_i_yaw;
  if (fabsf(u_pitch_raw) <= max_rate)
    integ_pitch = next_i_pitch;

  float u_yaw = Clampf(u_yaw_raw, -max_rate, max_rate);
  float u_pitch = Clampf(u_pitch_raw, -max_rate, max_rate);

  // 角加速度限幅: 抑制换目标时的瞬态冲击。
  const float max_delta = std::max(1.0f, cfg.servo_max_accel_dps2) * dt;
  out_yaw += Clampf(u_yaw - out_yaw, -max_delta, max_delta);
  out_pitch += Clampf(u_pitch - out_pitch, -max_delta, max_delta);
  out_yaw = Clampf(out_yaw, -max_rate, max_rate);
  out_pitch = Clampf(out_pitch, -max_rate, max_rate);
}

// ---------------------------------------------------------------------------
// 压枪
// ---------------------------------------------------------------------------
void Recoil::Reset() {
  was_firing = false;
  prev_ammo = -1;
  last_shot_s = 0.0;
  next_shot_s = 0.0;
  shot_index = 0;
  accum_pitch_cmd = 0.0f;
  pattern_scale = 1.0f;
  learn_samples = 0;
  adapt_timer = 0.0f;
  comp_yaw = 0.0f;
  comp_pitch = 0.0f;
}

void Recoil::Step(double now, float dt, bool firing, int ammo,
                  const WeaponProfile &weapon, bool engaged, const Config &cfg,
                  float cmd_pitch_dps, float cmd_yaw_dps) {
  (void)cmd_yaw_dps;
  if (!cfg.recoil) {
    comp_pitch = 0.0f;
    comp_yaw = 0.0f;
    was_firing = firing;
    prev_ammo = ammo;
    return;
  }

  const float rpm = (float)std::max(30, weapon.rpm);
  const double shot_period = 60.0 / (double)rpm;

  // 弹匣读数只有 20Hz, 高射速武器一次采样可能跨过 2~3 发: 按差值补发数,
  // 否则补偿曲线会低估后坐力。
  int shots = 0;
  if (firing) {
    if (!was_firing) {
      shots = 1;
      next_shot_s = now + shot_period;
    } else if (ammo >= 0 && prev_ammo >= 0) {
      if (ammo < prev_ammo)
        shots = std::min(prev_ammo - ammo, 10);
    } else if (now >= next_shot_s) {
      shots = 1;
      next_shot_s = now + shot_period;
    }
  }

  if (shots > 0) {
    const int before = shot_index;
    shot_index = std::min(shot_index + shots, 16);
    last_shot_s = now;
    if (before == 0)
      accum_pitch_cmd = 0.0f;
    if (ammo >= 0)
      next_shot_s = now + shot_period;
  }

  // 目标在移动时, 指令里混着追踪分量, 此时不学习后坐力曲线。
  if (firing && !engaged) {
    accum_pitch_cmd += cmd_pitch_dps * dt;
    adapt_timer += dt;
  }

  if (!firing && now - last_shot_s > 0.9) {
    shot_index = 0;
    accum_pitch_cmd = 0.0f;
    adapt_timer = 0.0f;
  }

  // 自适应: 稳态下闭环指令的积分就是真实后坐力在窗口内的总冲量。拿它和
  // 当前曲线在同一个窗口里的预期冲量比, 慢慢修正 pattern_scale。
  if (firing && !engaged && shot_index > 0 && adapt_timer >= 0.30f &&
      cfg.recoil_strength >= 0.1f) {
    const float window_shots = Clampf(0.30f / (float)shot_period, 0.5f, 12.0f);
    // 自适应只学「武器本身的后坐力」, 不把用户强度算进去:
    // 否则 pattern_scale 会把 strength 的调整抵消掉, 滑条看起来没效果。
    const float expected = window_shots *
                           AimCategoryBaseKick(weapon.category) *
                           weapon.recoil_scale * pattern_scale;
    const float required = -accum_pitch_cmd / cfg.recoil_strength;
    if (expected > 0.05f && required > 0.05f) {
      const float ratio = Clampf(required / expected, 0.3f, 3.0f);
      pattern_scale = Clampf(pattern_scale + 0.05f * (ratio - pattern_scale),
                             0.4f, 2.5f);
      ++learn_samples;
    }
    accum_pitch_cmd = 0.0f;
    adapt_timer = 0.0f;
  }

  if (shot_index <= 0) {
    comp_pitch *= expf(-dt / 0.22f);
    comp_yaw *= expf(-dt / 0.22f);
    if (fabsf(comp_pitch) < 1.0e-3f)
      comp_pitch = 0.0f;
    if (fabsf(comp_yaw) < 1.0e-3f)
      comp_yaw = 0.0f;
    was_firing = firing;
    prev_ammo = ammo;
    return;
  }

  // 逐发叠加: 第 i 发在 last_shot 之前的 (shot_index - i) 个射击周期发生。
  float pitch_sum = 0.0f;
  float yaw_sum = 0.0f;
  for (int i = 1; i <= shot_index; ++i) {
    const double age = now - last_shot_s + (double)(shot_index - i) * shot_period;
    if (age < 0.0)
      continue;
    const float decay = expf(-(float)age / 0.55f);
    float p = 0.0f;
    float y = 0.0f;
    PatternKick(weapon, i, pattern_scale, p, y);
    // 第一发在 35ms 内逐渐施加, 而不是瞬间跳变。
    const float ramp = Clampf((float)age / 0.02f, 0.0f, 1.0f);
    pitch_sum += p * decay * ramp;
    yaw_sum += y * decay * ramp;
  }
  comp_pitch = pitch_sum * cfg.recoil_strength;
  comp_yaw = yaw_sum * cfg.recoil_strength;

  was_firing = firing;
  prev_ammo = ammo;
}

// ---------------------------------------------------------------------------
// 引擎
// ---------------------------------------------------------------------------
Engine::Engine() {
  for (int i = 0; i < 3; ++i)
    humanizer_.phase[i] = (float)i * 2.1f;
  humanizer_.rng = Rng(0x51ED270Bu);
  SetConfig(cfg_);
  Reset();
}

void Engine::Reset() {
  tracks_.clear();
  vis_cache_.clear();
  humanizer_.Disengage();
  servo_.Reset();
  recoil_.Reset();
  last_tick_s_ = 0.0;
  last_generation_ = 0;
  cam_prev_valid_ = false;
  desired_prev_valid_ = false;
  locked_id_ = 0;
  lock_since_s_ = 0.0;
  last_target_seen_s_ = 0.0;
  last_aim_yaw_ = 0.0f;
  last_aim_pitch_ = 0.0f;
  recoil_prev_pitch_ = 0.0f;
  recoil_prev_yaw_ = 0.0f;
  calib_active_ = false;
  calib_pending_ = false;
  calib_phase_ = 0;
  calib_attempts_ = 0;
  response_ = 1.0f;
  response_samples_ = 0;
  last_ = Output();
}

void Engine::SetConfig(const Config &cfg) {
  cfg_ = cfg;
  if (cfg_.aim_speed_dps < 20.0f)
    cfg_.aim_speed_dps = 20.0f;
  if (cfg_.fov_radius_px < 0.0f)
    cfg_.fov_radius_px = 0.0f;
  if (cfg_.prediction_scale < 0.0f)
    cfg_.prediction_scale = 0.0f;
  if (cfg_.humanize_strength < 0.0f)
    cfg_.humanize_strength = 0.0f;
  if (cfg_.humanize_strength > 100.0f)
    cfg_.humanize_strength = 100.0f;
  if (cfg_.recoil_strength < 0.0f)
    cfg_.recoil_strength = 0.0f;
  if (cfg_.recoil_strength > 1.5f)
    cfg_.recoil_strength = 1.5f;

  gain_multiplier_ = Clampf(cfg_.gyro_gain_multiplier, 0.3f, 3.0f);
  if (gyro_calibrated_) {
    if (!have_base_map_) {
      base_map_[0][0] = map_[0][0];
      base_map_[0][1] = map_[0][1];
      base_map_[1][0] = map_[1][0];
      base_map_[1][1] = map_[1][1];
      Invert2x2(base_map_, base_inv_);
      have_base_map_ = true;
    }
    // 校准后的映射先复制, 再按 X/Y 反向翻转物理轴 (翻转矩阵的列), 最后重算逆.
    float m[2][2] = {{base_map_[0][0], base_map_[0][1]},
                     {base_map_[1][0], base_map_[1][1]}};
    if (cfg_.gyro_invert_x >= 0.5f) {
      m[0][0] = -m[0][0];
      m[1][0] = -m[1][0];
    }
    if (cfg_.gyro_invert_y >= 0.5f) {
      m[0][1] = -m[0][1];
      m[1][1] = -m[1][1];
    }
    map_[0][0] = m[0][0];
    map_[0][1] = m[0][1];
    map_[1][0] = m[1][0];
    map_[1][1] = m[1][1];
    if (!Invert2x2(map_, map_inv_))
      have_base_map_ = false;
  } else {
    have_base_map_ = false;
    const float g = std::max(1.0f, cfg_.gyro_gain_dps_per_unit);
    const float sx = cfg_.gyro_invert_x >= 0.5f ? -1.0f : 1.0f;
    const float sy = cfg_.gyro_invert_y >= 0.5f ? -1.0f : 1.0f;
    map_[0][0] = g * sx;
    map_[0][1] = 0.0f;
    map_[1][0] = 0.0f;
    map_[1][1] = g * sy;
    if (!Invert2x2(map_, map_inv_)) {
      map_[0][0] = g;
      map_[1][1] = g;
      map_inv_[0][0] = 1.0f / g;
      map_inv_[1][1] = 1.0f / g;
      map_inv_[0][1] = 0.0f;
      map_inv_[1][0] = 0.0f;
    }
  }
}

void Engine::SetGyroMapping(float m00, float m01, float m10, float m11) {
  // 直接给定的映射就是最终映射: 清掉会再次翻转它的开关, 否则后续 SetConfig
  // 会把测试/外部注入的映射再翻一次。
  cfg_.gyro_invert_x = 0.0f;
  cfg_.gyro_invert_y = 0.0f;
  cfg_.gyro_gain_multiplier = 1.0f;
  gain_multiplier_ = 1.0f;
  base_map_[0][0] = m00;
  base_map_[0][1] = m01;
  base_map_[1][0] = m10;
  base_map_[1][1] = m11;
  Invert2x2(base_map_, base_inv_);
  have_base_map_ = true;
  map_[0][0] = m00;
  map_[0][1] = m01;
  map_[1][0] = m10;
  map_[1][1] = m11;
  if (!Invert2x2(map_, map_inv_)) {
    map_[0][0] = 57.2958f;
    map_[1][1] = -57.2958f;
    Invert2x2(map_, map_inv_);
  }
  gyro_calibrated_ = true;
  std::snprintf(calib_state_, sizeof(calib_state_), "calibrated(test)");
}

float Engine::GainEstimate() const {
  const float cx = sqrtf(map_[0][0] * map_[0][0] + map_[1][0] * map_[1][0]);
  const float cy = sqrtf(map_[0][1] * map_[0][1] + map_[1][1] * map_[1][1]);
  return fabsf(cx) > fabsf(cy) ? cx : cy;
}

void Engine::RequestCalibration(double now_s) {
  calib_pending_ = true;
  calib_retry_at_ = now_s;
  calib_attempts_ = 0;
  std::snprintf(calib_state_, sizeof(calib_state_), "pending");
}

bool Engine::LockedAimPoint(Vec3 &out) const {
  if (!last_.engage)
    return false;
  out = last_.aim_point;
  return true;
}

const Track *Engine::FindTrack(uint64_t id) const {
  const auto it = tracks_.find(id);
  return it == tracks_.end() ? nullptr : &it->second;
}

bool Engine::UpdateTracks(const World &world) {
  if (world.targets.empty()) {
    if (world.generation != last_generation_)
      last_generation_ = world.generation;
    return false;
  }
  if (world.generation == last_generation_)
    return false;
  last_generation_ = world.generation;

  const double sample_time =
      world.snapshot_s > 1.0 ? world.snapshot_s : world.now_s;
  // 目标位置观测噪声: 骨骼/胶囊中心有几十厘米的抖动, 不能当成真值。
  constexpr float kPosSigma = 22.0f;   // cm
  constexpr float kVelSigma = 95.0f;   // cm/s
  for (const Target &target : world.targets) {
    if (target.dead || !target.enemy)
      continue;
    if (target.dist_m > std::max(cfg_.ads_distance_m * 1.6f, 60.0f))
      continue;
    Track &track = tracks_[target.id];
    track.id = target.id;
    if (!track.init) {
      track.Init(target.center, target.velocity, target.velocity_valid,
                 sample_time, kPosSigma, kVelSigma);
    } else {
      track.Update(target.center, target.velocity, target.velocity_valid,
                   sample_time, kPosSigma, kVelSigma);
    }
    track.last_seen = world.now_s;
  }
  return true;
}

void Engine::PruneTracks(const World &world) {
  for (auto it = tracks_.begin(); it != tracks_.end();) {
    if (world.now_s - it->second.last_seen > 1.2)
      it = tracks_.erase(it);
    else
      ++it;
  }
  for (auto it = vis_cache_.begin(); it != vis_cache_.end();) {
    if (world.now_s - it->second.t > 2.0)
      it = vis_cache_.erase(it);
    else
      ++it;
  }
}

float Engine::FovAngleDeg(const World &world) const {
  const float w = std::max(64.0f, world.screen_w);
  const float fov = Clampf(world.fov_deg, 5.0f, 170.0f);
  const float focal = (w * 0.5f) / tanf(fov * 0.5f * kDegToRad);
  const float r = std::max(1.0f, cfg_.fov_radius_px);
  return atanf(r / std::max(1.0f, focal)) * kRadToDeg;
}

bool Engine::DistanceAllowed(const World &world, float dist_m) const {
  if (dist_m > cfg_.ads_distance_m)
    return false;
  if (dist_m > cfg_.hipfire_distance_m && cfg_.require_scope_beyond_hipfire &&
      !world.scoped)
    return false;
  return true;
}

bool Engine::TargetAllowed(const World &world, const Target &target) const {
  (void)world;
  if (target.dead || !target.enemy)
    return false;
  if (cfg_.ignore_ai && target.ai)
    return false;
  if (cfg_.ignore_downed && target.downed)
    return false;
  if (!DistanceAllowed(world, target.dist_m))
    return false;
  return true;
}

bool Engine::CheckVisible(const World &world, uint64_t id, AimPart part,
                          const Vec3 &aim_point) {
  // 只有「掩体判断」需要遮挡射线; 「瞄准射线」负责的是弹道命中校验与绘制。
  if (!cfg_.cover_check)
    return true;
  if (!world.geometry_available || !occluder_)
    return true;

  const int slot = part == AimPart::Head ? 0 : (part == AimPart::Chest ? 1 : 2);
  VisCache &cache = vis_cache_[id];
  const double now = world.now_s;
  if (cache.t > -1.0e8 && now - cache.t < 0.07 && cache.vis[slot] != Vis::Unknown)
    return cache.vis[slot] == Vis::Clear;

  // 终点向相机方向回拉 35cm: 目标自己的动态碰撞体也会被 Embree 命中,
  // 不回拉会把「目标身体」当成掩体, 所有目标都变成不可见。
  Vec3 to = aim_point;
  const Vec3 delta = to - world.cam_pos;
  const float len = Length(delta);
  if (len > 50.0f)
    to = to - delta * (35.0f / len);

  // 起点从相机往前挪 30cm: 相机在本地角色头部里面, 如果场景里包含本地
  // 角色的碰撞体, 从相机原点出发的射线会先命中自己, 所有目标都会被判成
  // 「被掩体挡住」。前移跳过自己的头/枪口, 近处墙体仍在 30cm 之外。
  Vec3 from = world.cam_pos;
  if (len > 1.0f)
    from = from + delta * (30.0f / len);

  const int result = occluder_(from, to);
  if (result < 0) {
    // 几何场景还没建好 / 查询失败: 不因为「不知道」而放弃瞄准。
    return true;
  }
  if (cache.t < -1.0e8 || now - cache.t > 0.07) {
    for (int i = 0; i < 3; ++i)
      cache.vis[i] = Vis::Unknown;
    cache.t = now;
  }
  cache.vis[slot] = result != 0 ? Vis::Blocked : Vis::Clear;
  return cache.vis[slot] == Vis::Clear;
}

bool Engine::BuildCandidate(const World &world, const Target &target,
                            AimPart part, Candidate &out,
                            RejectReason *reason) {
  if (reason)
    *reason = RejectReason::None;
  if (!TargetAllowed(world, target))
    return false;
  const Track *track = FindTrack(target.id);
  if (track == nullptr || !track->init) {
    if (reason)
      *reason = RejectReason::NoTrack;
    return false;
  }

  int bone_index = kBoneChest;
  switch (part) {
  case AimPart::Head: bone_index = kBoneHead; break;
  case AimPart::Chest: bone_index = kBoneChest; break;
  case AimPart::Pelvis: bone_index = kBonePelvis; break;
  default: bone_index = kBoneChest; break;
  }
  if ((target.bone_mask & (1u << bone_index)) == 0) {
    if (reason)
      *reason = RejectReason::NoBone;
    return false;
  }

  const float speed_cms =
      std::max(30.0f, world.weapon.muzzle_speed_mps * 100.0f);
  const float latency = std::max(0.0f, cfg_.latency_ms) * 0.001f;
  const Vec3 cam = world.cam_pos;
  const Vec3 center_now = track->PositionAt(world.now_s);
  const Vec3 body_offset = target.bone[bone_index] - target.center;

  float tof = 0.0f;
  Vec3 predicted;
  Vec3 aim;
  for (int i = 0; i < 4; ++i) {
    const Vec3 center_future =
        track->PositionAt(world.now_s + latency + tof);
    const Vec3 lead = center_future - center_now;
    predicted = center_now + lead * cfg_.prediction_scale;
    aim = predicted + body_offset;
    const float dist = Length(aim - cam);
    tof = dist / speed_cms;
  }

  const Vec3 delta = aim - cam;
  const float horiz = Length2D(delta);
  if (horiz < 1.0f)
    return false;
  float yaw = atan2f(delta.y, delta.x) * kRadToDeg;
  // 重力下坠: 弹丸按抛物线飞行, 瞄点要抬高 0.5*g*t^2。
  const float drop = 0.5f * kGravity * cfg_.gravity_scale * tof * tof;
  float pitch = atan2f(delta.z + drop, horiz) * kRadToDeg;

  out.target = &target;
  out.track = const_cast<Track *>(track);
  out.part = part;
  out.aim_point = aim;
  out.predicted = predicted;
  out.predicted_center = predicted;
  out.aim_dir = Normalize(DirectionFromAngles(yaw, pitch));
  out.tof = tof;
  out.yaw = yaw;
  out.pitch = pitch;
  out.dist_m = Length(delta) * 0.01f;
  out.id = target.id;

  const Vec3 forward = DirectionFromAngles(world.cam_yaw, world.cam_pitch);
  out.angle_deg = AngleBetweenDeg(forward, delta);
  out.fov_angle_deg = FovAngleDeg(world);
  if (out.angle_deg > out.fov_angle_deg) {
    if (reason)
      *reason = RejectReason::OutsideFov;
    return false;
  }

  // 目标角直径 (度): 用于 Fitts 时长和评分。
  const float width_cm =
      part == AimPart::Head ? cfg_.head_width_cm : cfg_.torso_width_cm;
  out.width_deg = atan2f(width_cm, std::max(50.0f, Length(delta))) * kRadToDeg;

  // 射线命中校验: 从相机到瞄点的射线必须真的穿过目标碰撞体。
  float hit_t = 0.0f;
  int hit_bone = -1;
  const Vec3 dir = Normalize(aim - cam);
  // 用「预测后的碰撞体」做射线校验: 快目标在当前帧的真实位置已经和快照不同,
  // 拿快照骨骼校验会把正确的预判判成擦边。
  Target predicted_target = target;
  const Vec3 lead_shift = predicted - target.center;
  for (int i = 0; i < kBoneCount; ++i)
    predicted_target.bone[i] = target.bone[i] + lead_shift;
  out.ray_ok = RayHitsTarget(cam, dir, predicted_target, Length(delta) + 60.0f,
                             hit_t, hit_bone);
  if (!out.ray_ok && cfg_.aim_ray) {
    if (reason)
      *reason = RejectReason::RayMiss;
    return false;
  }
  if (out.ray_ok) {
    // 用命中面稍微修正瞄点 (射线自瞄): 保证弹道从相机出发先碰到身体。
    const Vec3 surface = cam + dir * std::max(1.0f, hit_t);
    // 表面点与骨骼点差距过大 (例如擦边) 时仍以骨骼为准, 避免打到空气。
    if (Length(surface - aim) < 90.0f)
      out.aim_point = surface;
  }

  out.visible = CheckVisible(world, target.id, part, aim);
  out.occluded = !out.visible;
  if (!out.visible && cfg_.cover_check) {
    if (reason)
      *reason = RejectReason::Occluded;
    return false;
  }
  return true;
}

void Engine::ScoreCandidates(const World &world, std::vector<Candidate> &list) {
  const float max_dist = std::max(1.0f, cfg_.ads_distance_m);
  for (Candidate &c : list) {
    const float angle_score =
        Clampf(1.0f - c.angle_deg / std::max(0.5f, c.fov_angle_deg), 0.0f, 1.0f);
    const float dist_score = Clampf(1.0f - c.dist_m / max_dist, 0.0f, 1.0f);
    float hp_score = 0.5f;
    if (c.target->hp_valid)
      hp_score = Clampf(1.0f - c.target->hp / 100.0f, 0.0f, 1.0f);
    const float vis_score = c.visible ? 1.0f : 0.25f;
    const float threat = c.target->firing ? 1.0f : 0.0f;
    float score = 0.46f * angle_score + 0.18f * dist_score +
                  0.12f * hp_score + 0.12f * vis_score + 0.06f * threat +
                  0.06f * (c.part == AimPart::Head ? 1.0f : 0.0f);
    // 已经锁定的目标加粘滞分: 避免两个目标分数接近时来回切换。
    if (locked_id_ != 0 && c.id == locked_id_)
      score += 0.14f;
    c.score = score;
  }
  (void)world;
}

void Engine::CommandToGyro(const World &world, float yaw_dps, float pitch_dps,
                           Output &out) const {
  (void)world;
  float ux = map_inv_[0][0] * yaw_dps + map_inv_[0][1] * pitch_dps;
  float uy = map_inv_[1][0] * yaw_dps + map_inv_[1][1] * pitch_dps;
  if (map_scale_ > 0.05f) {
    ux /= map_scale_;
    uy /= map_scale_;
  }
  ux *= gain_multiplier_;
  uy *= gain_multiplier_;
  out.gyro_x = Clampf(ux, -1.48f, 1.48f);
  out.gyro_y = Clampf(uy, -1.48f, 1.48f);
  out.gyro_active = fabsf(out.gyro_x) > 1.0e-4f || fabsf(out.gyro_y) > 1.0e-4f;
}

void Engine::TickCalibration(const World &world, Output &out) {
  // 8 个相位: 4 个探测脉冲 + 每个脉冲后 70ms 的静止尾巴。尾巴让游戏侧的
  // 传感器平滑/一阶滞后把剩余转动走完, 这样测到的是整段位移而不是被截断的
  // 一部分; 少了尾巴, 校准增益会系统性偏低 30%~50%。
  static const float kPhaseCmd[4][2] = {
      {0.30f, 0.0f}, {-0.30f, 0.0f}, {0.0f, 0.30f}, {0.0f, -0.30f}};
  constexpr double kCmdSeconds = 0.08;
  constexpr double kRestSeconds = 0.08;
  constexpr int kPhaseCount = 8;

  out.calibrating = true;
  out.state = "calibrating";
  out.engage = false;
  out.gyro_probe = true;

  if (!calib_active_) {
    calib_active_ = true;
    calib_phase_ = 0;
    calib_phase_t0_ = world.now_s;
    calib_start_ = Vec2(world.cam_yaw, world.cam_pitch);
    for (int i = 0; i < 4; ++i)
      calib_delta_[i][0] = calib_delta_[i][1] = 0.0f;
    std::snprintf(calib_state_, sizeof(calib_state_), "probing x");
  }

  const double phase_seconds =
      (calib_phase_ % 2 == 0) ? kCmdSeconds : kRestSeconds;
  if (calib_phase_ < kPhaseCount &&
      world.now_s - calib_phase_t0_ >= phase_seconds) {
    if (calib_phase_ % 2 == 1) {
      const int index = calib_phase_ / 2;
      calib_delta_[index][0] = Wrap180(world.cam_yaw - calib_start_.x);
      calib_delta_[index][1] = world.cam_pitch - calib_start_.y;
      // 单相位移超过 45° 说明灵敏度极高/玩家自己在转, 立即中止, 不要把
      // 视角继续甩下去。
      if (fabsf(calib_delta_[index][0]) > 45.0f ||
          fabsf(calib_delta_[index][1]) > 45.0f) {
        calib_active_ = false;
        calib_pending_ = false;
        ++calib_attempts_;
        calib_retry_at_ = world.now_s + 3.0;
        std::snprintf(calib_state_, sizeof(calib_state_), "%s",
                      gyro_calibrated_
                          ? "aborted, previous mapping kept"
                          : "calibration aborted (too fast / manual move)");
        out.calibrating = false;
        out.gyro_active = false;
        out.gyro_x = out.gyro_y = 0.0f;
        out.state = "calib-failed";
        return;
      }
    }
    ++calib_phase_;
    calib_phase_t0_ = world.now_s;
    if (calib_phase_ < kPhaseCount) {
      if (calib_phase_ % 2 == 0) {
        calib_start_ = Vec2(world.cam_yaw, world.cam_pitch);
        switch (calib_phase_ / 2) {
        case 0: std::snprintf(calib_state_, sizeof(calib_state_), "probing +x"); break;
        case 1: std::snprintf(calib_state_, sizeof(calib_state_), "probing -x"); break;
        case 2: std::snprintf(calib_state_, sizeof(calib_state_), "probing +y"); break;
        default: std::snprintf(calib_state_, sizeof(calib_state_), "probing -y"); break;
        }
      }
    }
  }

  if (calib_phase_ < kPhaseCount) {
    if (calib_phase_ % 2 == 0) {
      const int index = calib_phase_ / 2;
      calib_cmd_x_ = kPhaseCmd[index][0];
      calib_cmd_y_ = kPhaseCmd[index][1];
    } else {
      calib_cmd_x_ = 0.0f;
      calib_cmd_y_ = 0.0f;
    }
    out.gyro_x = calib_cmd_x_;
    out.gyro_y = calib_cmd_y_;
    out.gyro_active = true;
    return;
  }

  // 8 相位完成, 解 2x2 映射矩阵: view_dps = M * units。
  const float amp = 0.30f;
  const float denom = 2.0f * amp * (float)kCmdSeconds;
  const float col_x_yaw = (calib_delta_[0][0] - calib_delta_[1][0]) / denom;
  const float col_x_pitch = (calib_delta_[0][1] - calib_delta_[1][1]) / denom;
  const float col_y_yaw = (calib_delta_[2][0] - calib_delta_[3][0]) / denom;
  const float col_y_pitch = (calib_delta_[2][1] - calib_delta_[3][1]) / denom;

  const float norm_x = sqrtf(col_x_yaw * col_x_yaw + col_x_pitch * col_x_pitch);
  const float norm_y = sqrtf(col_y_yaw * col_y_yaw + col_y_pitch * col_y_pitch);

  float candidate[2][2] = {{col_x_yaw, col_y_yaw}, {col_x_pitch, col_y_pitch}};
  float inv[2][2];
  const float det = candidate[0][0] * candidate[1][1] -
                    candidate[0][1] * candidate[1][0];
  const float det_ratio =
      (norm_x > 1.0e-3f && norm_y > 1.0e-3f)
          ? fabsf(det) / (norm_x * norm_y)
          : 0.0f;
  // det_ratio 太小 = 两个轴几乎在做同一件事 (轴映射错误/校准被手部移动污染),
  // 这时逆矩阵会把指令放大到不可控, 宁可不采信。
  const bool sane = std::isfinite(norm_x) && std::isfinite(norm_y) &&
                    norm_x > 3.0f && norm_x < 2500.0f && norm_y > 3.0f &&
                    norm_y < 2500.0f && det_ratio > 0.25f &&
                    Invert2x2(candidate, inv);

  // 正反两相必须大致对称, 否则是玩家自己在动视角, 这次校准作废。
  const float symmetry_x =
      Length(Vec3(calib_delta_[0][0] + calib_delta_[1][0],
                  calib_delta_[0][1] + calib_delta_[1][1], 0.0f));
  const float magnitude_x =
      Length(Vec3(calib_delta_[0][0] - calib_delta_[1][0],
                  calib_delta_[0][1] - calib_delta_[1][1], 0.0f));
  const float symmetry_y =
      Length(Vec3(calib_delta_[2][0] + calib_delta_[3][0],
                  calib_delta_[2][1] + calib_delta_[3][1], 0.0f));
  const float magnitude_y =
      Length(Vec3(calib_delta_[2][0] - calib_delta_[3][0],
                  calib_delta_[2][1] - calib_delta_[3][1], 0.0f));
  const bool symmetric = symmetry_x < magnitude_x * 0.45f + 0.8f &&
                         symmetry_y < magnitude_y * 0.45f + 0.8f;

  if (sane && symmetric) {
    map_[0][0] = candidate[0][0];
    map_[0][1] = candidate[0][1];
    map_[1][0] = candidate[1][0];
    map_[1][1] = candidate[1][1];
    Invert2x2(map_, map_inv_);
    gyro_calibrated_ = true;
    base_map_[0][0] = map_[0][0];
    base_map_[0][1] = map_[0][1];
    base_map_[1][0] = map_[1][0];
    base_map_[1][1] = map_[1][1];
    Invert2x2(base_map_, base_inv_);
    have_base_map_ = true;
    map_scale_ = 1.0f;
    calib_active_ = false;
    calib_pending_ = false;
    servo_.Reset();
    std::snprintf(calib_state_, sizeof(calib_state_), "calibrated x%.0f y%.0f",
                  norm_x, norm_y);
    out.calibrating = false;
    out.calibrated = true;
    out.gyro_active = false;
    out.gyro_x = 0.0f;
    out.gyro_y = 0.0f;
    out.state = "calibrated";
    return;
  }

  calib_active_ = false;
  calib_pending_ = false;
  ++calib_attempts_;
  calib_retry_at_ = world.now_s + 3.0;
  map_scale_ = 1.0f;
  std::snprintf(calib_state_, sizeof(calib_state_), "%s",
                gyro_calibrated_ ? "failed, previous mapping kept"
                                 : "calibration failed (gyro off?)");
  out.calibrating = false;
  out.calibrated = false;
  out.gyro_active = false;
  out.gyro_x = 0.0f;
  out.gyro_y = 0.0f;
  out.state = "calib-failed";
}

Output Engine::Tick(const World &world) {
  Output out;
  out.calibrated = gyro_calibrated_;
  out.gain_dps_per_unit = GainEstimate();
  out.fov_angle_deg = FovAngleDeg(world);

  float dt = 0.008f;
  if (last_tick_s_ > 0.0)
    dt = (float)Clampf((float)(world.now_s - last_tick_s_), 0.001f, 0.05f);
  last_tick_s_ = world.now_s;
  const bool recoil_active = world.recoil_active || world.firing;

  // 相机角速度 (deg/s), 低通后给 D 项。
  if (cam_prev_valid_ && dt > 0.0f) {
    const float ry = Wrap180(world.cam_yaw - cam_prev_yaw_) / dt;
    const float rp = (world.cam_pitch - cam_prev_pitch_) / dt;
    if (std::isfinite(ry) && fabsf(ry) < 1500.0f)
      servo_.cam_rate_yaw += (ry - servo_.cam_rate_yaw) * 0.4f;
    if (std::isfinite(rp) && fabsf(rp) < 1500.0f)
      servo_.cam_rate_pitch += (rp - servo_.cam_rate_pitch) * 0.4f;
  }
  cam_prev_yaw_ = world.cam_yaw;
  cam_prev_pitch_ = world.cam_pitch;
  cam_prev_valid_ = true;

  if (!cfg_.master) {
    Reset();
    last_ = out;
    return out;
  }

  if (!gyro_calibrated_ && cfg_.auto_calibrate && !calib_active_ &&
      !calib_pending_ && world.now_s >= calib_retry_at_ &&
      calib_attempts_ < 3) {
    calib_pending_ = true;
  }

  if (calib_pending_ || calib_active_) {
    TickCalibration(world, out);
    last_ = out;
    return out;
  }

  UpdateTracks(world);
  PruneTracks(world);

  // ---- 选目标 ----
  candidates_.clear();
  out.targets_total = 0;
  out.nearest_dist_m = 0.0f;
  out.nearest_angle_deg = 0.0f;
  bool have_nearest = false;
  const Vec3 cam_forward =
      DirectionFromAngles(world.cam_yaw, world.cam_pitch);
  const AimPart configured = cfg_.part;
  for (const Target &target : world.targets) {
    if (target.dead || !target.enemy)
      continue;
    ++out.targets_total;

    // 最近目标/角度: 菜单用它告诉玩家「圈外」还是「没人」。
    const Vec3 delta_center = target.center - world.cam_pos;
    const float dist_m = Length(delta_center) * 0.01f;
    if (!have_nearest || dist_m < out.nearest_dist_m) {
      have_nearest = true;
      out.nearest_dist_m = dist_m;
      out.nearest_angle_deg =
          LengthSq(delta_center) > 1.0f
              ? AngleBetweenDeg(cam_forward, delta_center)
              : 0.0f;
    }

    if (cfg_.ignore_ai && target.ai) {
      ++out.reject_ai;
      continue;
    }
    if (cfg_.ignore_downed && target.downed) {
      ++out.reject_downed;
      continue;
    }
    if (!DistanceAllowed(world, dist_m)) {
      ++out.reject_distance;
      continue;
    }

    AimPart order[3];
    int order_count = 0;
    if (configured == AimPart::Smart) {
      const bool hipfire_body =
          cfg_.hipfire_body_aim && !world.scoped &&
          target.dist_m <= cfg_.hipfire_distance_m;
      if (hipfire_body) {
        order[order_count++] = AimPart::Chest;
        order[order_count++] = AimPart::Pelvis;
        order[order_count++] = AimPart::Head;
      } else {
        order[order_count++] = AimPart::Head;
        order[order_count++] = AimPart::Chest;
        order[order_count++] = AimPart::Pelvis;
      }
    } else {
      order[order_count++] = configured;
    }

    // 部位按优先级取第一个通过校验的: 头没被挡才不会退到胸。
    bool built = false;
    RejectReason first_reason = RejectReason::None;
    for (int i = 0; i < order_count; ++i) {
      RejectReason why = RejectReason::None;
      Candidate candidate;
      if (!BuildCandidate(world, target, order[i], candidate, &why)) {
        if (first_reason == RejectReason::None)
          first_reason = why;
        continue;
      }
      candidates_.push_back(candidate);
      built = true;
      break;
    }
    if (!built) {
      switch (first_reason) {
      case RejectReason::OutsideFov: ++out.reject_fov; break;
      case RejectReason::NoBone: ++out.reject_bone; break;
      case RejectReason::RayMiss: ++out.reject_ray; break;
      case RejectReason::Occluded: ++out.reject_cover; break;
      default: break;
      }
    }
  }

  out.candidates = (int)candidates_.size();

  // 选「离准星最近」的目标 (angle_deg 是相机前向与瞄点的夹角)。
  // 只保留很小的粘滞: 当前目标仍在最近目标 0.35° 以内就不切换, 防止两个
  // 目标角度接近时每帧来回跳。
  Candidate *target = nullptr;
  if (!candidates_.empty()) {
    Candidate *nearest = nullptr;
    Candidate *locked = nullptr;
    float best_angle = 1.0e9f;
    for (Candidate &c : candidates_) {
      if (c.id == locked_id_)
        locked = &c;
      if (c.angle_deg < best_angle) {
        best_angle = c.angle_deg;
        nearest = &c;
      }
    }
    target = nearest;
    if (locked != nullptr && nearest != nullptr &&
        locked->angle_deg <= best_angle + 0.35f)
      target = locked;
  }

  if (!world.trigger_ok) {
    out.trigger_blocked = !candidates_.empty();
    target = nullptr;
  }

  // ---- 追瞄 ----
  float cmd_yaw = 0.0f;
  float cmd_pitch = 0.0f;

  if (target != nullptr) {
    out.engage = true;
    out.target_id = target->id;
    out.part = target->part;
    out.aim_point = target->aim_point;
    out.predicted_point = target->predicted;
    out.aim_yaw = target->yaw;
    out.aim_pitch = target->pitch;
    out.tof_s = target->tof;
    out.dist_m = target->dist_m;
    out.target_width_deg = target->width_deg;
    out.occluded = target->occluded;
    out.cover_checked =
        cfg_.cover_check && world.geometry_available && occluder_ != nullptr;
    last_target_seen_s_ = world.now_s;
    last_aim_yaw_ = target->yaw;
    last_aim_pitch_ = target->pitch;

    // 换目标: 重新启动人类运动模型 (带反应延迟)。
    if (target->id != locked_id_) {
      const float err =
          sqrtf(Wrap180(target->yaw - world.cam_yaw) *
                    Wrap180(target->yaw - world.cam_yaw) +
                (target->pitch - world.cam_pitch) *
                    (target->pitch - world.cam_pitch));
      humanizer_.Engage(target->id, Vec2(world.cam_yaw, world.cam_pitch),
                        world.now_s, cfg_, err, target->width_deg);
      humanizer_.phase[0] = humanizer_.rng.Range(0.0f, 2.0f * kPi);
      humanizer_.phase[1] = humanizer_.rng.Range(0.0f, 2.0f * kPi);
      humanizer_.phase[2] = humanizer_.rng.Range(0.0f, 2.0f * kPi);
      locked_id_ = target->id;
      lock_since_s_ = world.now_s;
    }

    const Vec2 desired(target->yaw, target->pitch);
    Vec2 desired_rate;
    if (desired_prev_valid_ && dt > 0.0f) {
      desired_rate.x = Wrap180(desired.x - desired_prev_yaw_) / dt;
      desired_rate.y = (desired.y - desired_prev_pitch_) / dt;
    }
    desired_prev_yaw_ = desired.x;
    desired_prev_pitch_ = desired.y;
    desired_prev_valid_ = true;

    Vec2 setpoint = humanizer_.Step(world.now_s, dt, desired, desired_rate, cfg_);
    if (!cfg_.humanize) {
      // 关闭伪人手: 直接追瞄, 但仍保留预判/弹道。
      setpoint = desired;
    }

    // 后坐力补偿: 把设定点压低, 抵消枪口上跳。
    const bool recoil_active = world.recoil_active || world.firing;
  recoil_.Step(world.now_s, dt, recoil_active, world.ammo, world.weapon, true,
                 cfg_, 0.0f, 0.0f);
    setpoint.y -= recoil_.comp_pitch;
    setpoint.x -= recoil_.comp_yaw;
    out.recoil_pitch = -recoil_.comp_pitch;
    out.recoil_yaw = -recoil_.comp_yaw;

    // 后坐力是「角速度扰动」, 只降低设定点会让 P 项追得很吃力; 把补偿量的
    // 导数直接做速度前馈, 开火瞬间就能给出反向角速度。
    const float recoil_rate_pitch =
        Clampf((recoil_.comp_pitch - recoil_prev_pitch_) / dt, -400.0f, 400.0f);
    const float recoil_rate_yaw =
        Clampf((recoil_.comp_yaw - recoil_prev_yaw_) / dt, -400.0f, 400.0f);
    recoil_prev_pitch_ = recoil_.comp_pitch;
    recoil_prev_yaw_ = recoil_.comp_yaw;

    out.setpoint_yaw = setpoint.x;
    out.setpoint_pitch = setpoint.y;
    out.err_yaw = Wrap180(setpoint.x - world.cam_yaw);
    out.err_pitch = setpoint.y - world.cam_pitch;

    // 驱动注入值被限幅在 ±1.5, 增益 45 dps/unit 时物理上限只有 ~66 dps。
    // 控制器的最大角速度必须按物理上限压住, 否则积分器会对着饱和的输出
    // 一直累积, 解饱和时猛冲。
    const float physical_cap = std::max(20.0f, GainEstimate() * 1.45f);
    Config servo_cfg = cfg_;
    servo_cfg.aim_speed_dps =
        std::min(cfg_.aim_speed_dps, physical_cap);
    // 腰射时枪口本身有散布: 把死区放宽到散布锥的一小部分, 避免准星在
    // 散布范围里来回抽搐 (视觉上很明显, 也不会提高命中率)。
    if (!world.scoped && target->dist_m <= cfg_.hipfire_distance_m) {
      const float spread_dz =
          std::min(world.weapon.hipfire_spread_deg * 0.2f, 0.2f);
      if (spread_dz > servo_cfg.deadzone_deg)
        servo_cfg.deadzone_deg = spread_dz;
    }
    servo_.Step(dt, out.err_yaw, out.err_pitch,
                desired_rate.x * cfg_.tracking_rate_mix,
                desired_rate.y * cfg_.tracking_rate_mix, servo_cfg);
    cmd_yaw = servo_.out_yaw;
    cmd_pitch = servo_.out_pitch;
    // 后坐力是冲量: 只靠 PID 追会把前两发打高。把补偿量的导数直接叠加到
    // 角速度指令上, 相当于在开火瞬间打一个反向冲量。
    cmd_yaw -= recoil_rate_yaw * 2.6f;
    cmd_pitch -= recoil_rate_pitch * 2.6f;
    out.state = (world.now_s < humanizer_.t_start) ? "reaction"
                : (fabsf(out.err_yaw) <= cfg_.deadzone_deg &&
                   fabsf(out.err_pitch) <= cfg_.deadzone_deg)
                    ? "settle"
                    : "track";
  } else {
    // 目标短暂丢失 (掩体/动态网格抖动/一帧漏读) 时不要立刻清锁定: 重新
    // 触发一次人类反应延迟会让准星"抽一下"。保持 220ms 的惯性追瞄。
    const bool hold = locked_id_ != 0 &&
                      world.now_s - last_target_seen_s_ < 0.22;
    if (hold) {
      const Vec2 desired(last_aim_yaw_, last_aim_pitch_);
      Vec2 setpoint =
          humanizer_.Step(world.now_s, dt, desired, Vec2(), cfg_);
      if (!cfg_.humanize)
        setpoint = desired;
      recoil_.Step(world.now_s, dt, recoil_active, world.ammo, world.weapon,
                   false, cfg_, servo_.out_yaw, servo_.out_pitch);
      setpoint.y -= recoil_.comp_pitch;
      setpoint.x -= recoil_.comp_yaw;
      out.recoil_pitch = -recoil_.comp_pitch;
      out.recoil_yaw = -recoil_.comp_yaw;
      out.setpoint_yaw = setpoint.x;
      out.setpoint_pitch = setpoint.y;
      out.err_yaw = Wrap180(setpoint.x - world.cam_yaw);
      out.err_pitch = setpoint.y - world.cam_pitch;
      const float rate_pitch = Clampf(
          (recoil_.comp_pitch - recoil_prev_pitch_) / dt, -400.0f, 400.0f);
      const float rate_yaw = Clampf(
          (recoil_.comp_yaw - recoil_prev_yaw_) / dt, -400.0f, 400.0f);
      recoil_prev_pitch_ = recoil_.comp_pitch;
      recoil_prev_yaw_ = recoil_.comp_yaw;
      Config servo_cfg = cfg_;
      servo_cfg.aim_speed_dps =
          std::min(cfg_.aim_speed_dps, std::max(20.0f, GainEstimate() * 1.4f));
      servo_.Step(dt, out.err_yaw, out.err_pitch, 0.0f, 0.0f, servo_cfg);
      cmd_yaw = servo_.out_yaw - rate_yaw * 2.6f;
      cmd_pitch = servo_.out_pitch - rate_pitch * 2.6f;
      out.state = "hold";
    } else {
      if (locked_id_ != 0) {
        locked_id_ = 0;
        desired_prev_valid_ = false;
        humanizer_.Disengage();
      }

      // 没有目标时的压枪: 以当前视角为基准, 持续抵消后坐力。
      recoil_.Step(world.now_s, dt, recoil_active, world.ammo, world.weapon,
                   false, cfg_, servo_.out_yaw, servo_.out_pitch);
      if (cfg_.recoil && recoil_active &&
          (recoil_.comp_pitch > 0.05f || fabsf(recoil_.comp_yaw) > 0.05f)) {
        out.engage = false;
        out.state = "recoil";
        out.recoil_pitch = -recoil_.comp_pitch;
        out.recoil_yaw = -recoil_.comp_yaw;
        out.setpoint_yaw = world.cam_yaw - recoil_.comp_yaw;
        out.setpoint_pitch = world.cam_pitch - recoil_.comp_pitch;
        out.err_yaw = Wrap180(out.setpoint_yaw - world.cam_yaw);
        out.err_pitch = out.setpoint_pitch - world.cam_pitch;
        const float rate_pitch = Clampf(
            (recoil_.comp_pitch - recoil_prev_pitch_) / dt, -400.0f, 400.0f);
        const float rate_yaw = Clampf(
            (recoil_.comp_yaw - recoil_prev_yaw_) / dt, -400.0f, 400.0f);
        recoil_prev_pitch_ = recoil_.comp_pitch;
        recoil_prev_yaw_ = recoil_.comp_yaw;
        Config servo_cfg = cfg_;
        servo_cfg.aim_speed_dps =
            std::min(cfg_.aim_speed_dps, std::max(20.0f, GainEstimate() * 1.4f));
        servo_.Step(dt, out.err_yaw, out.err_pitch, 0.0f, 0.0f, servo_cfg);
        cmd_yaw = servo_.out_yaw - rate_yaw * 2.6f;
        cmd_pitch = servo_.out_pitch - rate_pitch * 2.6f;
      } else if (!recoil_active) {
        servo_.Step(dt, 0.0f, 0.0f, 0.0f, 0.0f, cfg_);
        cmd_yaw = servo_.out_yaw;
        cmd_pitch = servo_.out_pitch;
        out.state = "idle";
      } else {
        out.state = "idle";
      }
    }
  }

  out.cmd_yaw_dps = cmd_yaw;
  out.cmd_pitch_dps = cmd_pitch;

  // 实测响应比: 期望视角角速度就是 cmd, 实测是 servo_.cam_rate_*。
  {
    const float cmd2 = cmd_yaw * cmd_yaw + cmd_pitch * cmd_pitch;
    if (out.engage && cmd2 > 225.0f) {
      const float observed =
          servo_.cam_rate_yaw * cmd_yaw + servo_.cam_rate_pitch * cmd_pitch;
      const float ratio = observed / cmd2;
      if (std::isfinite(ratio)) {
        if (ratio > 0.08f && ratio < 3.0f) {
          response_ += 0.02f * (ratio - response_);
          ++response_samples_;
        } else {
          // 0 附近 = 注入了但视角没动; 负值 = 映射符号反了。两种都往 0 拉,
          // 菜单会显示「注入无响应」。
          response_ += 0.03f * (ratio - response_);
          ++response_samples_;
        }
      }
    }
  }
  out.gyro_response = response_;
  out.gyro_samples = response_samples_;

  CommandToGyro(world, cmd_yaw, cmd_pitch, out);
  // 完全静止时不注入, 交还真实陀螺仪。
  if (fabsf(cmd_yaw) < 0.35f && fabsf(cmd_pitch) < 0.35f &&
      !out.engage && !recoil_active) {
    out.gyro_x = 0.0f;
    out.gyro_y = 0.0f;
    out.gyro_active = false;
  }
  out.calibrated = gyro_calibrated_;
  out.calibrating = false;
  out.gain_dps_per_unit = GainEstimate();
  last_ = out;
  return out;
}

}  // namespace aimcore
