// tlm/main.cpp — bitexact-tlm：SystemC／TLM 平台的執行檔（Phase 10）。
//
//   bitexact-tlm run <elf> [--max-insns N] [--trace FILE] [--stats]   參數、輸出、結束碼都和 bitexact run 相同
//   bitexact-tlm demo                                                 延遲線與計時器（Step 39）
//
// SystemC 的函式庫自己有 main()，它準備好排程器之後呼叫 sc_main()。
#include <systemc>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

#include "bitexact/cli.h"
#include "bitexact/elf.h"
#include "bitexact/stats.h"
#include "demo.h"
#include "platform.h"

// SC_THREAD 有自己的堆疊，AddressSanitizer 會誤判（決策 D84）：預設關掉那兩個檢查。沒有開 sanitizer 時沒有作用。
extern "C" const char* __asan_default_options() { return "detect_stack_use_after_return=0:detect_leaks=0"; }

namespace {
// SystemC 在 sc_main 之前印版權那幾行；要在它之前關掉，stderr 才會和 bitexact run 一樣。
const int kNoBanner = setenv("SYSTEMC_DISABLE_COPYRIGHT_MESSAGE", "1", 0);

int usage() {
    std::fprintf(stderr, "用法：bitexact-tlm run <elf> [--max-insns N] [--trace FILE] [--stats]\n"
                         "      bitexact-tlm demo\n");
    return 2;
}

int run(int argc, char** argv) {
    const std::string path = argv[2];
    uint64_t max_steps = 1'000'000;
    const char* trace_path = nullptr;
    bool stats = false;
    std::set<std::string> seen;
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        if (!seen.insert(a.substr(0, a.find('='))).second) return usage();  // 同一個選項給兩次
        if (a == "--stats") {
            stats = true;
        } else if (a == "--trace" && i + 1 < argc && *argv[i + 1] != '\0') {
            trace_path = argv[++i];
        } else if (a == "--max-insns" && i + 1 < argc) {
            const auto n = bitexact::parse_count(argv[++i]);
            if (!n) return usage();
            max_steps = *n;
        } else {
            return usage();
        }
    }
    std::unique_ptr<bitexact::tlm::Platform> platform;
    try {
        platform = std::make_unique<bitexact::tlm::Platform>("platform", bitexact::load_elf_file(path), stdout);
    } catch (const bitexact::ElfError& e) {
        std::fprintf(stderr, "無法載入 %s：%s\n", path.c_str(), e.what());
        return 2;
    }
    std::FILE* trace = trace_path ? std::fopen(trace_path, "w") : nullptr;
    if (trace_path && !trace) {
        std::fprintf(stderr, "無法寫入紀錄檔 %s\n", trace_path);
        return 2;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const bitexact::RunResult r = platform->run(max_steps, trace);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - t0;
    const bool trace_failed = trace && std::ferror(trace);
    if (trace && (std::fclose(trace) != 0 || trace_failed)) {
        std::fprintf(stderr, "寫入紀錄檔 %s 失敗\n", trace_path);
        return 2;
    }
    const int rc = bitexact::report_run(path, r, platform->hart().pc());
    if (rc != 2 && stats) std::fprintf(stderr, "%s\n", bitexact::format_stats({r.steps - r.waiting, elapsed.count()}).c_str());
    return rc;
}
}  // namespace

int sc_main(int argc, char** argv) {
    (void)kNoBanner;
    if (argc >= 3 && std::strcmp(argv[1], "run") == 0) return run(argc, argv);
    if (argc == 2 && std::strcmp(argv[1], "demo") == 0) return bitexact::tlm::run_demo();
    return usage();
}
