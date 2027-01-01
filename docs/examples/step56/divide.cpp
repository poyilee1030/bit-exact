// docs/examples/step56/divide.cpp — 第 56 章：把 rtl/avg_div.sv 的做法翻成 C++，一圈就是一個週期。
// 用法：g++ -O2 docs/examples/step56/divide.cpp -o /tmp/divide && /tmp/divide -350 4
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    const int sum = argc > 1 ? std::atoi(argv[1]) : -350, count = argc > 2 ? std::atoi(argv[2]) : 4;
    if (count < 1 || sum < -128 * count || sum > 127 * count) {
        std::fprintf(stderr, "用法：divide <總和> <個數>（總和在 −128 × 個數 到 127 × 個數 之間）\n");
        return 2;
    }
    unsigned work = static_cast<unsigned>(std::abs(sum) + count / 2);  // 正反器 work_q 裡的東西
    const auto n = static_cast<unsigned>(count);
    for (int step = 0; step < 8; ++step) {  // 硬體：一圈一個週期，電路只有一份
        const unsigned top = work >> 7;
        const bool fits = top >= n;  // 減得了，這一位就是 1
        const unsigned rest = fits ? top - n : top;
        work = (rest << 8) | ((work & 0x7F) << 1) | (fits ? 1u : 0u);  // 整個左移一位，商從右邊補進來
        std::printf("週期 %d：剩下的 %3u %s %u → 商的這一位 %d\n", step, top, fits ? "≥" : "<", n, fits);
    }
    const int q = static_cast<int>(work & 0xFF);
    std::printf("商 %d，放回正負號：%d\n", q, sum < 0 ? -q : q);
}
