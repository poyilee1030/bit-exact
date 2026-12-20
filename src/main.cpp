// bitexact 命令列。
//
//   bitexact --version
//   bitexact run <elf> [--max-insns N]    載入 ELF、跑到 tohost 有結果
//
// run 的結束碼：0 = 通過；1 = 失敗、逾時或不支援的 tohost 值；2 = 用法錯誤或載入失敗。
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include "bitexact/elf.h"
#include "bitexact/system.h"
#include "bitexact/version.h"

namespace {

constexpr uint64_t kDefaultMaxInsns = 1'000'000;

int usage() {
    std::fprintf(stderr,
                 "用法：bitexact --version\n"
                 "      bitexact run <elf> [--max-insns N]\n");
    return 2;
}

// 失敗、逾時時印出第一次 trap：程式在設好 mtvec 之前出事，之後的 trap 會蓋掉原因。
void print_first_trap(const bitexact::RunResult& r) {
    if (!r.first_trap) return;
    std::printf("  第一次 trap：pc=0x%08x mcause=%u mtval=0x%08x\n", r.first_trap_pc,
                r.first_trap->cause, r.first_trap->tval);
}

int run(const std::string& path, uint64_t max_insns) {
    using Outcome = bitexact::RunResult::Outcome;
    bitexact::System sys;
    try {
        sys.load(bitexact::load_elf_file(path));
    } catch (const bitexact::ElfError& e) {
        std::fprintf(stderr, "無法載入 %s：%s\n", path.c_str(), e.what());
        return 2;
    }
    const bitexact::RunResult r = sys.run(max_insns);
    const auto steps = static_cast<unsigned long long>(r.steps);
    switch (r.outcome) {
        case Outcome::Passed:
            std::printf("PASS     %s（%llu 步）\n", path.c_str(), steps);
            return 0;
        case Outcome::Failed:
            std::printf("FAIL     %s：第 %u 項（tohost = %u，%llu 步）\n", path.c_str(),
                        r.test_number, r.tohost_value, steps);
            break;
        case Outcome::Unsupported:
            std::printf("FAIL     %s：tohost 寫入不支援的值 0x%08x（%llu 步）\n", path.c_str(),
                        r.tohost_value, steps);
            break;
        case Outcome::Timeout:
            std::printf("TIMEOUT  %s：跑了 %llu 步還沒寫 tohost\n", path.c_str(), steps);
            break;
    }
    print_first_trap(r);
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    // argv[1] 是 char*；直接寫 argv[1] == "--version" 比的是兩個指標的位址，永遠不相等。
    // 包成 std::string_view 之後，== 比的是內容。
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        // string_view 不保證結尾有 '\0'，所以不能用 %s；%.*s 照給定的長度印。
        std::printf("bitexact %.*s\n", static_cast<int>(bitexact::version().size()),
                    bitexact::version().data());
        return 0;
    }
    if (argc >= 3 && std::string_view(argv[1]) == "run") {
        uint64_t max_insns = kDefaultMaxInsns;
        if (argc == 5 && std::string_view(argv[3]) == "--max-insns") {
            char* end = nullptr;
            max_insns = std::strtoull(argv[4], &end, 10);
            if (*argv[4] == '\0' || *end != '\0' || max_insns == 0) return usage();
        } else if (argc != 3) {
            return usage();
        }
        return run(argv[2], max_insns);
    }
    return usage();
}
