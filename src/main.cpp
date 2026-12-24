// bitexact 命令列。
//
//   bitexact --version
//   bitexact run <elf> [--max-insns N] [--trace FILE] [--stats] [--no-decode-cache] [--npu-model=cycle|functional|rtl]
//                    [--cpu-model=pipeline [--no-forwarding] [--branch-predictor=none|bht|btb] [--pipeline-view A:B]]
//                                                       載入 ELF、跑到 tohost 有結果
//   bitexact npu-run <model> <images> [--count N] [--dump FILE] [--npu-model=functional|cycle|rtl]
//                    [--npu-buffers=I,W,O] [--csv FILE]
//   bitexact npu-run <model> <images> --explain I,L,Y,X,C [--npu-model=…] [--npu-buffers=…]
//                                                       第 I 張、第 L 層、輸出座標 (Y, X, C) 怎麼算出來（Step 19）
//                                                       用 C-Model 跑量化模型（docs/model-format.md）
//
// --trace：每條退休的指令寫一行紀錄到 FILE（格式和 Spike 的 --log-commits 相同，trace.h）。
// --stats：結果之後多印指令數、秒數、MIPS 與解碼快取的命中次數（stats.h；scripts/bench.sh 用它量速度）。
// --no-decode-cache：關掉解碼快取（量「沒有快取」的速度、懷疑快取時對照用）。
// --cpu-model=pipeline：同一串指令再走一次五級管線（docs/cpu-timing-spec.md），多印週期數、CPI 與停頓的原因。
//   只看不改：執行的結果、--trace 的內容都和沒開時相同；NPU 的時間也還是照「一步一個週期」。
// --no-forwarding：關掉 forwarding（規格 4.1），對照用。
// --branch-predictor=：猜跳躍的作法（規格 4.6），預設 none（一律猜不跳）。
// --pipeline-view A:B：再印第 A 到 B 條的管線圖（從 1 數，最多 200 條；例外也佔一條）。
// run 的 --npu-model：匯流排上 NPU（0x1001_0000）用哪個模型；預設 cycle（架構模型），functional 固定 16 個週期完成，
// rtl 是 Verilator 編出來的 SystemVerilog（Step 26；建置時關掉 BITEXACT_RTL 就沒有），放不進緩衝區的層拒收、不切塊。
//
// npu-run：每張影像跑完整個模型，預測 = 最後一層輸出最大的那個通道（同分取小的），印出答對幾張。
// --dump：每張、每一層的輸出（和累加器）寫到 FILE，給 scripts/e2e_compare.py 和 NumPy 逐層比對。
// --npu-model=cycle：改用 NPU 的架構模型（mac_array.h，docs/npu-spec.md）一個週期一個週期地算，
//   結果要和預設的功能模型逐位元相同；另外印出每張的週期數與每一層的塊數、計算、搬運、等待、流量、利用率。
// --npu-buffers=I,W,O：IBUF、WBUF、OBUF 的位元組數（預設各 8192）；放不下的層照規格第 8 節切塊。只配 cycle。
// --csv FILE：每一層的統計寫成 CSV（scripts/report_npu.py 讀它和規格的公式比）。只配 cycle。
// npu-run 的結束碼：0 = 跑完；2 = 用法錯誤、檔案讀不了、格式不對、累加器超出 int32，
//   或（--npu-model=cycle）某一層放不進 NPU 的緩衝區（NPU_ERR_TOO_LARGE，訊息附錯誤碼）。
//
// run 的結束碼：0 = 通過；1 = 失敗、逾時或不支援的 tohost 值；2 = 用法錯誤或載入失敗。
// 程式寫到 console（0x10000000）的字印到 stdout；結果（PASS／FAIL…）印到 stderr。
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "bitexact/elf.h"
#include "bitexact/npu/device.h"
#include "bitexact/npu/explain.h"
#include "bitexact/npu/mac_array.h"
#include "bitexact/npu/model.h"
#ifdef BITEXACT_HAVE_RTL
#include "bitexact/npu/rtl_engine.h"
#endif
#include "bitexact/pipeline.h"
#include "bitexact/stats.h"
#include "bitexact/system.h"
#include "bitexact/version.h"

namespace {

constexpr uint64_t kDefaultMaxInsns = 1'000'000;

int usage() {
    std::fprintf(stderr,
                 "用法：bitexact --version\n"
                 "      bitexact run <elf> [--max-insns N] [--trace FILE] [--stats] [--no-decode-cache]\n"
                 "                   [--npu-model=cycle|functional|rtl] [--cpu-model=pipeline [--no-forwarding]\n"
                 "                   [--branch-predictor=none|bht|btb] [--pipeline-view A:B]]\n"
                 "      bitexact npu-run <model> <images> [--count N] [--dump FILE] [--npu-model=functional|cycle|rtl]\n"
                 "                       [--npu-buffers=I,W,O] [--csv FILE]\n"
                 "      bitexact npu-run <model> <images> --explain I,L,Y,X,C [--npu-model=…] [--npu-buffers=…]\n"
                 "          [--wave FILE]   （只配 --npu-model=rtl：把第 L 層錄成 FST 波形）\n");
    return 2;
}

void print_trap(const char* label, uint32_t pc, const bitexact::StepResult& t) {
    std::fprintf(stderr, "  %s trap：pc=0x%08x mcause=%u mtval=0x%08x\n", label, pc, t.cause,
                 t.tval);
}

// 失敗、逾時時印出第一次與最後一次 trap。第一次：程式在設好 mtvec 之前出事，之後的 trap 會蓋掉
// 原因。最後一次：程式自己的處理程式接手之後的事（riscv-tests 的第一次多半是開機時的 CSR 試探）。
// 這兩個只算例外；中斷（Step 18）是正常的事，另外印次數。
void print_traps(const bitexact::RunResult& r) {
    if (r.first_trap) {
        print_trap("第一次", r.first_trap_pc, *r.first_trap);
        if (r.last_trap_pc != r.first_trap_pc || r.last_trap->cause != r.first_trap->cause)
            print_trap("最後一次", r.last_trap_pc, *r.last_trap);
    }
    if (r.interrupts)
        std::fprintf(stderr, "  中斷 %llu 次（不算在 trap 裡）\n", static_cast<unsigned long long>(r.interrupts));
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

// NPU 用哪個模型（--npu-model=）。Rtl 要建置時有開 BITEXACT_RTL。
enum class NpuModel { Functional, Cycle, Rtl };
std::optional<NpuModel> parse_npu_model(std::string_view v) {
    if (v == "functional") return NpuModel::Functional;
    if (v == "cycle") return NpuModel::Cycle;
    if (v == "rtl") return NpuModel::Rtl;
    return std::nullopt;
}
#ifdef BITEXACT_HAVE_RTL
using RtlEngine = bitexact::npu::RtlEngine;
#else
using RtlEngine = bitexact::npu::LayerEngine;  // 只是個型別：沒有編進 RTL 時永遠是空的指標
#endif
// 沒有編進 RTL 時說明原因、回傳 false。
bool make_engine(NpuModel m, std::unique_ptr<RtlEngine>& engine) {
    if (m != NpuModel::Rtl) return true;
#ifdef BITEXACT_HAVE_RTL
    engine = std::make_unique<RtlEngine>();
    return true;
#else
    (void)engine;
    std::fprintf(stderr, "--npu-model=rtl：這個執行檔沒有編進 RTL（建置時用了 -DBITEXACT_RTL=OFF）\n");
    return false;
#endif
}

// --pipeline-view A:B：第 A 到 B 條，從 1 數。
struct ViewRange {
    uint64_t first = 0, last = 0;
};
constexpr uint64_t kMaxView = 200;
std::optional<ViewRange> parse_view(std::string_view v) {
    const size_t colon = v.find(':');
    if (colon == std::string_view::npos) return std::nullopt;
    const std::optional<uint64_t> a = parse_count(std::string(v.substr(0, colon)).c_str());
    const std::optional<uint64_t> b = parse_count(std::string(v.substr(colon + 1)).c_str());
    if (!a || !b || *b < *a || *b - *a >= kMaxView) return std::nullopt;
    return ViewRange{*a, *b};
}

std::optional<bitexact::PredictorKind> parse_predictor(std::string_view v) {
    if (v == "none") return bitexact::PredictorKind::None;
    if (v == "bht") return bitexact::PredictorKind::Bht;
    if (v == "btb") return bitexact::PredictorKind::Btb;
    return std::nullopt;
}

int run(const std::string& path, uint64_t max_insns, const char* trace_path, bool stats,
        bool decode_cache, NpuModel npu_model, bool pipeline_on,
        const bitexact::PipelineConfig& pipeline_config, std::optional<ViewRange> view) {
    using Outcome = bitexact::RunResult::Outcome;
    using Mode = bitexact::npu::NpuDevice::Mode;
    std::unique_ptr<RtlEngine> engine;  // 活得比 sys 久
    if (!make_engine(npu_model, engine)) return 2;
    const Mode mode = npu_model == NpuModel::Rtl ? Mode::Rtl : npu_model == NpuModel::Cycle ? Mode::Cycle : Mode::Functional;
    // console 的輸出（程式印的字）走 stdout；PASS／FAIL 這些狀態走 stderr，兩者不混（D20）。
    bitexact::System sys(16u << 20, stdout, mode, engine.get());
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
    std::vector<bitexact::PipelineModel::Record> viewed;
    uint64_t seen = 0;
    bitexact::PipelineModel pipeline(pipeline_config, [&](const bitexact::PipelineModel::Record& rec) {
        ++seen;
        if (view && seen >= view->first && seen <= view->last) viewed.push_back(rec);
    });
    // 只計 run：載入 ELF、配置 RAM 不算在模擬速度裡。
    const auto t0 = std::chrono::steady_clock::now();
    const bitexact::RunResult r = sys.run(max_insns, trace, pipeline_on ? &pipeline : nullptr);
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
            if (r.ended_waiting)
                std::fprintf(stderr, "  停在 wfi（pc=0x%08x），步數用完時還沒有致能的中斷進來\n", sys.hart().pc());
            break;
    }
    if (rc != 0) print_traps(r);
    if (pipeline_on) {
        std::fprintf(stderr, "%s\n%s", bitexact::format_pipeline(pipeline.stats()).c_str(),
                     bitexact::pipeline_view(viewed).c_str());
        if (view && viewed.empty())
            std::fprintf(stderr, "--pipeline-view：只有 %llu 條，沒有第 %llu 條\n", static_cast<unsigned long long>(seen),
                         static_cast<unsigned long long>(view->first));
    }
    if (stats) {
        std::fprintf(stderr, "%s\n", bitexact::format_stats({r.steps - r.waiting, elapsed.count()}).c_str());
        if (r.waiting) std::fprintf(stderr, "STATS    停在 wfi %llu 步（%.1f %%）\n", static_cast<unsigned long long>(r.waiting),
                                    100.0 * static_cast<double>(r.waiting) / static_cast<double>(r.steps));
        // 寫逐指令紀錄比模擬本身慢得多：這時的 MIPS 不是模擬速度。
        if (trace_path) std::fprintf(stderr, "STATS    （同時寫了 --trace：時間包含寫逐指令紀錄，不代表模擬速度）\n");
        if (pipeline_on) std::fprintf(stderr, "STATS    （同時開了 --cpu-model=pipeline：時間包含管線模型，不代表模擬速度）\n");
        const bitexact::Hart& h = sys.hart();
        std::fprintf(stderr, "%s\n",
                     bitexact::format_cache_stats(h.decode_cache_hits(), h.decode_cache_misses()).c_str());
    }
    return rc;
}

template <typename T>
void put(std::ofstream& f, T v) {
    f.write(reinterpret_cast<const char*>(&v), sizeof v);  // x86、RISC-V 都是小端序，和檔案格式相同
}

// "8192,256,256" → IBUF、WBUF、OBUF。每個都要是正整數、最多 2^24。
std::optional<bitexact::npu::NpuConfig> parse_buffers(std::string_view v) {
    bitexact::npu::NpuConfig cfg;
    size_t* fields[3] = {&cfg.ibuf, &cfg.wbuf, &cfg.obuf};
    for (int k = 0; k < 3; ++k) {
        const size_t comma = v.find(',');
        if ((k < 2) != (comma != std::string_view::npos)) return std::nullopt;  // 剛好 3 個
        const std::string one(v.substr(0, comma));
        const std::optional<uint64_t> n = parse_count(one.c_str());
        if (!n || *n > (uint64_t{1} << 24)) return std::nullopt;
        *fields[k] = static_cast<size_t>(*n);
        if (k < 2) v = v.substr(comma + 1);
    }
    return cfg;
}

// "0,2,1,2,3" → 影像、層、y、x、c（--explain）。每個都是 0 以上的十進位整數。
std::optional<std::array<int, 5>> parse_explain(std::string_view v) {
    std::array<int, 5> out{};
    for (int k = 0; k < 5; ++k) {
        const size_t comma = v.find(',');
        if ((k < 4) != (comma != std::string_view::npos)) return std::nullopt;  // 剛好 5 個
        const std::string one(v.substr(0, comma));
        if (one.empty() || one.size() > 7 || one.find_first_not_of("0123456789") != std::string::npos)
            return std::nullopt;
        out[static_cast<size_t>(k)] = std::stoi(one);
        if (k < 4) v = v.substr(comma + 1);
    }
    return out;
}

// 一張影像跑完整個模型，每一層的輸出與累加器。stats 只有架構模型與 RTL 會填；wave 只有 RTL 用。
std::vector<bitexact::npu::LayerOutput> run_image(NpuModel kind, RtlEngine* engine, const bitexact::npu::Model& model,
                                                  const bitexact::npu::Tensor<int8_t>& image, const bitexact::npu::NpuConfig& cfg,
                                                  std::vector<bitexact::npu::LayerStats>* stats, const std::string& wave = "",
                                                  int wave_layer = -1) {
#ifdef BITEXACT_HAVE_RTL
    if (kind == NpuModel::Rtl) return engine->run_model(model, image, cfg, stats, wave, wave_layer);
#else
    (void)engine, (void)wave, (void)wave_layer;
#endif
    return kind == NpuModel::Functional ? model.run(image) : bitexact::npu::run_model_cycle(model, image, cfg, stats);
}

// npu-run --explain：跑一張影像，印出一個輸出元素怎麼算出來（src/npu/explain.cpp）。
int npu_explain(const char* model_path, const char* images_path, const std::array<int, 5>& e, NpuModel kind,
                const bitexact::npu::NpuConfig& cfg, const char* wave) {
    using namespace bitexact::npu;
    std::unique_ptr<::RtlEngine> engine;
    if (!make_engine(kind, engine)) return 2;
    try {
        const Model model = Model::load(model_path);
        const TestImages t = load_test_images(images_path);
        const auto [img, layer, y, x, c] = e;
        if (static_cast<size_t>(img) >= t.images.size()) {
            std::fprintf(stderr, "npu-run：沒有影像 %d（影像檔有 %zu 張）\n", img, t.images.size());
            return 2;
        }
        if (static_cast<size_t>(layer) >= model.layers().size()) {
            std::fprintf(stderr, "npu-run：沒有第 %d 層（模型有 %zu 層）\n", layer, model.layers().size());
            return 2;
        }
        check_element(model.layers()[static_cast<size_t>(layer)].output_shape, y, x, c);
        const Tensor<int8_t>& image = t.images[static_cast<size_t>(img)];
        const std::vector<LayerOutput> outs = run_image(kind, engine.get(), model, image, cfg, nullptr, wave ? wave : "", layer);
        const auto li = static_cast<size_t>(layer);
        const Tensor<int8_t>& input = layer == 0 ? image : outs[li - 1].out;
        const char* names[] = {"功能模型", "架構模型", "RTL"};
        std::printf("影像 %d（答案 %d），%s\n", img, t.labels[static_cast<size_t>(img)], names[static_cast<int>(kind)]);
        std::fputs(explain_element(model.layers()[li], layer, input, outs[li], y, x, c).c_str(), stdout);
        return 0;
    } catch (const std::out_of_range& ex) {
        std::fprintf(stderr, "npu-run：%s\n", ex.what());
        return 2;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "npu-run：%s\n", ex.what());
        return 2;
    }
}

int npu_run(const char* model_path, const char* images_path, std::optional<uint64_t> count,
            const char* dump_path, NpuModel kind, const bitexact::npu::NpuConfig& cfg, const char* csv_path) {
    using namespace bitexact::npu;
    std::unique_ptr<::RtlEngine> engine;
    if (!make_engine(kind, engine)) return 2;
    std::ofstream dump;
    try {
        const Model model = Model::load(model_path);
        const TestImages t = load_test_images(images_path);
        const Shape& in = model.input_shape();
        if (!(Shape{1, t.shape.h, t.shape.w, t.shape.c} == in)) {
            std::fprintf(stderr, "npu-run：影像的形狀 %dx%dx%d 和模型的輸入 %dx%dx%d 不同\n", t.shape.h, t.shape.w,
                         t.shape.c, in.h, in.w, in.c);
            return 2;
        }
        const size_t n = count ? static_cast<size_t>(*count) : t.images.size();
        if (n > t.images.size()) {
            std::fprintf(stderr, "npu-run：--count %zu 比影像檔的張數 %zu 多\n", n, t.images.size());
            return usage();
        }
        if (dump_path) {
            dump.open(dump_path, std::ios::binary);
            if (!dump) {
                std::fprintf(stderr, "npu-run：無法寫入 %s\n", dump_path);
                return 2;
            }
            dump.write("BXDP", 4);
            put<uint32_t>(dump, 1);
            put(dump, static_cast<uint32_t>(n));
            put(dump, static_cast<uint32_t>(model.layers().size()));
        }
        size_t correct = 0;
        std::vector<LayerStats> stats;  // 每一層的週期只看形狀與參數，每張都一樣：留第一張的
        for (size_t i = 0; i < n; ++i) {
            std::vector<LayerOutput> outs;
            try {
                outs = run_image(kind, engine.get(), model, t.images[i], cfg, i == 0 ? &stats : nullptr);
            } catch (const NpuError& e) {
                throw std::runtime_error("影像 " + std::to_string(i) + "：" + e.what() + "（NPU 錯誤碼 " +
                                         std::to_string(e.code) + "）");
            } catch (const std::exception& e) {
                // 讀檔時用全 0 的輸入檢查過，真的影像仍可能讓累加器超出 int32（規格 7.4）。
                throw std::runtime_error("影像 " + std::to_string(i) + "：" + e.what());
            }
            const std::vector<int8_t>& last = outs.back().out.data();
            size_t best = 0;
            for (size_t k = 1; k < last.size(); ++k)
                if (last[k] > last[best]) best = k;  // 用 >：同分時留下前面（通道小）的
            if (best == t.labels[i]) ++correct;
            if (!dump_path) continue;
            for (const LayerOutput& o : outs) {
                const Shape& s = o.out.shape();
                for (int d : {s.n, s.h, s.w, s.c}) put<int32_t>(dump, d);
                put<uint8_t>(dump, o.acc ? 1 : 0);
                dump.write(reinterpret_cast<const char*>(o.out.data().data()),
                           static_cast<std::streamsize>(o.out.data().size()));
                if (o.acc)
                    for (int32_t a : o.acc->data()) put(dump, a);
            }
        }
        if (dump_path && !dump.flush()) {
            std::fprintf(stderr, "npu-run：寫入 %s 失敗\n", dump_path);
            return 2;
        }
        std::printf("npu-run：%zu 張，答對 %zu 張（%.1f%%）\n", n, correct,
                    n ? 100.0 * static_cast<double>(correct) / static_cast<double>(n) : 0.0);
        if (!stats.empty()) {
            uint64_t total = 0, compute = 0, transfer = 0, wait = 0, bytes = 0;
            for (const LayerStats& st : stats) {
                total += st.total_cycles;
                compute += st.compute_cycles;
                transfer += st.transfer_cycles;
                wait += st.wait_cycles;
                bytes += st.ext_bytes;
            }
            std::printf("%s（N = %d）：每張 %llu 週期（計算 %llu），外部記憶體 %llu 位元組\n",
                        kind == NpuModel::Rtl ? "RTL" : "架構模型", cfg.n,
                        static_cast<unsigned long long>(total), static_cast<unsigned long long>(compute),
                        static_cast<unsigned long long>(bytes));
            std::printf("  緩衝區 IBUF %zu、WBUF %zu、OBUF %zu 位元組；搬運 %llu、等待 %llu 週期\n", cfg.ibuf, cfg.wbuf,
                        cfg.obuf, static_cast<unsigned long long>(transfer), static_cast<unsigned long long>(wait));
            std::printf("  層  種類              塊數  計算  搬運  等待  總週期  流量（位元組）  整層利用率\n");
            const double pes = static_cast<double>(cfg.n) * static_cast<double>(cfg.n);
            for (size_t k = 0; k < stats.size(); ++k) {
                const LayerStats& st = stats[k];
                std::printf("  %2zu  %-16s %5llu %5llu %5llu %5llu  %6llu  %14llu  ", k, layer_name(model.layers()[k].type),
                            static_cast<unsigned long long>(st.tiles), static_cast<unsigned long long>(st.compute_cycles),
                            static_cast<unsigned long long>(st.transfer_cycles),
                            static_cast<unsigned long long>(st.wait_cycles),
                            static_cast<unsigned long long>(st.total_cycles),
                            static_cast<unsigned long long>(st.ext_bytes));
                if (st.useful_macs)
                    std::printf("%9.1f%%\n", 100.0 * static_cast<double>(st.useful_macs) /
                                                     (pes * static_cast<double>(st.total_cycles)));
                else
                    std::printf("%9s—\n", "");  // 「—」佔 3 個位元組、1 格寬：手動補 9 格，和上面的 % 對齊
            }
        }
        // --csv：沒有跑任何一張（影像檔是空的）時也寫出標頭，讀的人不會找不到檔案。
        if (csv_path) {
            std::ofstream csv(csv_path);
            csv << "layer,type,tiles,compute,transfer,wait,total,bytes,useful_macs\n";
            for (size_t k = 0; k < stats.size(); ++k) {
                const LayerStats& st = stats[k];
                csv << k << ',' << layer_name(model.layers()[k].type) << ',' << st.tiles << ',' << st.compute_cycles
                    << ',' << st.transfer_cycles << ',' << st.wait_cycles << ',' << st.total_cycles << ','
                    << st.ext_bytes << ',' << st.useful_macs << '\n';
            }
            if (!csv.flush()) {
                std::fprintf(stderr, "npu-run：寫入 %s 失敗\n", csv_path);
                return 2;
            }
        }
        return 0;
    } catch (const std::exception& e) {
        // ModelError（格式不對）、invalid_argument／overflow_error（參數或累加器超出規格）都到這裡。
        std::fprintf(stderr, "npu-run：%s\n", e.what());
        if (dump.is_open()) {  // 不留下半個傾印檔：比對工具會把它當成格式錯誤，看不出真正的原因
            dump.close();
            std::remove(dump_path);
        }
        return 2;
    }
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
        bool pipeline = false;
        bool no_forwarding = false;
        std::optional<bitexact::PredictorKind> predictor;
        std::optional<ViewRange> view;
        std::optional<NpuModel> npu_mode;
        for (int i = 3; i < argc; i += 2) {
            const std::string_view opt = argv[i];
            // --npu-model=…：一個參數。
            if (opt.substr(0, 12) == "--npu-model=" && !npu_mode) {
                npu_mode = parse_npu_model(opt.substr(12));
                if (!npu_mode) return usage();
                --i;
                continue;
            }
            if (opt.substr(0, 19) == "--branch-predictor=" && !predictor) {
                predictor = parse_predictor(opt.substr(19));
                if (!predictor) return usage();
                --i;
                continue;
            }
            // 不帶值的選項：只吃一個參數。
            if ((opt == "--stats" && !stats) || (opt == "--no-decode-cache" && !no_cache) ||
                (opt == "--cpu-model=pipeline" && !pipeline) || (opt == "--no-forwarding" && !no_forwarding)) {
                (opt == "--stats"             ? stats
                 : opt == "--no-decode-cache" ? no_cache
                 : opt == "--no-forwarding"   ? no_forwarding
                                              : pipeline) = true;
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
            } else if (opt == "--pipeline-view" && !view) {
                view = parse_view(argv[i + 1]);
                if (!view) return usage();
            } else {
                return usage();
            }
        }
        if ((view || no_forwarding || predictor) && !pipeline) return usage();
        bitexact::PipelineConfig config;
        config.forwarding = !no_forwarding;
        config.predictor = predictor.value_or(bitexact::PredictorKind::None);
        return run(argv[2], max_insns, trace_path, stats, !no_cache,
                   npu_mode.value_or(NpuModel::Cycle), pipeline, config, view);
    }
    if (argc >= 4 && std::string_view(argv[1]) == "npu-run") {
        std::optional<uint64_t> count;
        const char* dump_path = nullptr;
        std::optional<NpuModel> kind;
        const char* wave = nullptr;
        std::optional<bitexact::npu::NpuConfig> buffers;
        const char* csv_path = nullptr;
        std::optional<std::array<int, 5>> explain;
        for (int i = 4; i < argc; i += 2) {
            const std::string_view opt = argv[i];
            // --npu-model=…、--npu-buffers=…：一個參數。
            if (opt.substr(0, 12) == "--npu-model=" && !kind) {
                kind = parse_npu_model(opt.substr(12));
                if (!kind) return usage();
                --i;
                continue;
            }
            if (opt.substr(0, 14) == "--npu-buffers=" && !buffers) {
                buffers = parse_buffers(opt.substr(14));
                if (!buffers) return usage();
                --i;
                continue;
            }
            if (i + 1 >= argc) return usage();
            if (opt == "--count" && !count) {
                count = parse_count(argv[i + 1]);
                if (!count) return usage();
            } else if (opt == "--dump" && !dump_path && *argv[i + 1] != '\0') {
                dump_path = argv[i + 1];
            } else if (opt == "--csv" && !csv_path && *argv[i + 1] != '\0') {
                csv_path = argv[i + 1];
            } else if (opt == "--wave" && !wave && *argv[i + 1] != '\0') {
                wave = argv[i + 1];
            } else if (opt == "--explain" && !explain) {
                explain = parse_explain(argv[i + 1]);
                if (!explain) return usage();
            } else {
                return usage();
            }
        }
        // --explain 只看一張、一個元素：配 --count、--dump、--csv 沒有意義，是用法錯誤。
        if (explain && (count || dump_path || csv_path)) return usage();
        // 緩衝區大小與 CSV 只有架構模型與 RTL 用得到：配功能模型是用法錯誤，不要默默忽略。
        const NpuModel model = kind.value_or(NpuModel::Functional);
        if ((buffers || csv_path) && model == NpuModel::Functional) return usage();
        // --wave 錄的是 --explain 指的那一層，而且只有 RTL 有波形。
        if (wave && (!explain || model != NpuModel::Rtl)) return usage();
        if (explain)
            return npu_explain(argv[2], argv[3], *explain, model, buffers.value_or(bitexact::npu::NpuConfig{}), wave);
        return npu_run(argv[2], argv[3], count, dump_path, model,
                       buffers.value_or(bitexact::npu::NpuConfig{}), csv_path);
    }
    return usage();
}
