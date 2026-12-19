// bitexact 命令列：目前只有 --version。之後的 Step 加入 run（Step 6）、npu-run（Step 13）等子命令。
//
// 結束碼：0 = 成功、2 = 用法錯誤。
#include <cstdio>
#include <string_view>

#include "bitexact/version.h"

int main(int argc, char** argv) {
    // argv[1] 是 char*；直接寫 argv[1] == "--version" 比的是兩個指標的位址，永遠不相等。
    // 包成 std::string_view 之後，== 比的是內容。
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        // string_view 不保證結尾有 '\0'，所以不能用 %s；%.*s 照給定的長度印。
        std::printf("bitexact %.*s\n", static_cast<int>(bitexact::version().size()),
                    bitexact::version().data());
        return 0;
    }
    std::fprintf(stderr, "usage: bitexact --version\n");
    return 2;
}
