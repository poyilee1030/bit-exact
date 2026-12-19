// docs/examples/step04/shift_demo.cpp — 第四章用：移位量 ≥ 32 在 C++ 是未定義行為。
//
// 用法：shift_demo 33
// 不開 sanitizer 時，x86 的移位指令自己只看低 5 位元，所以「剛好」得到 1 << 1 = 2；
// 開了 UBSan 就當場報錯。RISC-V 的 SLL 也只看低 5 位元，但那是規格寫的，模擬器要自己做 & 31。
#include <cstdint>
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    const uint32_t n = argc > 1 ? static_cast<uint32_t>(std::strtoul(argv[1], nullptr, 0)) : 33;
    const uint32_t x = 1;
    std::printf("1 << (%u & 31) = %u\n", n, x << (n & 31));  // 照規格：先遮成 0..31
    std::printf("1 << %u        = %u\n", n, x << n);         // 未定義行為
    return 0;
}
