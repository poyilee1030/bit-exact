#include "bitexact/cli.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>

namespace bitexact {

namespace {
void print_trap(const char* label, uint32_t pc, const StepResult& t) {
    std::fprintf(stderr, "  %s trap：pc=0x%08x mcause=%u mtval=0x%08x\n", label, pc, t.cause,
                 t.tval);
}

// 失敗、逾時時印出第一次與最後一次 trap。第一次：程式在設好 mtvec 之前出事，之後的 trap 會蓋掉
// 原因。最後一次：程式自己的處理程式接手之後的事（riscv-tests 的第一次多半是開機時的 CSR 試探）。
// 這兩個只算例外；中斷（Step 18）是正常的事，另外印次數。
void print_traps(const RunResult& r) {
    if (r.first_trap) {
        print_trap("第一次", r.first_trap_pc, *r.first_trap);
        if (r.last_trap_pc != r.first_trap_pc || r.last_trap->cause != r.first_trap->cause)
            print_trap("最後一次", r.last_trap_pc, *r.last_trap);
    }
    if (r.interrupts)
        std::fprintf(stderr, "  中斷 %llu 次（不算在 trap 裡）\n", static_cast<unsigned long long>(r.interrupts));
}
}  // namespace

std::optional<uint64_t> parse_count(const char* s) {
    if (*s < '0' || *s > '9') return std::nullopt;
    errno = 0;
    char* end = nullptr;
    const uint64_t v = std::strtoull(s, &end, 10);
    if (*end != '\0' || errno == ERANGE || v == 0) return std::nullopt;
    return v;
}

int report_run(const std::string& path, const RunResult& r, uint32_t pc) {
    using Outcome = RunResult::Outcome;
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
            if (r.ended_waiting)
                std::fprintf(stderr, "  停在 wfi（pc=0x%08x），步數用完時還沒有致能的中斷進來\n", pc);
            break;
    }
    if (rc != 0) print_traps(r);
    return rc;
}

}  // namespace bitexact
