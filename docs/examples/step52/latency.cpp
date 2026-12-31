// 第 52 章第 4 節：一次呼叫的時間花在哪裡。一段一段往裡面走，每一種做 2000 次取中位數。
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

#include "bitexact_npu.h"

template <typename F>
double median_us(F call) {
    std::vector<double> t(2000);
    for (double& x : t) {
        const auto start = std::chrono::steady_clock::now();
        call();
        x = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    }
    std::ranges::nth_element(t, t.begin() + 1000);
    return t[1000];
}

int main() {
    const int fd = open("/dev/bitexact-npu", O_RDWR);
    bitexact_npu_info info;
    bitexact_npu_run bad{}, refused{};
    bad.flags = 1;  // 驅動看一眼就拒絕；refused 的層紀錄是全 0，NPU 在第 4 個週期說種類不認得
    std::printf("getppid                          %6.2f us\n", median_us([] { getppid(); }));
    std::printf("ioctl INFO                       %6.2f us\n", median_us([&] { ioctl(fd, BITEXACT_NPU_IOC_INFO, &info); }));
    std::printf("ioctl RUN, refused by the driver %6.2f us\n", median_us([&] { ioctl(fd, BITEXACT_NPU_IOC_RUN, &bad); }));
    std::printf("ioctl RUN, refused by the NPU    %6.2f us\n", median_us([&] { ioctl(fd, BITEXACT_NPU_IOC_RUN, &refused); }));
    return refused.error == 2 ? 0 : 1;
}
