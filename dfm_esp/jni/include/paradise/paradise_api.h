#ifndef PARADISE_API_H
#define PARADISE_API_H

#include <stdint.h>
#include <sys/types.h>
#include <stddef.h>

/*
 * Keep the friendly C++ API in source while emitting opaque ELF symbol names.
 * Consumers only need to rebuild against this header; no special compiler pass
 * is required for the ABI-name layer.  Define PARADISE_DISABLE_OPAQUE_ABI only
 * for local debugging or when linking an old, pre-protection archive.
 */
#if !defined(PARADISE_DISABLE_OPAQUE_ABI) && \
    (defined(__clang__) || defined(__GNUC__))
#define PARADISE_API_BINARY_NAME(name) __asm__(name)
#else
#define PARADISE_API_BINARY_NAME(name)
#endif

#define PARADISE_GYRO_MASK_GYRO (1u << 0)
#define PARADISE_GYRO_MASK_UNCAL (1u << 1)
#define PARADISE_GYRO_MASK_ALL (PARADISE_GYRO_MASK_GYRO | PARADISE_GYRO_MASK_UNCAL)


#define PARADISE_BP_OP_NONE    0x0
#define PARADISE_BP_OP_READ    0x1
#define PARADISE_BP_OP_WRITE   0x2
#define PARADISE_BP_MAX_POINTS 16
#define PARADISE_BP_MAX_RECORDS 256

/* Source-compatible capacity aliases for existing callers. */
#define PARADISE_HWBP_MAX_POINTS PARADISE_BP_MAX_POINTS
#define PARADISE_HWBP_MAX_RECORDS PARADISE_BP_MAX_RECORDS
#define PARADISE_PTEBP_MAX_POINTS PARADISE_BP_MAX_POINTS
#define PARADISE_PTEBP_MAX_RECORDS PARADISE_BP_MAX_RECORDS
#define PARADISE_CLONEBP_MAX_POINTS PARADISE_BP_MAX_POINTS
#define PARADISE_CLONEBP_MAX_RECORDS PARADISE_BP_MAX_RECORDS

/* One breakpoint vocabulary is shared by HWBP, PTEBP, and clonebp. */
enum paradise_bp_type {
    PARADISE_BP_EMPTY = 0,
    PARADISE_BP_READ = 1,
    PARADISE_BP_WRITE = 2,
    PARADISE_BP_READ_WRITE = 3,
    PARADISE_BP_EXECUTE = 4,

    PARADISE_HWBP_EMPTY = PARADISE_BP_EMPTY,
    PARADISE_HWBP_READ = PARADISE_BP_READ,
    PARADISE_HWBP_WRITE = PARADISE_BP_WRITE,
    PARADISE_HWBP_READ_WRITE = PARADISE_BP_READ_WRITE,
    PARADISE_HWBP_EXECUTE = PARADISE_BP_EXECUTE,
};

using paradise_hwbp_type = paradise_bp_type;

enum paradise_bp_scope {
    PARADISE_BP_MAIN_THREAD = 0,
    PARADISE_BP_OTHER_THREADS = 1,
    PARADISE_BP_ALL_THREADS = 2,

    PARADISE_HWBP_MAIN_THREAD = PARADISE_BP_MAIN_THREAD,
    PARADISE_HWBP_OTHER_THREADS = PARADISE_BP_OTHER_THREADS,
    PARADISE_HWBP_ALL_THREADS = PARADISE_BP_ALL_THREADS,
};

using paradise_hwbp_scope = paradise_bp_scope;

enum paradise_bp_register {
    PARADISE_REG_PC = 0,
    PARADISE_REG_HIT_COUNT,
    PARADISE_REG_LR,
    PARADISE_REG_SP,
    PARADISE_REG_ORIG_X0,
    PARADISE_REG_SYSCALLNO,
    PARADISE_REG_PSTATE,
    PARADISE_REG_X0,
    PARADISE_REG_X1,
    PARADISE_REG_X2,
    PARADISE_REG_X3,
    PARADISE_REG_X4,
    PARADISE_REG_X5,
    PARADISE_REG_X6,
    PARADISE_REG_X7,
    PARADISE_REG_X8,
    PARADISE_REG_X9,
    PARADISE_REG_X10,
    PARADISE_REG_X11,
    PARADISE_REG_X12,
    PARADISE_REG_X13,
    PARADISE_REG_X14,
    PARADISE_REG_X15,
    PARADISE_REG_X16,
    PARADISE_REG_X17,
    PARADISE_REG_X18,
    PARADISE_REG_X19,
    PARADISE_REG_X20,
    PARADISE_REG_X21,
    PARADISE_REG_X22,
    PARADISE_REG_X23,
    PARADISE_REG_X24,
    PARADISE_REG_X25,
    PARADISE_REG_X26,
    PARADISE_REG_X27,
    PARADISE_REG_X28,
    PARADISE_REG_X29,
    PARADISE_REG_FPSR,
    PARADISE_REG_FPCR,
    PARADISE_REG_Q0,
    PARADISE_REG_Q1,
    PARADISE_REG_Q2,
    PARADISE_REG_Q3,
    PARADISE_REG_Q4,
    PARADISE_REG_Q5,
    PARADISE_REG_Q6,
    PARADISE_REG_Q7,
    PARADISE_REG_Q8,
    PARADISE_REG_Q9,
    PARADISE_REG_Q10,
    PARADISE_REG_Q11,
    PARADISE_REG_Q12,
    PARADISE_REG_Q13,
    PARADISE_REG_Q14,
    PARADISE_REG_Q15,
    PARADISE_REG_Q16,
    PARADISE_REG_Q17,
    PARADISE_REG_Q18,
    PARADISE_REG_Q19,
    PARADISE_REG_Q20,
    PARADISE_REG_Q21,
    PARADISE_REG_Q22,
    PARADISE_REG_Q23,
    PARADISE_REG_Q24,
    PARADISE_REG_Q25,
    PARADISE_REG_Q26,
    PARADISE_REG_Q27,
    PARADISE_REG_Q28,
    PARADISE_REG_Q29,
    PARADISE_REG_Q30,
    PARADISE_REG_Q31,
    PARADISE_REG_COUNT,
};

using paradise_hwbp_register = paradise_bp_register;

#define PARADISE_BP_SET_MASK(record, reg, op)                       \
    do {                                                            \
        int byte_index = (reg) >> 2;                                \
        int bit_offset = ((reg) & 0x3) << 1;                        \
        (record)->mask[byte_index] &= ~(0x3 << bit_offset);         \
        (record)->mask[byte_index] |= ((op) & 0x3) << bit_offset;   \
    } while (0)

#define PARADISE_BP_GET_MASK(record, reg) \
    (((record)->mask[(reg) >> 2] >> (((reg) & 0x3) << 1)) & 0x3)

struct paradise_bp_record {
    uint8_t mask[18];
    uint64_t hit_count;
    uint64_t pc;
    uint64_t lr;
    uint64_t sp;
    uint64_t orig_x0;
    int32_t syscallno;
    uint32_t syscallno_padding;
    uint64_t pstate;
    uint64_t x0, x1, x2, x3, x4, x5, x6, x7, x8, x9;
    uint64_t x10, x11, x12, x13, x14, x15, x16, x17, x18, x19;
    uint64_t x20, x21, x22, x23, x24, x25, x26, x27, x28, x29;
    uint32_t fpsr;
    uint32_t fpcr;
    __uint128_t q0, q1, q2, q3, q4, q5, q6, q7, q8, q9;
    __uint128_t q10, q11, q12, q13, q14, q15, q16, q17, q18, q19;
    __uint128_t q20, q21, q22, q23, q24, q25, q26, q27, q28, q29;
    __uint128_t q30, q31;
};

struct paradise_bp_point_config {
    uint64_t address;
    uint32_t type;
    uint32_t length;
    uint32_t scope;
    uint32_t reserved;
};

struct paradise_bp_config {
    int32_t tgid;
    uint32_t point_count;
    uint64_t num_brps;
    uint64_t num_wrps;
    paradise_bp_point_config points[PARADISE_BP_MAX_POINTS];
};

/* Legacy names remain source aliases; all three backends now exchange the
 * same canonical types and therefore share one C++ ABI on rebuild. */
using paradise_hwbp_record = paradise_bp_record;
using paradise_ptebp_record = paradise_bp_record;
using paradise_clonebp_record = paradise_bp_record;
using paradise_hwbp_point_config = paradise_bp_point_config;
using paradise_ptebp_point_config = paradise_bp_point_config;
using paradise_clonebp_point_config = paradise_bp_point_config;
using paradise_hwbp_config = paradise_bp_config;
using paradise_ptebp_config = paradise_bp_config;
using paradise_clonebp_config = paradise_bp_config;

#define PARADISE_PTEBP_MAX_COORD_SAMPLES 2048
#define PARADISE_PTEBP_POINT_COORD_X0_Q0_Q1_Q2             (1U << 0)
#define PARADISE_PTEBP_POINT_COORD_X20_XY_X8_Z_X9          (1U << 1)
#define PARADISE_PTEBP_POINT_COORD_X19_XY_X9_Z_X8          (1U << 2)
#define PARADISE_PTEBP_POINT_COORD_X19_Q0_Q1_Q2            (1U << 3)
#define PARADISE_PTEBP_POINT_COORD_X22_XY_X8_Z_X10         (1U << 4)
#define PARADISE_PTEBP_POINT_COORD_MASK                     \
    (PARADISE_PTEBP_POINT_COORD_X0_Q0_Q1_Q2 |              \
     PARADISE_PTEBP_POINT_COORD_X20_XY_X8_Z_X9 |           \
     PARADISE_PTEBP_POINT_COORD_X19_XY_X9_Z_X8 |           \
     PARADISE_PTEBP_POINT_COORD_X19_Q0_Q1_Q2 |             \
     PARADISE_PTEBP_POINT_COORD_X22_XY_X8_Z_X10)

struct paradise_ptebp_coord_sample {
    uint64_t sequence;
    uint64_t hit_count;
    uint64_t pc;
    uint64_t component;
    uint32_t x_bits;
    uint32_t y_bits;
    uint32_t z_bits;
    uint32_t reserved;
};

static_assert(sizeof(paradise_bp_record) == 848,
              "paradise_bp_record ABI mismatch");
static_assert(alignof(paradise_bp_record) == 16,
              "paradise_bp_record alignment mismatch");
static_assert(offsetof(paradise_bp_record, syscallno) == 64 &&
              offsetof(paradise_bp_record, pstate) == 72 &&
              offsetof(paradise_bp_record, q0) == 336,
              "paradise_bp_record field layout mismatch");
static_assert(sizeof(paradise_bp_point_config) == 24,
              "paradise_bp_point_config ABI mismatch");
static_assert(sizeof(paradise_bp_config) == 408,
              "paradise_bp_config ABI mismatch");
static_assert(offsetof(paradise_bp_config, points) == 24,
              "paradise_bp_config field layout mismatch");
static_assert(sizeof(paradise_ptebp_coord_sample) == 48,

/* ============================================================
 * prctl rwmem 兼容层 (Mate 60 Pro built-in 驱动, 无节点协议)
 * 替换 libparadise_api.a: 全部走 prctl(READ/WRITE/TOUCH) + key
 * ============================================================ */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <unistd.h>
#include <sys/prctl.h>
#include <sys/stat.h>

#define PRCTL_MEM_READ   0x4D454D01ULL
#define PRCTL_MEM_WRITE  0x4D454D02ULL
#define PRCTL_TOUCH      0x4D545001ULL
#define RWMEM_KEY        0x52574d454d5f4b59ULL

struct rwmem_prctl_op {
    pid_t pid;
    unsigned long addr;
    void *buf;
    size_t size;
    uint64_t key;
};

struct rwmem_touch_op {
    int x;
    int y;
    int action; /* 0 down, 1 move, 2 up, 3 tap */
    uint64_t key;
};

class paradise_driver {
private:
    pid_t pid;
    int screen_x;
    int screen_y;

    static bool proc_stat_alive(pid_t p) {
        char path[64];
        snprintf(path, sizeof(path), "/proc/%d/stat", (int)p);
        struct stat st;
        return stat(path, &st) == 0;
    }

    static int proc_find_pid(const char *name) {
        DIR *d = opendir("/proc");
        if (!d) return -1;
        struct dirent *e;
        int found = -1;
        while ((e = readdir(d))) {
            if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
            char path[64], cmd[256] = "";
            snprintf(path, sizeof(path), "/proc/%s/cmdline", e->d_name);
            FILE *f = fopen(path, "r");
            if (!f) continue;
            size_t n = fread(cmd, 1, sizeof(cmd) - 1, f);
            fclose(f);
            cmd[n] = 0;
            if (strstr(cmd, name)) { found = atoi(e->d_name); break; }
        }
        closedir(d);
        return found;
    }

public:
    paradise_driver() : pid(-1), screen_x(1260), screen_y(2720) {}
    ~paradise_driver() {}

    void initialize(pid_t target_pid) { pid = target_pid; }

    pid_t get_pid(const char *name) {
        return proc_find_pid(name);
    }

    uintptr_t get_module_base(const char *name) {
        if (pid <= 0 || name == nullptr || !name[0]) return 0;
        char path[64];
        snprintf(path, sizeof(path), "/proc/%d/maps", (int)pid);
        FILE *f = fopen(path, "r");
        if (!f) return 0;
        char line[1024];
        uintptr_t base = 0;
        while (fgets(line, sizeof(line), f)) {
            if (!strstr(line, name)) continue;
            uintptr_t s = 0, e = 0;
            if (sscanf(line, "%lx-%lx", (unsigned long *)&s,
                       (unsigned long *)&e) != 2) continue;
            if (!base || s < base) base = s;
        }
        fclose(f);
        return base;
    }

    bool gyro_update(float, float, uint32_t = 0, bool = true) { return false; }

    bool is_process_alive(pid_t check_pid, int *alive_out) {
        bool a = proc_stat_alive(check_pid);
        if (alive_out) *alive_out = a ? 1 : 0;
        return true;
    }

    bool hide_process(pid_t, bool) { return false; }
    bool hide_path(const char *, bool) { return false; }

    bool list_processes(uint8_t *bitmap, size_t bitmap_size,
                        size_t *process_count_out) {
        if (bitmap == nullptr || bitmap_size == 0) return false;
        memset(bitmap, 0, bitmap_size);
        DIR *d = opendir("/proc");
        if (!d) return false;
        struct dirent *e;
        size_t count = 0;
        while ((e = readdir(d))) {
            if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
            int p = atoi(e->d_name);
            if (p <= 0) continue;
            size_t bit = (size_t)p;
            if (bit / 8 < bitmap_size) {
                bitmap[bit / 8] |= (uint8_t)(1u << (bit % 8));
                count++;
            }
        }
        closedir(d);
        if (process_count_out) *process_count_out = count;
        return true;
    }

    uintptr_t get_main_thread_elf0(pid_t) { return 0; }
    uintptr_t get_thread_tpidr_el0(pid_t) { return 0; }
    bool get_thread_pacga_key(pid_t, uint64_t *, uint64_t *, uint32_t * = nullptr)
        { return false; }
    bool get_thread_pacia_key(pid_t, uint64_t *, uint64_t *, uint32_t * = nullptr)
        { return false; }
    bool bind_thread_pacga_key(pid_t, pid_t) { return false; }

    bool read(uintptr_t addr, void *buffer, size_t size) {
        if (pid <= 0 || buffer == nullptr || size == 0 ||
            size > 1024 * 1024) return false;
        struct rwmem_prctl_op op = { pid, (unsigned long)addr, buffer, size,
                                     RWMEM_KEY };
        long r = prctl(PRCTL_MEM_READ, (unsigned long)&op, 0, 0, 0);
        return r == (long)size;
    }

    bool write(uintptr_t addr, void *buffer, size_t size) {
        if (pid <= 0 || buffer == nullptr || size == 0 ||
            size > 1024 * 1024) return false;
        struct rwmem_prctl_op op = { pid, (unsigned long)addr, buffer, size,
                                     RWMEM_KEY };
        long r = prctl(PRCTL_MEM_WRITE, (unsigned long)&op, 0, 0, 0);
        return r == (long)size;
    }

    bool touch_init(int abs_screen_x, int abs_screen_y) {
        if (abs_screen_x <= 0 || abs_screen_y <= 0) return false;
        screen_x = abs_screen_x;
        screen_y = abs_screen_y;
        return true;
    }

    bool touch_down(int, int x, int y) { return touch_raw(x, y, 0); }
    bool touch_move(int, int x, int y) { return touch_raw(x, y, 1); }
    bool touch_up(int) { return touch_raw(0, 0, 2); }

    bool touch_event(uint32_t command, uint32_t x, uint32_t y, uint16_t) {
        int action = (command == 4) ? 2 : (command == 3 ? 1 : 0);
        return touch_raw((int)x, (int)y, action);
    }

    /* ---- 断点类: 当前 prctl 驱动未实现, 全部安全返回 ---- */
    bool hwbp_set(const paradise_bp_point_config *, size_t) { return false; }
    bool hwbp_remove() { return false; }
    bool hwbp_get_config(paradise_bp_config *) { return false; }
    bool hwbp_get_records(uint32_t, uint32_t, paradise_bp_record *,
                          uint32_t, uint32_t *) { return false; }
    bool hwbp_set_record(uint32_t, uint32_t, const paradise_bp_record *)
        { return false; }
    bool hwbp_clear_records(int32_t = -1) { return false; }
    bool ptebp_set(const paradise_bp_point_config *, size_t) { return false; }
    bool ptebp_remove() { return false; }
    bool ptebp_get_config(paradise_bp_config *) { return false; }
    bool ptebp_get_records(uint32_t, uint32_t, paradise_bp_record *,
                           uint32_t, uint32_t *) { return false; }
    bool ptebp_set_record(uint32_t, uint32_t, const paradise_bp_record *)
        { return false; }
    bool ptebp_clear_records(int32_t = -1) { return false; }
    bool ptebp_get_coord_samples(uint64_t, paradise_ptebp_coord_sample *,
                                 uint32_t, uint32_t *, uint64_t *)
        { return false; }
    bool clonebp_set(const paradise_bp_point_config *, size_t) { return false; }
    bool clonebp_remove() { return false; }
    bool clonebp_get_config(paradise_bp_config *) { return false; }
    bool clonebp_get_records(uint32_t, uint32_t, paradise_bp_record *,
                             uint32_t, uint32_t *) { return false; }
    bool clonebp_set_record(uint32_t, uint32_t, const paradise_bp_record *)
        { return false; }
    bool clonebp_clear_records(int32_t = -1) { return false; }

    template <typename T>
    T read(uintptr_t addr) {
        T res{};
        if (this->read(addr, &res, sizeof(T))) return res;
        return {};
    }

    template <typename T>
    bool write(uintptr_t addr, T value) {
        return this->write(addr, &value, sizeof(T));
    }

private:
    bool touch_raw(int x, int y, int action) {
        struct rwmem_touch_op op = { x, y, action, RWMEM_KEY };
        long r = prctl(PRCTL_TOUCH, (unsigned long)&op, 0, 0, 0);
        return r == 0;
    }
};

#endif /* PARADISE_API_H */
