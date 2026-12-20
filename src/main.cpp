// bitexact 命令列。
//
//   bitexact --version
//   bitexact run <elf> [--max-insns N] [--trace FILE] [--stats] [--no-decode-cache]
//                                                       載入 ELF、跑到 tohost 有結果
//
// --trace：每條退休的指令寫一行紀錄到 FILE（格式和 Spike 的 --log-commits 相同，trace.h）。
// --stats：結果之後多印指令數、秒數、MIPS 與解碼快取的命中次數（stats.h；scripts/bench.sh 用它量速度）。
// --no-decode-cache：關掉解碼快取（量「沒有快取」的速度、懷疑快取時對照用）。
//
// run 的結束碼：0 = 通過；1 = 失敗、逾時或不支援的 tohost 值；2 = 用法錯誤或載入失敗。
// 程式寫到 console（0x10000000）的字印到 stdout；結果（PASS／FAIL…）印到 stderr。
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

#include "bitexact/elf.h"
#include "bitexact/stats.h"
#include "bitexact/system.h"
#include "bitexact/version.h"

namespace {

constexpr uint64_t kDefaultMaxInsns = 1'000'000;

int usage() {
    std::fprintf(stderr,
                 "用法：bitexact --version\n"
                 "      bitexact run <elf> [--max-insns N] [--trace FILE] [--stats] [--no-decode-cache]\n");
    return 2;
}

void print_trap(const char* label, uint32_t pc, const bitexact::StepResult& t) {
    std::fprintf(stderr, "  %s trap：pc=0x%08x mcause=%u mtval=0x%08x\n", label, pc, t.cause,
                 t.tval);
}

// 失敗、逾時時印出第一次與最後一次 trap。第一次：程式在設好 mtvec 之前出事，之後的 trap 會蓋掉
// 原因。最後一次：程式自己的處理程式接手之後的事（riscv-tests 的第一次多半是開機時的 CSR 試探）。
void print_traps(const bitexact::RunResult& r) {
    if (!r.first_trap) return;
    print_trap("第一次", r.first_trap_pc, *r.first_trap);
    if (r.last_trap_pc != r.first_trap_pc || r.last_trap->cause != r.first_trap->cause)
        print_trap("最後一次", r.last_trap_pc, *r.last_trap);
}

// 只收十進位數字：strtoull 會接受前面的空白、'+'、'-'（"-1" 變成 2^64 - 1），所以先自己檢查。
std::optional<uint64_t> parse_count(const char* s) {
    if (*s < '0' || *s > '9') return std::nullopt;
    errno = 0;
    char* end = nullptr;
    const uint64_t v = std::strtoull(s, &end, 10);
    if (*end != '\0' || errno == ERANGE || v == 0) return std::nullopt;
    return v;
}

int run(const std::string& path, uint64_t max_insns, const char* trace_path, bool stats,
        bool decode_cache) {
    using Outcome = bitexact::RunResult::Outcome;
    // console 的輸出（程式印的字）走 stdout；PASS／FAIL 這些狀態走 stderr，兩者不混（D20）。
    bitexact::System sys(16u << 20, stdout);
    sys.hart().set_decode_cache(decode_cache);
    try {
        sys.load(bitexact::load_elf_file(path));
    } catch (const bitexact::ElfError& e) {
        std::fprintf(stderr, "無法載入 %s：%s\n", path.c_str(), e.what());
        return 2;
    }
    std::FILE* trace = nullptr;
    if (trace_path) {
        trace = std::fopen(trace_path, "w");
        if (!trace) {
            std::fprintf(stderr, "無法寫入紀錄檔 %s\n", trace_path);
            return 2;
        }
    }
    // 只計 run：載入 ELF、配置 RAM 不算在模擬速度裡。
    const auto t0 = std::chrono::steady_clock::now();
    const bitexact::RunResult r = sys.run(max_insns, trace);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - t0;
    // fprintf 失敗會留下錯誤旗標；fclose 只回報最後一次寫出。兩個都要看，不然截斷的紀錄看起來像分歧。
    const bool trace_failed = trace && std::ferror(trace);
    if (trace && (std::fclose(trace) != 0 || trace_failed)) {
        std::fprintf(stderr, "寫入紀錄檔 %s 失敗\n", trace_path);
        return 2;
    }
    const auto steps = static_cast<unsigned long long>(r.steps);
    std::fflush(stdout);  // 程式印的字先出去，結果那一行才接在後面（同一個終端機時順序才對）
    // 程式印的字寫不出去（磁碟滿、/dev/full）時不能報 PASS：拿去比對的就是這些輸出。
    if (std::ferror(stdout)) {
        std::fprintf(stderr, "寫入程式的輸出（stdout）失敗\n");
        return 2;
    }
    int rc = 1;
    switch (r.outcome) {
        case Outcome::Passed:
            std::fprintf(stderr, "PASS     %s（%llu 步）\n", path.c_str(), steps);
            rc = 0;
            break;
        case Outcome::Failed:
            std::fprintf(stderr, "FAIL     %s：第 %u 項（tohost = %u，%llu 步）\n", path.c_str(),
                         r.test_number, r.tohost_value, steps);
            break;
        case Outcome::Unsupported:
            std::fprintf(stderr, "FAIL     %s：tohost 寫入不支援的值 0x%08x（%llu 步）\n",
                         path.c_str(), r.tohost_value, steps);
            break;
        case Outcome::Timeout:
            std::fprintf(stderr, "TIMEOUT  %s：跑了 %llu 步還沒寫 tohost\n", path.c_str(), steps);
            break;
    }
    if (rc != 0) print_traps(r);
    if (stats) {
        std::fprintf(stderr, "%s\n", bitexact::format_stats({r.steps, elapsed.count()}).c_str());
        // 寫逐指令紀錄比模擬本身慢得多：這時的 MIPS 不是模擬速度。
        if (trace_path) std::fprintf(stderr, "STATS    （同時寫了 --trace：時間包含寫逐指令紀錄，不代表模擬速度）\n");
        const bitexact::Hart& h = sys.hart();
        std::fprintf(stderr, "%s\n",
                     bitexact::format_cache_stats(h.decode_cache_hits(), h.decode_cache_misses()).c_str());
    }
    return rc;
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
        const char* trace_path = nullptr;
        // 選項是「名字 值」兩個一組（--stats、--no-decode-cache 只有名字），順序不拘；
        // 同一個選項給兩次算用法錯誤。
        bool seen_max = false;
        bool stats = false;
        bool no_cache = false;
        for (int i = 3; i < argc; i += 2) {
            const std::string_view opt = argv[i];
            // 不帶值的選項：只吃一個參數。
            if ((opt == "--stats" && !stats) || (opt == "--no-decode-cache" && !no_cache)) {
                (opt == "--stats" ? stats : no_cache) = true;
                --i;
                continue;
            }
            if (i + 1 >= argc) return usage();
            if (opt == "--max-insns" && !seen_max) {
                const std::optional<uint64_t> n = parse_count(argv[i + 1]);
                if (!n) return usage();
                max_insns = *n;
                seen_max = true;
            } else if (opt == "--trace" && !trace_path && *argv[i + 1] != '\0') {
                trace_path = argv[i + 1];
            } else {
                return usage();
            }
        }
        return run(argv[2], max_insns, trace_path, stats, !no_cache);
    }
    return usage();
}
