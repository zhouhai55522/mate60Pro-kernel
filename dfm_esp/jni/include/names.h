#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "memory.h"
#include "offsets.h"

namespace FName {

    inline uint64_t NamePool = 0;

    inline void Init(uint64_t namePoolAddress) { NamePool = namePoolAddress; }

    inline bool IsReady() { return NamePool > 0x10000; }

    inline bool CompareNoCase(const char *left, const char *right) {
        if (left == nullptr || right == nullptr) return false;
        for (; *left != '\0' && *right != '\0'; ++left, ++right) {
            char a = *left;
            char b = *right;
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + 32);
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b + 32);
            if (a != b) return false;
        }
        return *left == '\0' && *right == '\0';
    }

    inline bool ContainsNoCase(std::string_view haystack, std::string_view needle) {
        if (needle.empty()) return false;
        if (needle.size() > haystack.size()) return false;

        for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
            bool match = true;
            for (size_t k = 0; k < needle.size(); ++k) {
                char a = haystack[i + k];
                char b = needle[k];
                if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + 32);
                if (b >= 'A' && b <= 'Z') b = static_cast<char>(b + 32);
                if (a != b) {
                    match = false;
                    break;
                }
            }
            if (match) return true;
        }
        return false;
    }

    inline uint64_t BlockBase(Reader *reader, uint32_t block) {
        if (reader == nullptr || !IsReady() || block >= Offset::NameMaxBlock) {
            return 0;
        }

        uint64_t ptr = 0;
        const uint64_t slot =
            NamePool + Offset::NamePoolBlocks + static_cast<uint64_t>(block) * 8;
        if (!reader->Read(slot, ptr)) return 0;
        if (ptr < Offset::MinValidPointer || ptr > Offset::MaxValidPointer) {
            return 0;
        }
        return ptr;
    }

    // FNameEntryHeader: bit0 = 宽字符, bit1..5 = 校验, bit6..15 = 长度
    inline bool Resolve(Reader *reader, uint32_t index, std::string &out) {
        out.clear();
        if (reader == nullptr || index == 0 || !IsReady()) return false;

        const uint32_t block = index >> 16;
        const uint32_t offset = (index & 0xFFFFu) * Offset::NameEntryStride;
        if (offset >= Offset::NameBlockSize) return false;

        const uint64_t base = BlockBase(reader, block);
        if (base == 0) return false;

        const uint64_t entry = base + offset;

        uint16_t header = 0;
        if (!reader->Read(entry, header)) return false;

        const bool wide = (header & 0x1u) != 0;
        const uint32_t length = header >> 6;
        if (length == 0 || length > Offset::NameMaxLength) return false;

        const uint32_t bytes = length * (wide ? 2u : 1u);
        std::vector<uint8_t> raw(bytes);
        if (!reader->Read(entry + 2, raw.data(), raw.size())) return false;

        out.reserve(length);
        if (!wide) {
            out.assign(reinterpret_cast<const char *>(raw.data()), bytes);
        } else {
            for (uint32_t i = 0; i < length; ++i) {
                const uint16_t cp =
                    static_cast<uint16_t>(raw[i * 2] | (raw[i * 2 + 1] << 8));
                out.push_back(cp < 0x80 ? static_cast<char>(cp) : '?');
            }
        }
        return !out.empty();
    }

    struct CacheEntry {
        uint32_t Index = 0;
        std::string Name;
    };
}

namespace Names {

    inline uint32_t Utf8Encode(uint32_t cp, char *out) {
        if (cp < 0x80) {
            out[0] = static_cast<char>(cp);
            return 1;
        }
        if (cp < 0x800) {
            out[0] = static_cast<char>(0xC0 | (cp >> 6));
            out[1] = static_cast<char>(0x80 | (cp & 0x3F));
            return 2;
        }
        if (cp < 0x10000) {
            out[0] = static_cast<char>(0xE0 | (cp >> 12));
            out[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out[2] = static_cast<char>(0x80 | (cp & 0x3F));
            return 3;
        }
        out[0] = static_cast<char>(0xF0 | (cp >> 18));
        out[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out[3] = static_cast<char>(0x80 | (cp & 0x3F));
        return 4;
    }

    inline bool PlausibleCodePoint(uint32_t cp) {
        if (cp < 0x20) return false;
        if (cp == 0x7F) return false;
        if (cp >= 0xD800 && cp <= 0xDFFF) return false; // 代理区
        if (cp > 0xFFEF) return false;
        return true;
    }

    // UE4 FString: { TCHAR* Data; int32 ArrayNum; int32 ArrayMax; }
    // Android 下 TCHAR 多数是 4 字节, 少数构建 2 字节。widthHint 传 4/2 可指定,
    // 0 = 自动(先 4 后 2)。2 字节分支同样校验结尾 \0 和字符合法性,
    // 否则会把任意内存读成一串乱码名字。
    inline bool ReadFString(Reader *reader, uint64_t address, std::string &out,
                            int widthHint = 0) {
        out.clear();
        if (reader == nullptr || address == 0) return false;

        uint64_t data = 0;
        int32_t length = 0;
        int32_t capacity = 0;
        if (!reader->Read(address, data)) return false;
        if (!reader->Read(address + 8, length)) return false;
        if (!reader->Read(address + 0xC, capacity)) return false;

        if (data < Offset::MinValidPointer || data > Offset::MaxValidPointer) {
            return false;
        }
        if (length <= 0 || length > 96) return false;

        auto decode = [&](int width) -> bool {
            std::vector<uint8_t> raw(static_cast<size_t>(length) *
                                     static_cast<size_t>(width));
            if (!reader->Read(data, raw.data(), raw.size())) return false;

            const size_t last = static_cast<size_t>(length - 1) *
                                static_cast<size_t>(width);
            if (raw[last] != 0) return false;

            std::string text;
            text.reserve(static_cast<size_t>(length));
            char buffer[4];
            for (int32_t i = 0; i + 1 < length; ++i) {
                uint32_t cp = 0;
                if (width == 4) {
                    cp = static_cast<uint32_t>(
                        raw[i * 4] | (raw[i * 4 + 1] << 8) |
                        (raw[i * 4 + 2] << 16) |
                        (static_cast<uint32_t>(raw[i * 4 + 3]) << 24));
                } else {
                    cp = static_cast<uint32_t>(raw[i * 2] |
                                               (raw[i * 2 + 1] << 8));
                }
                if (cp == 0) return false;
                if (!PlausibleCodePoint(cp)) return false;
                text.append(buffer, Utf8Encode(cp, buffer));
                if (text.size() > 192) break;
            }
            if (text.empty()) return false;
            out = std::move(text);
            return true;
        };

        if (widthHint == 4) return decode(4);
        if (widthHint == 2) return decode(2);
        return decode(4) || decode(2);
    }

    // 玩家名过滤: "[Def]" "[Team]" 这类状态标签不算名字。
    // 名字只允许字母 / 数字 / 下划线 / 中文, 排除括号和各种符号。
    inline bool PlausiblePlayerName(const std::string &name) {
        if (name.size() < 2 || name.size() > 24) return false;
        int alnum = 0;
        for (unsigned char c : name) {
            if (c >= 0x80) { // UTF-8 中文
                ++alnum;
                continue;
            }
            if (c < 0x20 || c == 0x7F) return false;
            if (c == '_' || c == '-' || c == '.') continue;
            if (c == '[' || c == ']' || c == '{' || c == '}' ||
                c == '(' || c == ')' || c == '<' || c == '>' ||
                c == '/' || c == '\\' || c == '|' || c == '"' ||
                c == '\'' || c == ':' || c == ';' || c == ',' ||
                c == '=' || c == '+' || c == '*' || c == ' ') {
                return false;
            }
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                (c >= 'a' && c <= 'z')) {
                ++alnum;
            }
        }
        return alnum > 0;
    }

    // 在 [base, base+range) 里找第一个像 FString 的字段, 返回字段偏移。
    // 名字偏移和当前版本对不上时用: 命中一次就缓存偏移+宽度, 之后直读。
    inline int32_t ProbeFString(Reader *reader, uint64_t base, uint32_t range,
                                int &width) {
        width = 0;
        if (reader == nullptr || base < Offset::MinValidPointer) return -1;

        for (uint32_t off = 0; off + 0x10 <= range; off += 4) {
            uint64_t data = 0;
            int32_t length = 0;
            int32_t capacity = 0;
            if (!reader->Read(base + off, data)) continue;
            if (!reader->Read(base + off + 8, length)) continue;
            if (!reader->Read(base + off + 0xC, capacity)) continue;

            if (data < Offset::MinValidPointer ||
                data > Offset::MaxValidPointer) {
                continue;
            }
            if (length < 2 || length > 32) continue;
            if (capacity < length || capacity > 64) continue;

            std::string probe;
            if (ReadFString(reader, base + off, probe, 4)) {
                width = 4;
                return static_cast<int32_t>(off);
            }
            if (ReadFString(reader, base + off, probe, 2)) {
                width = 2;
                return static_cast<int32_t>(off);
            }
        }
        return -1;
    }

    inline bool ReadFName(Reader *reader, uint64_t address, std::string &out) {
        out.clear();
        if (reader == nullptr || address == 0) return false;

        uint32_t index = 0;
        if (!reader->Read(address, index)) return false;
        if (index == 0) return false;
        return FName::Resolve(reader, index, out);
    }
}

namespace UObject {

    inline std::unordered_map<uint64_t, std::string> ClassNameCache;

    // UObject::ClassPrivate(+0x8) -> UClass -> NamePrivate(+0x1C)
    inline const std::string *ClassName(Reader *reader, uint64_t object) {
        if (reader == nullptr || object == 0) return nullptr;

        uint64_t classPtr = 0;
        if (!reader->Read(object + Offset::ObjectClass, classPtr)) return nullptr;
        if (classPtr < Offset::MinValidPointer ||
            classPtr > Offset::MaxValidPointer) {
            return nullptr;
        }

        const auto cached = ClassNameCache.find(classPtr);
        if (cached != ClassNameCache.end()) return &cached->second;
        if (ClassNameCache.size() > 8192) ClassNameCache.clear();

        std::string name;
        if (!Names::ReadFName(reader, classPtr + Offset::ObjectName, name)) {
            return nullptr;
        }

        auto &slot = ClassNameCache[classPtr];
        slot = std::move(name);
        return &slot;
    }

    // 对象自身名字 (名称表里的对象名, 不是类名)
    inline bool ObjectName(Reader *reader, uint64_t object, std::string &out) {
        out.clear();
        if (reader == nullptr || object == 0) return false;
        return Names::ReadFName(reader, object + Offset::ObjectName, out);
    }

    inline void ClearClassNameCache() { ClassNameCache.clear(); }

    // ---------------- 类名枚举（调试页用） ----------------
    // GUObjectArray 布局（s12 全数据核对）：
    //   libUE4 + 0x2011EB48 -> FUObjectArray
    //   +0x10 -> TUObjectArray：{ Objects +0x00, MaxElements +0x08,
    //                             NumElements +0x0C }
    //   每块 0x10000 个 FUObjectItem，条目跨度 0x18，对象指针在 +0x00
    struct ClassStat {
        std::string Name;
        int Count = 0;
    };

    // 遍历一遍对象数组，按 UClass 名称统计数量。
    // scanLimit: 最多看多少个对象（防止一次扫十万个把帧率拖死）。
    // 返回是否成功读到对象数组。
    inline bool CollectClassStats(Reader *reader, uintptr_t objectArrayBase,
                                  uintptr_t moduleBase,
                                  std::vector<ClassStat> &out, int scanLimit,
                                  int &totalObjects) {
        out.clear();
        totalObjects = 0;
        if (reader == nullptr || objectArrayBase == 0) return false;

        // FUObjectArray + 0x10 = TUObjectArray
        const uintptr_t tuArray = objectArrayBase + 0x10;

        uint64_t objects = 0;
        if (!reader->Read(tuArray + 0x00, objects)) return false;
        if (objects < 0x10000000ULL || objects > 0x10000000000ULL) return false;

        int32_t numElements = 0;
        if (!reader->Read(tuArray + 0x0C, numElements)) return false;
        if (numElements <= 0 || numElements > 4000000) return false;

        totalObjects = numElements;
        if (scanLimit > 0 && numElements > scanLimit) numElements = scanLimit;

        constexpr int Chunk = 0x10000;
        constexpr int ItemSize = 0x18;

        for (int index = 0; index < numElements; ++index) {
            const int chunkIndex = index / Chunk;
            const int withinChunk = index % Chunk;

            uint64_t chunkPtr = 0;
            if (!reader->Read(objects + (uint64_t)chunkIndex * 8, chunkPtr)) {
                continue;
            }
            if (chunkPtr < 0x10000000ULL || chunkPtr > 0x10000000000ULL) continue;

            uint64_t object = 0;
            if (!reader->Read(chunkPtr + (uint64_t)withinChunk * ItemSize,
                              object)) {
                continue;
            }
            if (object < 0x10000000ULL || object > 0x10000000000ULL) continue;

            const std::string *name = ClassName(reader, object);
            if (name == nullptr || name->empty()) continue;

            bool merged = false;
            for (ClassStat &stat : out) {
                if (stat.Name == *name) {
                    ++stat.Count;
                    merged = true;
                    break;
                }
            }
            if (!merged) {
                ClassStat stat;
                stat.Name = *name;
                stat.Count = 1;
                out.push_back(std::move(stat));
            }
        }

        // 数量从多到少，同数量按名字排，输出稳定
        std::sort(out.begin(), out.end(),
                  [](const ClassStat &a, const ClassStat &b) {
                      if (a.Count != b.Count) return a.Count > b.Count;
                      return a.Name < b.Name;
                  });
        return !out.empty();
    }
}