#pragma once
// 三角洲行动 三张 ID 名称表的统一入口。
//
//   object_id_map.h        物资 11 位 ID -> 中文名 (1190 条)
//   dfm_handheld_names.h   手持武器 11 位 ID -> 名称 (1248 条, Relink kHandheldNames)
//   dfm_name_maps.h        旧 9 位武器代号 / 干员代号 / 人机类型 -> 名称 (ii 源表)
//
// 表格全部 inline, 头文件被多个 TU include 也只有一份实例。

#include <cstdint>
#include <string>

#include "dfm/object_id_map.h"
#include "dfm/dfm_name_maps.h"

namespace DFM {

// 物资 ID = 类别 7 位 * 10000 + 序号 4 位。PickupItemInfo 里 Category / Sequence
// 分开存, 拼回来才是 object_id_map 的键 (1508005 * 10000 + 166 = 15080050166)。
constexpr uint64_t MakeItemId(uint32_t category, uint32_t sequence) {
  return static_cast<uint64_t>(category) * 10000ULL +
         static_cast<uint64_t>(sequence);
}

// 表里的名字带手写空格 (\" 高性能燃油\"), 显示前统一裁剪。
inline std::string Trim(const std::string &text) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end && (text[begin] == ' ' || text[begin] == '\t')) ++begin;
  while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t')) --end;
  return text.substr(begin, end - begin);
}

inline const std::string *ItemName(uint64_t itemId) {
  const auto it = g_object_id_name_map.find(itemId);
  if (it == g_object_id_name_map.end()) return nullptr;
  static thread_local std::string cached;
  cached = Trim(it->second);
  return &cached;
}

inline bool IsKnownItem(uint64_t itemId) {
  return g_object_id_name_map.find(itemId) != g_object_id_name_map.end();
}

inline const std::string *WeaponName(int64_t weaponCode) {
  const std::string &name = dfm_names::getWeaponName(weaponCode);
  if (name == "未知武器") return nullptr;
  static thread_local std::string cached;
  cached = Trim(name);
  return &cached;
}

inline bool IsKnownHero(int32_t operatorCode) {
  return dfm_names::hasHeroName(operatorCode);
}

inline const std::string *HeroName(int32_t operatorCode) {
  if (!dfm_names::hasHeroName(operatorCode)) return nullptr;
  static thread_local std::string cached;
  cached = Trim(dfm_names::getHeroName(operatorCode));
  return &cached;
}

// 白狐表的外观 ID (88000000030 这类)。游戏里可能以 64 位字段存。
inline const std::string *HeroNameByAppearance(int64_t appearanceId) {
  const std::string *name = dfm_names::getHeroNameByAppearance(appearanceId);
  if (name == nullptr) return nullptr;
  static thread_local std::string cached;
  cached = Trim(*name);
  return &cached;
}

inline const std::string &AiName(uint8_t tag) {
  return dfm_names::getAIName(tag);
}

} // namespace DFM
