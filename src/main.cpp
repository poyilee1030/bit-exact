// bitexact 命令列：目前只有 --version。之後的 Step 加入 run（Step 6）、npu-run（Step 13）等子命令。
//
// 結束碼：0 = 成功、2 = 用法錯誤。
#include <cstdio>
#include <string_view>

#include "bitexact/version.h"

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::printf("bitexact %.*s\n", static_cast<int>(bitexact::version().size()),
                    bitexact::version().data());
        return 0;
    }
    std::fprintf(stderr, "usage: bitexact --version\n");
    return 2;
}
