// tlm/npu_tlm、tlm/clint_tlm（Step 41）：改成「排一個未來的事件」之後，和一步一步數的原版完全相同。
//
// 做法都一樣：左邊是原版，每一步呼叫一次 tick()；右邊是 TLM 的外殼，自己看時間。同一步做同樣的讀寫，
// 讀到的值、每一步開始時的中斷線都要相同。
#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <random>
#include <vector>

#include "bitexact/bus.h"
#include "bitexact/npu/regs.h"
#include "bitexact/ram.h"
#include "arbiter_tlm.h"
#include "bus_port.h"
#include "bus_tlm.h"
#include "clint_tlm.h"
#include "device_tlm.h"
#include "npu_tlm.h"

namespace {
using bitexact::Clint;
using bitexact::MemResult;
using bitexact::Ram;
using bitexact::npu::NpuDevice;
using bitexact::tlm::ArbiterTlm;
using bitexact::tlm::BusPolicy;
using bitexact::tlm::BusPort;
using bitexact::tlm::BusTlm;
using bitexact::tlm::ClintTlm;
using bitexact::tlm::DeviceTlm;
using bitexact::tlm::NpuTlm;
using sc_core::sc_time;
using sc_core::SC_NS;

constexpr uint32_t kRamBase = 0x80000000u, kRamSize = 64u << 10, kNpuBase = 0x10010000u, kClintBase = 0x02000000u;
constexpr uint32_t kIn = kRamBase + 0x8000, kOut = kRamBase + 0xA000;
const sc_time kPeriod(10, SC_NS);

// 整個平台，只差沒有核心：由測試自己的 thread 扮演核心，一步做一件事。
// kArbitrated：NPU 的 DMA 一筆一筆去要匯流排（Step 42）；沒有別人搶，所以結果要和不模擬時完全相同。
enum Dma { kFormula, kArbitrated };
struct Bench : sc_core::sc_module {
    Ram ram{kRamSize};
    DeviceTlm ram_tlm{"ram", ram};
    BusTlm bus{"bus"};
    ArbiterTlm arbiter{"arbiter", kPeriod, BusPolicy::Fixed, 8};
    BusPort cpu{"cpu"};
    NpuTlm npu;
    ClintTlm clint{"clint", kPeriod};
    sc_core::sc_signal<bool> meip{"meip"}, mtip{"mtip"}, msip{"msip"};
    std::function<void(Bench&)> body;

    // 原版的那一份：同樣的 RAM 內容，每一步呼叫 tick()。
    Ram ref_ram{kRamSize};
    bitexact::SystemBus ref_bus;
    NpuDevice ref_npu{ref_bus, kRamBase, kRamSize};
    Clint ref_clint;

    Bench(const sc_core::sc_module_name& name, std::function<void(Bench&)> f, Dma dma)
        : sc_core::sc_module(name),
          npu("npu", kPeriod, kRamBase, kRamSize, NpuDevice::Mode::Cycle, nullptr, dma == kArbitrated ? 128 : 0), body(std::move(f)) {
        cpu.socket.bind(arbiter.in);
        npu.dma.socket.bind(arbiter.in);
        arbiter.out.bind(bus.in);
        bus.map(kRamBase, kRamSize, ram_tlm.socket);
        bus.map(kNpuBase, NPU_SIZE, npu.socket);
        bus.map(kClintBase, ref_clint.size(), clint.socket);
        npu.irq.bind(meip);
        clint.timer_irq.bind(mtip);
        clint.software_irq.bind(msip);
        ref_bus.map(kRamBase, ref_ram);
        SC_HAS_PROCESS(Bench);
        SC_THREAD(run);
        set_stack_size(1u << 20);
    }
    void run() {
        wait(sc_core::SC_ZERO_TIME);
        body(*this);
        sc_core::sc_stop();
    }
    void load(uint32_t addr, const std::vector<uint8_t>& bytes) {
        for (size_t i = 0; i < bytes.size(); ++i) {
            const auto off = static_cast<uint32_t>(addr - kRamBase + i);
            ASSERT_EQ(ram.write(off, 1, bytes[i]), MemResult::Ok);
            ASSERT_EQ(ref_ram.write(off, 1, bytes[i]), MemResult::Ok);
        }
    }
    // 走完一步。ahead：核心可以跑在前面幾步才對時。
    void next(uint64_t ahead) {
        ref_npu.tick();
        ref_clint.tick();
        cpu.local_time += kPeriod;
        if (cpu.local_time >= kPeriod * static_cast<double>(ahead)) sync();
    }
    void sync() {
        wait(cpu.local_time);
        cpu.local_time = sc_core::SC_ZERO_TIME;
    }
    // 剛對過時的時候，三條線都要和原版相同。
    ::testing::AssertionResult lines_match() const {
        if (cpu.local_time != sc_core::SC_ZERO_TIME) return ::testing::AssertionSuccess();
        if (meip.read() == ref_npu.irq() && mtip.read() == ref_clint.timer_irq() && msip.read() == ref_clint.software_irq())
            return ::testing::AssertionSuccess();
        return ::testing::AssertionFailure() << "MEIP " << meip.read() << ref_npu.irq() << " MTIP " << mtip.read()
                                             << ref_clint.timer_irq() << " MSIP " << msip.read() << ref_clint.software_irq();
    }
};

void run_bench(std::function<void(Bench&)> body, Dma dma = kFormula) {
    Bench b("bench", std::move(body), dma);
    sc_core::sc_start();
}

// 小 CNN 的第 0 層（卷積）。
std::vector<uint8_t> first_layer() {
    std::ifstream f(BITEXACT_MODEL_DIR "/tiny_cnn.bin", std::ios::binary);
    const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    uint32_t size = 0;
    std::memcpy(&size, b.data() + 32 + 4, 4);
    return {b.begin() + 32, b.begin() + 32 + 8 + size};
}
struct Rng {
    std::mt19937 gen;
    explicit Rng(uint64_t seed) : gen(static_cast<uint32_t>(seed)) {}
    uint32_t operator()() { return static_cast<uint32_t>(gen()); }
};
std::vector<uint8_t> noise(size_t n) {
    Rng rng(1);
    std::vector<uint8_t> v(n);
    for (uint8_t& x : v) x = static_cast<uint8_t>(rng());
    return v;
}
const std::pair<uint32_t, uint32_t> kLayerRegs[] = {
    {NPU_LAYER_ADDR_OFFSET, kRamBase + 0x100}, {NPU_IN_ADDR_OFFSET, kIn}, {NPU_OUT_ADDR_OFFSET, kOut},
    {NPU_IN_H_OFFSET, 28}, {NPU_IN_W_OFFSET, 28}, {NPU_IN_C_OFFSET, 1}, {NPU_IN_ZP_OFFSET, 0x80}};
void setup_layer(Bench& b) {
    b.load(kRamBase + 0x100, first_layer());
    b.load(kIn, noise(28 * 28));
    for (const auto& [off, v] : kLayerRegs) {
        ASSERT_EQ(b.cpu.write(kNpuBase + off, 4, v), MemResult::Ok);
        ASSERT_EQ(b.ref_npu.write(off, 4, v), MemResult::Ok);
    }
}

void done_on_time(Dma dma) {
    run_bench([](Bench& b) {
        setup_layer(b);
        ASSERT_EQ(b.cpu.write(kNpuBase + NPU_CTRL_OFFSET, 4, NPU_CTRL_START_MASK | NPU_CTRL_IRQ_EN_MASK), MemResult::Ok);
        uint32_t st = 0, cycles = 0, steps = 0;
        do {
            EXPECT_FALSE(b.meip.read()) << "第 " << steps << " 步";
            b.next(1);
            ++steps;
            ASSERT_EQ(b.cpu.read(kNpuBase + NPU_STATUS_OFFSET, 4, st), MemResult::Ok);
        } while (!(st & NPU_STATUS_DONE_MASK) && steps < 100000);
        EXPECT_TRUE(b.meip.read());
        ASSERT_EQ(b.cpu.read(kNpuBase + NPU_CYCLES_OFFSET, 4, cycles), MemResult::Ok);
        EXPECT_GT(cycles, 1000u);
        EXPECT_EQ(steps, cycles) << "規格第 10 節：寫 START 的那一步是第 1 個週期";
    }, dma);
}
TEST(TlmNpu, DoneIsVisibleOnExactlyTheStepTheSpecSays) { done_on_time(kFormula); }
TEST(TlmNpu, BurstByBurstTakesTheSameTimeWhenNobodyCompetes) { done_on_time(kArbitrated); }

// 亂按暫存器：啟動、清旗標、重設、忙的時候又啟動。ahead > 1 時核心跑在前面，讀寫暫存器還是要準。
void random_npu(uint64_t ahead, Dma dma = kFormula) {
    run_bench([ahead](Bench& b) {
        setup_layer(b);
        Rng rng(41 + ahead);
        uint32_t starts = 0, done = 0;
        for (uint32_t step = 0; step < 200000; ++step) {
            ASSERT_TRUE(b.lines_match()) << "第 " << step << " 步";
            const uint32_t r = rng() % 4096;
            uint32_t off = NPU_STATUS_OFFSET, v = 0;
            bool write = true;
            if (r < 4) off = NPU_CTRL_OFFSET, v = NPU_CTRL_START_MASK | (rng() % 4 ? NPU_CTRL_IRQ_EN_MASK : 0), ++starts;
            else if (r < 5) off = NPU_CTRL_OFFSET, v = rng() % 8 ? 0 : NPU_CTRL_SOFT_RESET_MASK;
            else if (r < 9) v = NPU_STATUS_DONE_MASK | NPU_STATUS_ERROR_MASK;
            else if (r < 60) write = false, off = (rng() % 19) * 4;
            else { b.next(ahead); continue; }
            if (write) {
                ASSERT_EQ(b.cpu.write(kNpuBase + off, 4, v), MemResult::Ok);
                ASSERT_EQ(b.ref_npu.write(off, 4, v), MemResult::Ok);
                if (v == NPU_CTRL_SOFT_RESET_MASK && off == NPU_CTRL_OFFSET) setup_layer(b);
            } else {
                uint32_t got = 0, want = 0;
                ASSERT_EQ(b.cpu.read(kNpuBase + off, 4, got), MemResult::Ok);
                ASSERT_EQ(b.ref_npu.read(off, 4, want), MemResult::Ok);
                ASSERT_EQ(got, want) << "第 " << step << " 步，暫存器 0x" << std::hex << off;
                done += off == NPU_STATUS_OFFSET && (got & NPU_STATUS_DONE_MASK);
            }
            b.next(ahead);
        }
        EXPECT_GT(starts, 100u);
        EXPECT_GT(done, 5u);  // 真的有算完過
        if (b.cpu.local_time != sc_core::SC_ZERO_TIME) b.sync();
        for (uint32_t a = 0; a < kRamSize; a += 4) {
            uint32_t got = 0, want = 0;
            ASSERT_EQ(b.ram.read(a, 4, got), MemResult::Ok);
            ASSERT_EQ(b.ref_ram.read(a, 4, want), MemResult::Ok);
            ASSERT_EQ(got, want) << "DMA 經匯流排寫出的內容，位移 0x" << std::hex << a;
        }
    }, dma);
}
TEST(TlmNpu, RandomRegisterTrafficMatchesTickByTick) { random_npu(1); }
TEST(TlmNpu, RegistersStayExactWhenTheCoreRunsAhead) { random_npu(500); }
TEST(TlmNpu, RandomTrafficBurstByBurst) { random_npu(1, kArbitrated); }  // 也包含搬到一半被重設

// 突發還在排隊的時候重設、馬上又啟動（docs/bus-spec.md 第 6 節）：舊的那一筆照樣做完，新的一層結果要對。
TEST(TlmNpu, RestartWhileABurstIsStillQueued) {
    run_bench([](Bench& b) {
        setup_layer(b);
        const auto start = [&] { ASSERT_EQ(b.cpu.write(kNpuBase + NPU_CTRL_OFFSET, 4, NPU_CTRL_START_MASK), MemResult::Ok); };
        const auto next = [&] { b.next(1); };
        const auto finish = [&] {
            uint32_t st = 0, n = 0;
            do {
                sc_core::wait(kPeriod * 50.0 - sc_time::from_value(sc_core::sc_time_stamp().value() % kPeriod.value()));
                ASSERT_EQ(b.cpu.read(kNpuBase + NPU_STATUS_OFFSET, 4, st), MemResult::Ok);
                sc_core::wait(kPeriod - sc_time::from_value(sc_core::sc_time_stamp().value() % kPeriod.value()));
            } while (!(st & NPU_STATUS_DONE_MASK) && ++n < 1000);
            EXPECT_TRUE(st & NPU_STATUS_DONE_MASK);
        };
        start();
        next();
        for (int i = 0; i < 18; ++i) next();
        // 從第 19 個週期開始，核心每個週期都用匯流排而且優先：第一筆突發（第 20 個週期送出）一直輪不到。
        b.cpu.arbitrated = true;
        const auto hold = [&](uint32_t off, uint32_t v) {
            ASSERT_EQ(b.cpu.write(off, 4, v), MemResult::Ok);
            sc_core::wait(kPeriod - sc_time::from_value(sc_core::sc_time_stamp().value() % kPeriod.value()));
        };
        for (int i = 0; i < 5; ++i) hold(kRamBase, 0);
        EXPECT_EQ(b.arbiter.stats(1).count, 0u);
        hold(kNpuBase + NPU_CTRL_OFFSET, NPU_CTRL_SOFT_RESET_MASK);
        for (const auto& [off, v] : kLayerRegs) hold(kNpuBase + off, v);
        hold(kNpuBase + NPU_CTRL_OFFSET, NPU_CTRL_START_MASK);
        for (int i = 0; i < 40; ++i) hold(kRamBase, 0);
        EXPECT_EQ(b.arbiter.stats(1).count, 0u) << "舊的那一筆還在排隊";
        finish();
        const bitexact::tlm::MasterStats first = b.arbiter.stats(1);
        uint32_t cycles = 0;
        ASSERT_EQ(b.cpu.read(kNpuBase + NPU_CYCLES_OFFSET, 4, cycles), MemResult::Ok);
        sc_core::wait(kPeriod - sc_time::from_value(sc_core::sc_time_stamp().value() % kPeriod.value()));
        // 沒有人打擾，再算一次同一層：剛才多出來的就是舊的那一筆，16 個週期。
        hold(kNpuBase + NPU_CTRL_OFFSET, NPU_CTRL_START_MASK);
        sc_core::wait(kPeriod * 5000.0);
        finish();
        EXPECT_EQ(first.count, b.arbiter.stats(1).count - first.count + 1);
        EXPECT_EQ(first.busy, b.arbiter.stats(1).busy - first.busy + 16);
        uint32_t clean = 0;
        ASSERT_EQ(b.cpu.read(kNpuBase + NPU_CYCLES_OFFSET, 4, clean), MemResult::Ok);
        EXPECT_GT(cycles, clean) << "等舊的那一筆";
        // 內容和原版相同。
        ASSERT_EQ(b.ref_npu.write(NPU_CTRL_OFFSET, 4, NPU_CTRL_START_MASK), MemResult::Ok);
        while (b.ref_npu.busy()) b.ref_npu.tick();
        for (uint32_t a = kOut - kRamBase; a < kRamSize; a += 4) {
            uint32_t got = 0, want = 0;
            ASSERT_EQ(b.ram.read(a, 4, got), MemResult::Ok);
            ASSERT_EQ(b.ref_ram.read(a, 4, want), MemResult::Ok);
            ASSERT_EQ(got, want) << std::hex << a;
        }
    }, kArbitrated);
}

void random_clint(uint64_t ahead) {
    run_bench([ahead](Bench& b) {
        Rng rng(35 + ahead);
        uint32_t edges = 0;
        bool last = true;
        for (uint32_t step = 0; step < 100000; ++step) {
            ASSERT_TRUE(b.lines_match()) << "第 " << step << " 步";
            ASSERT_EQ(b.clint.mtime_offset() + (sc_core::sc_time_stamp() + b.cpu.local_time).value() / kPeriod.value(),
                      b.ref_clint.mtime());
            edges += b.ref_clint.timer_irq() != last, last = b.ref_clint.timer_irq();
            const uint32_t r = rng() % 64;
            const auto now = static_cast<uint32_t>(b.ref_clint.mtime());
            uint32_t off = 0, v = 0;
            if (r == 0) off = Clint::kMtimecmp, v = now + rng() % 80 - 5;   // 剛過、就是現在、快到了
            else if (r == 1) off = Clint::kMtimecmp + 4, v = rng() % 2 ? 0 : 0xFFFFFFFF;
            else if (r == 2) off = Clint::kMsip, v = rng() % 2;
            else if (r == 3 && rng() % 4 == 0) off = Clint::kMtime, v = now + rng() % 40 - 20;
            else if (r < 8) {
                uint32_t got = 0, want = 0;
                off = Clint::kMtime + 4 * (rng() % 2);
                ASSERT_EQ(b.cpu.read(kClintBase + off, 4, got), MemResult::Ok);
                ASSERT_EQ(b.ref_clint.read(off, 4, want), MemResult::Ok);
                ASSERT_EQ(got, want) << "第 " << step << " 步";
                b.next(ahead);
                continue;
            } else { b.next(ahead); continue; }
            ASSERT_EQ(b.cpu.write(kClintBase + off, 4, v), MemResult::Ok);
            ASSERT_EQ(b.ref_clint.write(off, 4, v), MemResult::Ok);
            b.next(ahead);
        }
        EXPECT_GT(edges, 500u);
    });
}
TEST(TlmClint, RandomTrafficMatchesTickByTick) { random_clint(1); }
TEST(TlmClint, RegistersStayExactWhenTheCoreRunsAhead) { random_clint(500); }

TEST(TlmClint, VeryFarDeadlineStillFires) {
    run_bench([](Bench& b) {
        const uint64_t at = (uint64_t{1} << 41) + 1000;  // 比一次排得到的還遠；中間沒有事，模擬直接跳過去
        ASSERT_EQ(b.cpu.write(kClintBase + Clint::kMtimecmp + 4, 4, static_cast<uint32_t>(at >> 32)), MemResult::Ok);
        ASSERT_EQ(b.cpu.write(kClintBase + Clint::kMtimecmp, 4, static_cast<uint32_t>(at)), MemResult::Ok);
        sc_core::wait(sc_time::from_value((at - 1) * kPeriod.value()) - sc_core::sc_time_stamp());
        EXPECT_FALSE(b.mtip.read()) << "差一步";
        sc_core::wait(kPeriod);
        EXPECT_TRUE(b.mtip.read());
    });
}

TEST(TlmClint, RejectsBadAccess) {
    run_bench([](Bench& b) {
        uint32_t v = 0;
        EXPECT_EQ(b.cpu.read(kClintBase + Clint::kMtime, 1, v), MemResult::AccessFault);
        EXPECT_EQ(b.cpu.read(kClintBase + 8, 4, v), MemResult::AccessFault);
        EXPECT_EQ(b.cpu.write(kNpuBase, 1, 1), MemResult::AccessFault);
    });
}
}  // namespace
