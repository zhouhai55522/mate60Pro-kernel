#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

// 物资/武器名称与价格表。
//
// 数据文件默认 /data/dfm_items.txt, 每行:
//   <物品ID名或关键词> <价格> [显示名]
//   w:<武器ItemID> [显示名]
// 例:
//   Gold_Bar 120000 金条
//   GPU 85000 显卡
//   w:1234 M4A1
// 以 # 开头为注释; 价格省略表示只做名称映射(价格未知)。
namespace ItemDB {

    struct Entry {
        std::string Key;
        std::string Display;
        int Price = -1;
        bool Weapon = false;
        uint32_t WeaponId = 0;
        std::string Raw;
    };

    inline std::vector<Entry> Entries;
    inline bool Loaded = false;
    inline std::string SourcePath = "/data/dfm_items.txt";
    inline int LoadedCount = 0;

    inline std::string ToLower(std::string value) {
        for (char &c : value) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        }
        return value;
    }

    inline bool ParseWeaponId(const std::string &key, uint32_t &id) {
        if (key.size() < 3) return false;
        if (key[0] != 'w' && key[0] != 'W') return false;
        if (key[1] != ':') return false;
        const char *text = key.c_str() + 2;
        char *end = nullptr;
        const unsigned long value = strtoul(text, &end, 0);
        if (end == text || *end != '\0') return false;
        id = static_cast<uint32_t>(value);
        return true;
    }

    inline void Load(const char *path = nullptr) {
        if (path != nullptr) SourcePath = path;

        Entries.clear();
        LoadedCount = 0;
        Loaded = true;

        std::ifstream file(SourcePath);
        if (!file.is_open()) return;

        std::string line;
        while (std::getline(file, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();

            const size_t comment = line.find('#');
            if (comment != std::string::npos) line.resize(comment);

            std::istringstream stream(line);
            std::string key;
            if (!(stream >> key)) continue;

            Entry entry;
            entry.Key = key;
            entry.Raw = line;

            std::string priceText;
            if (stream >> priceText) {
                char *end = nullptr;
                const long value = strtol(priceText.c_str(), &end, 10);
                if (end != priceText.c_str() && *end == '\0') {
                    entry.Price = static_cast<int>(value);
                } else {
                    // 第二个字段不是数字: 整行当 "关键词 显示名"
                    entry.Display = priceText;
                }
            }

            std::string display;
            if (stream >> display) {
                if (entry.Display.empty()) {
                    entry.Display = display;
                    std::string rest;
                    while (stream >> rest) {
                        entry.Display += " ";
                        entry.Display += rest;
                    }
                }
            }

            uint32_t weaponId = 0;
            if (ParseWeaponId(entry.Key, weaponId)) {
                entry.Weapon = true;
                entry.WeaponId = weaponId;
            }

            if (entry.Display.empty()) entry.Display = entry.Key;
            Entries.push_back(std::move(entry));
            ++LoadedCount;
        }
    }

    inline const Entry *FindWeapon(uint32_t id) {
        for (const Entry &entry : Entries) {
            if (entry.Weapon && entry.WeaponId == id) return &entry;
        }
        return nullptr;
    }

    // 精确匹配 -> 关键词包含匹配(取最长关键词)
    inline const Entry *Find(const std::string &id) {
        if (id.empty() || Entries.empty()) return nullptr;

        for (const Entry &entry : Entries) {
            if (entry.Weapon) continue;
            if (entry.Key == id) return &entry;
        }

        const std::string lowerId = ToLower(id);
        const Entry *best = nullptr;
        size_t bestLength = 0;

        for (const Entry &entry : Entries) {
            if (entry.Weapon) continue;
            if (entry.Key.size() < bestLength) continue;
            if (entry.Key.size() > id.size()) continue;
            if (lowerId.find(ToLower(entry.Key)) == std::string::npos) continue;
            best = &entry;
            bestLength = entry.Key.size();
        }

        return best;
    }

    inline bool PriceOf(const std::string &id, int &price, std::string &display) {
        const Entry *entry = Find(id);
        if (entry == nullptr) {
            price = -1;
            display = id;
            return false;
        }

        price = entry->Price;
        display = entry->Display.empty() ? id : entry->Display;
        return true;
    }

    inline std::string WeaponName(uint32_t id) {
        const Entry *entry = FindWeapon(id);
        if (entry != nullptr) return entry->Display;

        char buffer[32];
        snprintf(buffer, sizeof(buffer), "武器#%u", id);
        return buffer;
    }
}
