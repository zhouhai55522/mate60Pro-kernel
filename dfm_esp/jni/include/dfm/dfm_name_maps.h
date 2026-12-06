#pragma once
// DFM 武器/干员/人机 名称数据表, 从 ii 源码逐字移植 (data tables)。
#include <cstdint>
#include <map>
#include <string>
#include "dfm_handheld_names.h"
// auto extracted from ii (BFdfm_new_draw.cpp): std::string getWeaponName
namespace dfm_names {
// 白狐制作表补充的武器: 11 位表里缺的 6 条 + 近战 赤枭。
inline const std::map<long long, std::string> &extraWeaponTable() {
  static const std::map<long long, std::string> table = {
      {18010000033LL, "HK33突击步枪"},
      {18010000039LL, "腾龙突击步枪"},
      {18010000051LL, "全威力紧凑步枪"},
      {18010000052LL, "AN-94突击步枪"},
      {18020000012LL, "MP7系冲锋枪(4.6mm)"},
      {18070000034LL, ".357马格南手枪"},
      {18100000012LL, "赤枭"}};
  return table;
}

inline const std::string &getWeaponName(int64_t weaponCode) {
  // 武器号是 weapon(actor+0x1788) + 0x838 的 64 位值, 运行时为 11 位 ID
  // (18010000001 / 28101250025 / 37270500002 ...), 与本工程 object_id_map.h
  // 的物资 ID 同一命名空间。先查 Relink 的手持武器名表 (data::kHandheldNames)。
  const auto &handheld = handheldNameTable();
  const auto hand_it = handheld.find(weaponCode);
  if (hand_it != handheld.end())
    return hand_it->second;
  const auto &extra = extraWeaponTable();
  const auto extra_it = extra.find(weaponCode);
  if (extra_it != extra.end())
    return extra_it->second;
  // 下面 ii 的 9 位旧代号段 (830130817 之类) 与 11 位段键不相交, 保留兼容。
  static const std::map<int64_t, std::string> weaponMap = {

      {920130818, "战术匕首"},
      {920130824, "赤霄"},
      {920130825, "黑鹰"},
      {920130826, "怜悯"},
      {920130831, "北极星"},
      {920130835, "龙牙"},
      {920130836, "信条"},
      {920130837, "处刑者"},
      {920130838, "处刑者"},
      {920130839, "处刑者"},
      {920130840, "处刑者"},
      {920130841, "暗星"},
      {920130842, "坠星者"},
      {920130843, "挽歌"},

      {830130865, "RM277突击步枪"},
      {830130861, "AR57突击步枪"},
      {830130860, "MCX LT突击步枪"},
      {830130859, "MK47突击步枪"},
      {830130858, "KC17突击步枪"},
      {830130856, "K437突击步枪"},
      {830130854, "腾龙突击步枪"},
      {830130853, "AS Val突击步枪"},
      {830130847, "CAR-15突击步枪"},
      {830130840, "PTR-32突击步枪"},
      {830130839, "G3战斗步枪"},
      {830130837, "SCAR-H战斗步枪"},
      {830130834, "AK-12突击步枪"},
      {830130833, "SG552突击步枪"},
      {830130832, "M7战斗步枪"},
      {830130831, "AUG突击步枪"},
      {830130830, "M16A4突击步枪"},
      {830130829, "K416突击步枪"},
      {830130828, "ASh-12战斗步枪"},
      {830130826, "AKS-74U突击步枪"},
      {830130824, "QBZ95-1突击步枪"},
      {830130822, "AKM突击步枪"},
      {830130817, "M4A1突击步枪"},

      {840130828, "MK4冲锋枪"},
      {840130827, "QCQ171冲锋枪"},
      {840130826, "MP7冲锋枪"},
      {840130825, "勇士冲锋枪"},
      {840130824, "SR-3M紧凑突击步枪"},
      {840130822, "SMG-45冲锋枪"},
      {840130821, "野牛冲锋枪"},
      {840130820, "UZI冲锋枪"},
      {840130819, "Vector冲锋枪"},
      {840130818, "P90冲锋枪"},
      {840130817, "MP5冲锋枪"},

      {850130822, "FS-12霰弹枪"},
      {850130821, "725双管霰弹枪"},
      {850130820, "M870霰弹枪"},
      {850130818, "S12K霰弹枪"},
      {850130817, "M1014霰弹枪"},

      {860130820, "QJB201轻机枪"},
      {860130819, "M250通用机枪"},
      {860130818, "M249轻机枪"},
      {860130817, "PKM通用机枪"},

      {870130849, "SVCH精确射手步枪"},
      {870130848, "杠杆式步枪"},
      {870130847, "PSG-1射手步枪"},
      {870130824, "SR9射手步枪"},
      {870130823, "SR-25射手步枪"},
      {870130822, "SKS射手步枪"},
      {870130821, "M14射手步枪"},
      {870130820, "SVD射手步枪"},
      {870130819, "VSS射手步枪"},
      {870130818, "Mini-14射手步枪"},

      {880130849, "M82狙击步枪"},
      {880130827, "AWM狙击步枪"},
      {880130825, "M700狙击步枪"},
      {880130824, "R93狙击步枪"},
      {880130823, "SV-98狙击步枪"},

      {890130849, "M1911"},
      {890130826, "G17"},
      {890130822, "93R"},
      {890130821, "G18"},
      {890130820, "沙漠之鹰"},
      {890130819, ".357左轮"},
      {890130818, "QSZ92G"},

      {970130817, "复合弓"},

      {900130826, "三联装手炮"},

      {900130827, "虎蹲炮"},
      {-464836468, "磁吸炸弹"},

      {-464836456, "旋刃飞行器"},

      {-464836453, "钻墙电刺"},

      {890130846, "激素枪"},
      {-454536473, "烟幕"},

      {-464836458, "强化型破片手雷"},
      {-464836474, "声波陷阱/燃烧弹"},

      {900130825, "巡飞弹"},
      {-464836475, "速凝掩体"},

      {-454536446, "智能烟雾地雷"},
      {-454536448, "哨兵母巢"},

      {950130817, "电击箭矢"},
      {950130818, "探测箭矢"},
      {-464836479, "增强型破片手雷"},

      {-464836477, "数据飞刀"},

      {-464836450, "猎鹰无人机"},

      {-454536429, "次声波干扰器"},
      {-454536430, "回声探测器"}};

  auto it = weaponMap.find(weaponCode);
  if (it != weaponMap.end()) {
    return it->second;
  }
  static const std::string unknown = "未知武器";
  return unknown;
}
} // namespace dfm_names

// auto extracted from ii (BFdfm_new_draw.cpp): std::string getHeroName
namespace dfm_names {
// 旧 ii 表: 2100654xxx 这一档代号, 保留兼容。
inline const std::map<int, std::string> &heroTable() {
  static const std::map<int, std::string> operatorMap = {
      {2100654110, "红狼"},   {2100654105, "威龙"}, {2100654107, "蜂医"},
      {2100654109, "老黑"},   {2100654108, "露娜"}, {2100654106, "麦晓雯"},
      {2100654115, "乌鲁鲁"}, {2100654116, "女医"}, {2100654117, "盾狗"},
      {2100654119, "张姐"},   {2100654118, "无名"}, {2100654120, "银翼"},
      {2100654121, "比特"},   {2100654122, "蝶"},   {2100654125, "蝶"},
      {2100654126, "回响"},   {2100654127, "液氮"}, {2100654131, "旅人"}};
  return operatorMap;
}

// 白狐制作干员表: 干员编号 (10007 / 20003 / 30008 ... 客户端已核验)。
inline const std::map<int, std::string> &heroIdTable() {
  static const std::map<int, std::string> table = {
      {10007, "红狼"},   {10010, "威龙"},  {10011, "无名"},  {10012, "疾风"},
      {20003, "蜂医"},   {20004, "蛊"},    {20005, "蝶"},    {20006, "旅人"},
      {30008, "牧羊人"}, {30009, "乌鲁鲁"}, {30010, "深蓝"},  {30011, "比特"},
      {30012, "液氮"},   {40005, "露娜"},  {40010, "骇爪"},  {40011, "银翼"},
      {40012, "回响"}};
  return table;
}

// 白狐制作干员外观 ID (88000000030 这类 11 位)。游戏里可能是 64 位字段,
// 单独成表供 ProbeHero 按 8 字节扫。
inline const std::map<long long, std::string> &heroAppearanceTable() {
  static const std::map<long long, std::string> table = {
      {88000000030LL, "红狼"},   {88000000025LL, "威龙"},
      {88000000027LL, "蜂医"},   {88000000036LL, "蛊"},
      {88000000029LL, "牧羊人"}, {88000000035LL, "乌鲁鲁"},
      {88000000037LL, "深蓝"},   {88000000028LL, "露娜"},
      {88000000026LL, "骇爪"}};
  return table;
}

inline bool hasHeroName(int operatorCode) {
  return heroTable().find(operatorCode) != heroTable().end() ||
         heroIdTable().find(operatorCode) != heroIdTable().end();
}

inline const std::string &getHeroName(int operatorCode) {
  const auto &legacy = heroTable();
  auto it = legacy.find(operatorCode);
  if (it != legacy.end()) return it->second;
  const auto &ids = heroIdTable();
  it = ids.find(operatorCode);
  static const std::string unknown = "未知干员";
  return it != ids.end() ? it->second : unknown;
}

inline const std::string *getHeroNameByAppearance(long long appearanceId) {
  const auto &table = heroAppearanceTable();
  auto it = table.find(appearanceId);
  if (it == table.end()) return nullptr;
  return &it->second;
}
} // namespace dfm_names

// auto extracted from ii (BFdfm_new_draw.cpp): std::string getAIName
namespace dfm_names {
inline const std::string &getAIName(uint8_t operatorCode) {
  static const std::map<uint8_t, std::string> operatorMap = {
      {0, "人机"},   {1, "精英人机"}, {2, "人机"},  {3, "狙击兵"},
      {4, "盾兵"},   {5, "重甲兵"},   {6, "伞兵"},  {7, "近战兵"},
      {8, "火焰兵"}, {9, "RPG兵"},    {10, "BOSS"}, {11, "男团人机"},
      {12, "鳄鱼"}};
  auto it = operatorMap.find(operatorCode);
  static const std::string unknown = "未知人机";
  return it != operatorMap.end() ? it->second : unknown;
}
} // namespace dfm_names
