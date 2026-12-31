// linux/tests/npu_client.h — 在客體裡測 /dev/bitexact-npu 的程式共用的部分（uapi_test.cpp、stress.cpp）。
// 直接用 ioctl，不經過 linux/lib 的 NpuSession：測的是約定，也要能送出故意寫錯的參數。
#pragma once

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "bitexact/npu/regs.h"  // NPU_ERR_*
#include "bitexact_npu.h"

constexpr size_t kSize = 256 * 1024;
inline int failures = 0;

inline void check(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    std::fflush(stdout);
    failures += !ok;
}

// 開檔、對應，離開時還回去。
struct Device {
    int fd = open("/dev/bitexact-npu", O_RDWR);
    uint8_t* buf = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
    Device() {
        if (fd < 0 || buf == MAP_FAILED) {
            std::printf("FAIL  cannot open or map /dev/bitexact-npu: %s\n", std::strerror(errno));
            std::exit(1);
        }
    }
    ~Device() {
        munmap(buf, kSize);
        close(fd);
    }
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
};

struct Question {
    uint32_t seed, in_h, in_w, in_c, in_zp, out_h, out_w, out_c, cycles, overflow, record_size, input_size;
    std::vector<uint8_t> record, input, want;
};

// 題目檔（BXRL）：格式見 test/tools/dump_random_layers.cpp。讀壞了就是空的。
inline std::vector<Question> read_questions(const char* path) {
    std::vector<Question> questions;
    std::ifstream f(path, std::ios::binary);
    const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    size_t pos = 16;
    while (pos + 48 <= b.size()) {
        Question q{};
        std::memcpy(&q.seed, b.data() + pos, 48);  // 12 個連續的整數
        pos += 48;
        auto take = [&](size_t n) {
            const auto p = b.begin() + static_cast<std::ptrdiff_t>(pos);
            pos += n;
            return pos <= b.size() ? std::vector<uint8_t>(p, p + static_cast<std::ptrdiff_t>(n)) : std::vector<uint8_t>();
        };
        q.record = take(q.record_size);
        q.input = take(q.input_size);
        q.want = take(size_t{q.out_h} * q.out_w * q.out_c);
        questions.push_back(q);
    }
    if (pos != b.size()) questions.clear();
    return questions;
}

// 把一題放進緩衝區，回傳填好的參數。三樣東西照順序排，每一樣從 64 的倍數開始。
inline bitexact_npu_run put(const Device& d, const Question& q) {
    bitexact_npu_run run{};
    run.input = (q.record_size + 63) / 64 * 64;
    run.output = (run.input + q.input_size + 63) / 64 * 64;
    run.in_h = q.in_h, run.in_w = q.in_w, run.in_c = q.in_c;
    run.in_zero_point = static_cast<int32_t>(q.in_zp);
    std::copy(q.record.begin(), q.record.end(), d.buf + run.layer);
    std::copy(q.input.begin(), q.input.end(), d.buf + run.input);
    std::memset(d.buf + run.output, 0x5A, q.want.size());
    return run;
}

// 送出一層。回傳 0 或 errno。
inline int submit(int fd, bitexact_npu_run* run) { return ioctl(fd, BITEXACT_NPU_IOC_RUN, run) == 0 ? 0 : errno; }

inline bool right(const Device& d, const bitexact_npu_run& run, const Question& q) {
    if (q.overflow) return run.error == NPU_ERR_OVERFLOW && run.cycles == q.cycles;  // 溢位的層沒有答案可比
    return run.error == 0 && run.out_h == q.out_h && run.out_w == q.out_w && run.out_c == q.out_c && run.cycles == q.cycles &&
           std::equal(q.want.begin(), q.want.end(), d.buf + run.output);
}

inline bool solve(const Device& d, const Question& q) {
    bitexact_npu_run run = put(d, q);
    return submit(d.fd, &run) == 0 && right(d, run, q);
}
