#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

#include "paradise_api.h"

// 进程内存读写全部经 Paradise 内核驱动，不再使用 process_vm_readv。
namespace Memory {

    // 全局唯一驱动实例。首次调用构造时驱动库会自行尝试连接内核通道。
    inline paradise_driver *Driver() {
        static paradise_driver *instance = new paradise_driver();
        return instance;
    }

    // 驱动通道自检（两个独立内核接口，任一通过即可）：
    //   1) is_process_alive(1)   pid=1 必然存活
    //   2) list_processes()      驱动返回进程位图
    // 返回 false 代表驱动没刷入 / 未授权 / 版本不匹配。
    inline bool DriverReady() {
        paradise_driver *driver = Driver();
        if (driver == nullptr) return false;

        int alive = 0;
        if (driver->is_process_alive(1, &alive) && alive == 1) return true;

        uint8_t bitmap[4096] = {};
        size_t count = 0;
        if (driver->list_processes(bitmap, sizeof(bitmap), &count) &&
            count > 0) {
            return true;
        }
        return false;
    }

    inline int FindPid(std::string_view package) {
        paradise_driver *driver = Driver();
        if (driver == nullptr || package.empty()) return -1;

        const std::string name(package);
        const pid_t pid = driver->get_pid(name.c_str());
        return pid > 0 ? static_cast<int>(pid) : -1;
    }

    inline uintptr_t FindModuleBase(std::string_view module) {
        paradise_driver *driver = Driver();
        if (driver == nullptr || module.empty()) return 0;

        const std::string name(module);
        return static_cast<uintptr_t>(driver->get_module_base(name.c_str()));
    }

    inline bool Transfer(int pid, void *local, uintptr_t remote, size_t size,
                         bool write) {
        if (pid <= 0 || remote == 0 || local == nullptr || size == 0) return false;

        paradise_driver *driver = Driver();
        if (driver == nullptr) return false;

        if (write) return driver->write(remote, local, size);
        return driver->read(remote, local, size);
    }

    // 整段读失败时按 64 元素分块回退, 跨页/尾部不可读也能拿到前面部分。
    inline size_t ScatterRead(int pid, void *buffer, uintptr_t remoteFirst,
                              size_t elementSize, size_t elementCount) {
        if (pid <= 0 || remoteFirst == 0 || buffer == nullptr ||
            elementSize == 0 || elementCount == 0) {
            return 0;
        }

        if (Transfer(pid, buffer, remoteFirst, elementSize * elementCount, false)) {
            return elementCount;
        }

        constexpr size_t Chunk = 64;
        size_t done = 0;

        while (done < elementCount) {
            const size_t batch = std::min(Chunk, elementCount - done);
            const uintptr_t address = remoteFirst + done * elementSize;
            void *target = static_cast<uint8_t *>(buffer) + done * elementSize;

            if (!Transfer(pid, target, address, elementSize * batch, false)) {
                break;
            }
            done += batch;
        }

        return done;
    }
}

class Reader {
public:
    Reader() = default;

    Reader(int target, bool = true, bool = true) : pid(target) {}

    bool IsReady() const { return pid > 0; }

    int Pid() const { return pid; }

    void SetPid(int target) {
        if (target > 0) {
            pid = target;
            Memory::Driver()->initialize(pid);
        }
    }

    bool IsAttached() const { return pid > 0 && base != 0; }

    uintptr_t ModuleBase() const { return base; }

    // 驱动通道 + 进程 + 模块 三者都确认才返回 pid，否则 -1。
    int Attach(std::string_view package, std::string_view module = "libUE4.so") {
        if (!Memory::DriverReady()) return -1;

        const int found = Memory::FindPid(package);
        if (found <= 0) {
            pid = -1;
            base = 0;
            return -1;
        }

        pid = found;
        Memory::Driver()->initialize(pid);

        base = Memory::FindModuleBase(module);
        if (base < 0x10000ULL) {
            pid = -1;
            base = 0;
            return -1;
        }
        return pid;
    }

    bool GetModuleBase(std::string_view module, short, uint64_t *out, bool) {
        if (pid <= 0 || out == nullptr) return false;
        const uintptr_t value = Memory::FindModuleBase(module);
        if (value < 0x10000ULL) return false;
        *out = value;
        base = value;
        return true;
    }

    bool Read(uint64_t address, void *buffer, size_t size) {
        if (address == 0 || buffer == nullptr || size == 0) return false;
        return Memory::Driver()->read(address, buffer, size);
    }

    template <typename T>
    bool Read(uint64_t address, T &out) {
        return Read(address, static_cast<void *>(&out), sizeof(T));
    }

    template <typename T>
    T Read(uint64_t address) {
        T value{};
        Read(address, static_cast<void *>(&value), sizeof(T));
        return value;
    }

    int ReadBytes(uint64_t address, void *buffer, size_t size) {
        return Read(address, buffer, size) ? static_cast<int>(size) : 0;
    }

    bool Write(uint64_t address, const void *buffer, size_t size) {
        if (address == 0 || buffer == nullptr || size == 0) return false;
        return Memory::Driver()->write(address, const_cast<void *>(buffer), size);
    }

    template <typename T>
    bool Write(uint64_t address, const T &value) {
        return Write(address, static_cast<const void *>(&value), sizeof(T));
    }

    int WriteBytes(uint64_t address, const void *buffer, size_t size) {
        return Write(address, buffer, size) ? static_cast<int>(size) : 0;
    }

    // 一次驱动 read 完成整段读取，比逐元素快得多。
    template <typename T>
    size_t ReadArray(uint64_t firstAddress, T *out, size_t count) {
        return Memory::ScatterRead(pid, out, firstAddress, sizeof(T), count);
    }

    template <typename T>
    size_t ReadArray(uint64_t firstAddress, std::vector<T> &out, size_t count) {
        out.clear();
        out.resize(count);
        if (ReadArray(firstAddress, out.data(), count) != count) {
            out.clear();
            return 0;
        }
        return count;
    }

private:
    int pid = -1;
    uintptr_t base = 0;
};

extern Reader *dr;
