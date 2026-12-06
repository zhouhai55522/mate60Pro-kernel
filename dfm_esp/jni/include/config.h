#pragma once

#include <cstdint>

#include "bone.h"

constexpr uint32_t ConfigMagic = 0x44464D4BU; // 'DFMK'
// 版本 5: 新增线宽/字体/距离/文字摆放等字段。旧版本文件读取时按默认值补齐。
constexpr uint32_t ConfigVersion = 5;

struct Config {
    uint32_t Magic = ConfigMagic;
    uint32_t Version = ConfigVersion;
    uint32_t StructSize = 0;

    bool HideFromCapture = false;
    int GuiFps = 60;

    // ---- 绘制 ----
    bool Box = true;        // 真人盒子
    bool BotBox = false;    // 人机盒子
    bool Snapline = false;
    bool Skeleton = false;
    bool HealthBar = true;
    bool Name = true;
    bool Operator = true;  // 干员名 (对面玩的哪个干员)
    bool Weapon = true;
    bool Armor = true;
    bool Distance = true;
    bool PlayerCount = true;
    bool ShowFiring = false;
    bool BoneIndexes = false; // 骨骼索引标注(校准手动索引用)

    // ---- 线宽 ----
    // 线宽倍率: 100 = 默认细线, 200 大约翻倍。方框/骨骼/射线各有独立倍率。
    // 存成百分比整数, 避免旧配置文件解析浮点时出错。
    int LineWidthPercent = 100;      // 总倍率, 范围 50~400
    int BoneLineWidthPercent = 100;  // 骨骼线单独倍率, 叠在 LineWidthPercent 之上
    int BoxLineWidthPercent = 100;   // 方框线单独倍率, 同上

    // ---- 文字外观 ----
    int FontSizePercent = 100;    // 文字缩放, 100 = 默认大小, 范围 60~200
    int FontWeightPercent = 100;  // 字形粗细(用描边模拟), 100 = 正常, 范围 50~300
    int TextAlpha = 255;          // 文字不透明度, 0~255
    int FontBlur = 0;             // 文字模糊度(阴影扩散), 0~8

    // ---- 绘制范围 ----
    // 超过这个距离的目标不再绘制。默认 500 米, 可调 50~1000。
    int MaxDrawDistance = 500;

    // ---- 血条位置 ----
    // 0 = 贴在方框左侧(竖向), 1 = 横在方框上方(横向)
    int HealthBarPos = 0;

    // ---- 文字相对位置(百分比, 以方框为基准) ----
    // 用户可以在预览图上拖动每一项, 实际绘制按这里的值摆放。
    // X: 相对方框左边, -100..100
    // Y: 相对方框顶边, -200..300 (负数往上, 正数往下)
    int NameX = 0;
    int NameY = 0;
    int HeroX = 0;
    int HeroY = -18;
    int WeaponX = 0;
    int WeaponY = -36;
    int ArmorX = 0;
    int ArmorY = -54;
    int DistanceX = 0;
    int DistanceY = 100;
    int HealthX = 50;
    int HealthY = -10;

    // 过滤
    bool IgnoreAI = false;
    bool IgnoreDead = true;   // 默认忽略死亡, 不提供开关
    bool IgnoreTeam = true;   // 默认忽略队友, 不提供开关

    // ---- 骨骼 ----
    int BoneSource = 0; // 0=几何推导, 1=手动索引
    int ManualBones[Skeleton::KeyCount] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
    };

    // ---- 物资 ----
    bool Loot = false;
    bool LootShowName = true;
    bool LootShowPrice = true;
    bool LootShowDistance = true;
    int LootRange = 50;       // 米
    int LootMinPrice = 50000; // 默认 5 万
    bool LootRequirePrice = false; // 只显示价格已知的物资

    // ---- 相机 ----
    int MotionLeadMs = 0;

    // ---- 自定义图片 ----
    // 侧栏底部展示的图片。空字符串 = 不显示。
    // 从 <存储>/dfm_avatar.png 这类外部文件读取, 由菜单「设置」页选择。
    char CustomImagePath[256] = {0};
};

namespace ConfigManager {

    extern Config Current;

    bool Load();

    bool Save();
}