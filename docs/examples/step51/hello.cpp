// 第 51 章第 1 節：一般程式送一層給 NPU。層紀錄、輸入、正確答案從題目檔讀（scripts/cnn_layers.py，NumPy 算的）。
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include <cstdio>
#include <cstring>

#include "bitexact_npu.h"

int main() {
    // 第一題：16 個位元組的檔頭、48 個位元組的題目檔頭，然後是層紀錄 220、輸入 64、答案 512。
    static unsigned char file[4096];
    FILE* f = std::fopen("/cnn.bin", "rb");
    if (!f || std::fread(file, 1, sizeof file, f) < 860) return 1;
    const unsigned char *record = file + 64, *input = record + 220, *want = input + 64;

    int fd = open("/dev/bitexact-npu", O_RDWR);                       // 拿到一塊自己的緩衝區
    bitexact_npu_info info;
    if (fd < 0 || ioctl(fd, BITEXACT_NPU_IOC_INFO, &info) != 0) return 1;
    std::printf("NPU %u.%u, %u x %u MACs, buffer %u bytes\n", info.npu_version >> 8, info.npu_version & 0xFF, info.array_n, info.array_n, info.buffer_size);

    auto* buf = static_cast<unsigned char*>(mmap(nullptr, info.buffer_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
    if (buf == MAP_FAILED) return 1;
    std::memcpy(buf, record, 220);                                     // 直接寫進 NPU 看得到的記憶體
    std::memcpy(buf + 256, input, 64);

    bitexact_npu_run run{};                                            // 沒填的都是 0
    run.layer = 0, run.input = 256, run.output = 4096;
    run.in_h = 8, run.in_w = 8, run.in_c = 1, run.in_zero_point = -128;
    if (ioctl(fd, BITEXACT_NPU_IOC_RUN, &run) != 0) return std::perror("RUN"), 1;  // 睡到做完
    std::printf("error %u, output %u x %u x %u, %u cycles, %s\n", run.error, run.out_h, run.out_w, run.out_c, run.cycles,
                std::memcmp(buf + 4096, want, 512) == 0 ? "same as NumPy" : "WRONG");

    run.output = info.buffer_size - 1;                                 // 起點合法，寫下去會超出去
    int rc = ioctl(fd, BITEXACT_NPU_IOC_RUN, &run);
    std::printf("output at the last byte: ioctl %d, NPU error %u\n", rc, run.error);
    run.output = info.buffer_size;                                     // 起點就不合法
    if (ioctl(fd, BITEXACT_NPU_IOC_RUN, &run) != 0) std::perror("output past the end");
    return 0;
}
