// docs/examples/step02/ub_demo.cpp — 第二章用來示範 UndefinedBehaviorSanitizer 的小程式。
//
// 兩件 C++ 的未定義行為（undefined behavior，UB），模擬器裡天天會碰到的那種：
//   1. 有號整數溢位：0x7FFFFFFF + 1
//   2. 移位量 >= 位元寬：x << 32
// 沒開 sanitizer 時程式照樣印出一個數字（「剛好對」或剛好錯），開了之後在出事的那一行停下來。
#include <cstdint>
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    // 從命令列讀值，避免編譯器在編譯期就把結果算掉。
    int32_t a = argc > 1 ? static_cast<int32_t>(std::strtol(argv[1], nullptr, 0)) : 0x7FFFFFFF;
    int shift = argc > 2 ? std::atoi(argv[2]) : 32;

    int32_t sum = a + 1;          // a = 0x7FFFFFFF 時有號溢位：UB
    uint32_t sh = 1u << shift;    // shift = 32 時移位量等於位元寬：UB
    std::printf("a + 1 = %d\n1u << %d = %u\n", sum, shift, sh);
    return 0;
}
