/*
 * diag_read.c — 用户态读取内核诊断环形缓冲（root 跑，一次读取全量时间线）
 * 编译: aarch64-linux-android 或 NDK clang
 *   <ndk>/bin/clang -O2 -static -o diag_read diag_read.c
 * 用法: ./diag_read [dump|clear|scan PID|mode PID on/off|event TYPE A B C D]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/syscall.h>

#define RWMEM_KEY 0x52574d454d5f4b59ULL
#define PRCTL_DIAG_READ   0x4D444701ULL
#define PRCTL_DIAG_CLEAR  0x4D444702ULL
#define PRCTL_DIAG_EVENT  0x4D444703ULL
#define PRCTL_DIAG_MODE   0x4D444704ULL
#define PRCTL_DIAG_SCAN   0x4D444705ULL
#define PRCTL_DRAW        0x4D445201ULL

#define RW_DIAG_RING 512

struct rw_diag_rec {
	uint64_t ts;
	uint32_t type;
	uint32_t pid;
	uint32_t a, b;
	uint32_t c, d;
};

static const char *typestr(uint32_t t)
{
	switch (t) {
	case 0xE0000001: return "EVENT";
	case 0xE0000002: return "CONNECT";
	case 0xE0000003: return "SEND";
	case 0xE0000004: return "RECV";
	case 0xE0000005: return "SCAN_VMA";
	case 0xE0000006: return "SCAN_PTE";
	case 0xE0000007: return "MARK";
	default: return "?";
	}
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s dump|clear|scan PID|mode PID 0/1|event TYPE A B C D\n", argv[0]);
		return 1;
	}

	if (!strcmp(argv[1], "dump")) {
		struct rw_diag_rec ring[RW_DIAG_RING];
		struct { uint64_t key; void *buf; uint32_t size; } op = {
			.key = RWMEM_KEY, .buf = ring, .size = sizeof(ring) };
		long n = syscall(__NR_prctl, PRCTL_DIAG_READ, &op);
		if (n < 0) { perror("diag_read"); return 1; }
		for (int i = 0; i < RW_DIAG_RING; i++) {
			if (!ring[i].ts) continue;
			printf("%llu %-9s pid=%u a=%08x b=%08x c=%08x d=%08x\n",
				(unsigned long long)ring[i].ts / 1000000ULL,
				typestr(ring[i].type), ring[i].pid,
				ring[i].a, ring[i].b, ring[i].c, ring[i].d);
		}
		return 0;
	}

	if (!strcmp(argv[1], "clear")) {
		uint64_t key = RWMEM_KEY;
		long r = syscall(__NR_prctl, PRCTL_DIAG_CLEAR, &key);
		if (r < 0) perror("clear");
		return r < 0;
	}

	if (!strcmp(argv[1], "scan") && argc >= 3) {
		struct { uint64_t key; pid_t pid; int on; } op = {
			.key = RWMEM_KEY, .pid = atoi(argv[2]), .on = 0 };
		long r = syscall(__NR_prctl, PRCTL_DIAG_SCAN, &op);
		if (r < 0) perror("scan");
		return r < 0;
	}

	if (!strcmp(argv[1], "mode") && argc >= 4) {
		struct { uint64_t key; pid_t pid; int on; } op = {
			.key = RWMEM_KEY, .pid = atoi(argv[2]), .on = atoi(argv[3]) };
		long r = syscall(__NR_prctl, PRCTL_DIAG_MODE, &op);
		if (r < 0) perror("mode");
		return r < 0;
	}

	if (!strcmp(argv[1], "draw") && argc >= 3) {
		long r = syscall(__NR_prctl, PRCTL_DRAW, atoi(argv[2]), 0, 0, 0);
		if (r < 0) perror("draw");
		printf("draw=%s rc=%ld\n", atoi(argv[2]) ? "ON" : "OFF", r);
		return r < 0;
	}

	if (!strcmp(argv[1], "event") && argc >= 7) {
		struct { uint64_t key; uint32_t type, a, b, c, d; } op = {
			.key = RWMEM_KEY, .type = 0xE0000001u,
			.a = (uint32_t)strtoul(argv[2], 0, 0),
			.b = (uint32_t)strtoul(argv[3], 0, 0),
			.c = (uint32_t)strtoul(argv[4], 0, 0),
			.d = (uint32_t)strtoul(argv[5], 0, 0) };
		long r = syscall(__NR_prctl, PRCTL_DIAG_EVENT, &op);
		if (r < 0) perror("event");
		return r < 0;
	}

	fprintf(stderr, "bad cmd\n");
	return 1;
}
