// tlm/main.cpp — bitexact-tlm：SystemC／TLM 平台的執行檔（Phase 10）。
//
//   bitexact-tlm run <elf> [--max-insns N] [--trace FILE] [--stats] [--npu-model=cycle|functional|rtl] [--quantum Q]
//                    [--bus=lt|at] [--bus-policy=fixed|rr] [--bus-width=4|8|16]
//       參數、輸出、結束碼都和 bitexact run 相同；多一個 --quantum（Step 41）：核心每走 Q 步才和別人對時（預設 1）
//       --bus=at（Step 42）：核心與 NPU 的 DMA 搶匯流排（docs/bus-spec.md）；後兩個選項只配它
//   bitexact-tlm demo    延遲線與計時器（Step 39）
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
#ifdef BITEXACT_HAVE_RTL
#include "bitexact/npu/rtl_engine.h"
#endif

// SC_THREAD 有自己的堆疊，AddressSanitizer 會誤判（決策 D84）：預設關掉那兩個檢查。沒有開 sanitizer 時沒有作用。
extern "C" const char* __asan_default_options() { return "detect_stack_use_after_return=0:detect_leaks=0"; }

namespace {
// SystemC 在 sc_main 之前印版權那幾行；要在它之前關掉，stderr 才會和 bitexact run 一樣。
const int kNoBanner = setenv("SYSTEMC_DISABLE_COPYRIGHT_MESSAGE", "1", 0);

constexpr uint64_t kMaxQuantum = 1'000'000;  // 再大就沒有意義：中斷要晚 10 ms 才看得到

int usage() {
    std::fprintf(stderr, "用法：bitexact-tlm run <elf> [--max-insns N] [--trace FILE] [--stats]\n"
                         "                          [--npu-model=cycle|functional|rtl] [--quantum Q]\n"
                         "                          [--bus=lt|at [--bus-policy=fixed|rr] [--bus-width=4|8|16]]\n"
                         "      bitexact-tlm demo\n");
    return 2;
}

void print_bus(const bitexact::tlm::ArbiterTlm& bus, uint64_t cycles) {
    const bitexact::tlm::MasterStats m[2] = {bus.stats(0), bus.stats(1)};
    std::fprintf(stderr, "STATS    匯流排：%llu 個週期，忙 %.2f %%\n", static_cast<unsigned long long>(cycles),
                 100.0 * static_cast<double>(m[0].busy + m[1].busy) / static_cast<double>(cycles));
    for (int i = 0; i < 2; ++i)
        std::fprintf(stderr, "STATS      %s：%llu 筆、佔 %llu 個週期、等了 %llu 個週期（最久一次 %llu）\n", i == 0 ? "核心" : "DMA ",
                     static_cast<unsigned long long>(m[i].count), static_cast<unsigned long long>(m[i].busy),
                     static_cast<unsigned long long>(m[i].wait), static_cast<unsigned long long>(m[i].max_wait));
}

int run(int argc, char** argv) {
    const std::string path = argv[2];
    uint64_t max_steps = 1'000'000;
    const char* trace_path = nullptr;
    bool stats = false;
    std::set<std::string> seen;
    using Mode = bitexact::npu::NpuDevice::Mode;
    bitexact::tlm::Platform::Config cfg;
    cfg.console = stdout;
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
        } else if (a == "--quantum" && i + 1 < argc) {
            const auto q = bitexact::parse_count(argv[++i]);
            if (!q || *q == 0 || *q > kMaxQuantum) return usage();
            cfg.quantum = *q;
        } else if (a == "--npu-model=cycle") {
            cfg.npu_mode = Mode::Cycle;
        } else if (a == "--npu-model=functional") {
            cfg.npu_mode = Mode::Functional;
        } else if (a == "--npu-model=rtl") {
            cfg.npu_mode = Mode::Rtl;
        } else if (a == "--bus=lt" || a == "--bus=at") {
            cfg.arbitrate = a == "--bus=at";
        } else if (a == "--bus-policy=fixed" || a == "--bus-policy=rr") {
            cfg.policy = a == "--bus-policy=rr" ? bitexact::tlm::BusPolicy::RoundRobin : bitexact::tlm::BusPolicy::Fixed;
        } else if (a == "--bus-width=4" || a == "--bus-width=8" || a == "--bus-width=16") {
            cfg.bus_width = static_cast<uint32_t>(std::atoi(a.c_str() + 12));
        } else {
            return usage();
        }
    }
    if (!cfg.arbitrate && (seen.count("--bus-policy") || seen.count("--bus-width"))) return usage();
    if (cfg.arbitrate && (cfg.quantum != 1 || cfg.npu_mode != Mode::Cycle)) {
        std::fprintf(stderr, "--bus=at：每一筆存取都要排隊，所以不能配 --quantum；NPU 只能用 cycle 模型"
                             "（rtl 自己走時脈，functional 沒有搬運的時間）\n");
        return 2;
    }
    std::unique_ptr<bitexact::npu::LayerEngine> engine;  // 活得比 platform 久
    if (cfg.npu_mode == Mode::Rtl) {
#ifdef BITEXACT_HAVE_RTL
        engine = std::make_unique<bitexact::npu::RtlEngine>();
        cfg.npu_engine = engine.get();
#else
        std::fprintf(stderr, "--npu-model=rtl：這個執行檔沒有編進 RTL（建置時用了 -DBITEXACT_RTL=OFF）\n");
        return 2;
#endif
    }
    std::unique_ptr<bitexact::tlm::Platform> platform;
    try {
        platform = std::make_unique<bitexact::tlm::Platform>("platform", bitexact::load_elf_file(path), cfg);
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
    if (rc != 2 && stats) {
        std::fprintf(stderr, "%s\n", bitexact::format_stats({r.steps - r.waiting, elapsed.count()}).c_str());
        if (r.waiting) std::fprintf(stderr, "STATS    停在 wfi %llu 步\n", static_cast<unsigned long long>(r.waiting));
        const bitexact::tlm::IrqLatency& l = platform->irq_latency();
        if (const bitexact::tlm::ArbiterTlm* bus = platform->arbiter()) print_bus(*bus, platform->cycles());
        const char* unit = cfg.arbitrate ? "個週期" : "步";  // 搶匯流排時一步可能不只一個週期
        if (l.count) std::fprintf(stderr, "STATS    中斷線拉起 %llu 次，到進 trap 平均 %.1f %s、最多 %llu %s\n",
                                  static_cast<unsigned long long>(l.count), static_cast<double>(l.total) / static_cast<double>(l.count), unit,
                                  static_cast<unsigned long long>(l.max), unit);
    }
    return rc;
}
}  // namespace

int sc_main(int argc, char** argv) {
    (void)kNoBanner;
    if (argc >= 3 && std::strcmp(argv[1], "run") == 0) return run(argc, argv);
    if (argc == 2 && std::strcmp(argv[1], "demo") == 0) return bitexact::tlm::run_demo();
    return usage();
}
