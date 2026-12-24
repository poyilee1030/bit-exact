// tlm/bus_tlm、tlm/device_tlm、BusPort：轉送、四種回應狀態、封包不被改、延遲累加。
#include "bus_tlm.h"

#include <gtest/gtest.h>

#include <array>
#include <stdexcept>
#include <utility>

#include "bitexact/ram.h"
#include "bus_port.h"
#include "device_tlm.h"

namespace {
using bitexact::Device;
using bitexact::MemResult;
using bitexact::Ram;
using bitexact::tlm::BusPort;
using bitexact::tlm::BusTlm;
using bitexact::tlm::DeviceTlm;
using sc_core::sc_time;
using sc_core::SC_NS;

// 只能讀的裝置：寫會被拒絕。
struct ReadOnly : Device {
    uint32_t size() const override { return 16; }
    MemResult read(uint32_t offset, unsigned, uint32_t& v) override { return v = 0xAB00 + offset, MemResult::Ok; }
    MemResult write(uint32_t, unsigned, uint32_t) override { return MemResult::AccessFault; }
};

// 上次取走之後，交易花的時間。
sc_time take(BusPort& p) { return std::exchange(p.local_time, sc_core::SC_ZERO_TIME); }

// 兩塊 RAM 接在一起（0x1000、0x1010），再一個唯讀裝置在 0x2000。匯流排 3 ns，RAM 5 ns，唯讀裝置 7 ns。
struct Bench : sc_core::sc_module {
    Ram a{16}, b{16};
    ReadOnly ro;
    BusTlm bus{"bus", sc_time(3, SC_NS)};
    DeviceTlm da{"da", a, sc_time(5, SC_NS)}, db{"db", b, sc_time(5, SC_NS)}, dro{"dro", ro, sc_time(7, SC_NS)};
    BusPort port{"port"};
    tlm_utils::simple_initiator_socket<Bench> raw{"raw"};  // 自己組封包用
    explicit Bench(const sc_core::sc_module_name& name = "bench") : sc_core::sc_module(name) {
        port.socket.bind(bus.in);
        raw.bind(bus.in);
        bus.map(0x1000, 16, da.socket);
        bus.map(0x1010, 16, db.socket);
        bus.map(0x2000, 16, dro.socket);
        sc_core::sc_start(sc_core::SC_ZERO_TIME);  // 接線在這時候完成
    }
};

TEST(TlmBus, RoutesToTheDeviceAndSubtractsTheBase) {
    Bench t;
    ASSERT_EQ(t.port.write(0x1014, 4, 0x11223344), MemResult::Ok);
    uint32_t v = 0;
    ASSERT_EQ(t.b.read(4, 4, v), MemResult::Ok);  // 裝置看到的是位移 4
    EXPECT_EQ(v, 0x11223344u);
    ASSERT_EQ(t.port.read(0x1015, 2, v), MemResult::Ok);  // 小端序，非對齊由 Hart 管，這裡照做
    EXPECT_EQ(v, 0x2233u);
    ASSERT_EQ(t.port.write(0x1017, 1, 0xFFFFFF99), MemResult::Ok);  // 只寫一個位元組
    ASSERT_EQ(t.port.read(0x1014, 4, v), MemResult::Ok);
    EXPECT_EQ(v, 0x99223344u);
}

TEST(TlmBus, FailuresBecomeAccessFaultsAndLeaveTheValueAlone) {
    Bench t;
    uint32_t v = 0x55;
    EXPECT_EQ(t.port.read(0x3000, 4, v), MemResult::AccessFault);   // 沒有裝置
    EXPECT_EQ(t.port.read(0x0FFE, 4, v), MemResult::AccessFault);   // 頭在外面
    EXPECT_EQ(t.port.read(0x100E, 4, v), MemResult::AccessFault);   // 跨過兩塊的邊界：兩邊都有裝置也不行
    EXPECT_EQ(t.port.write(0x2000, 4, 1), MemResult::AccessFault);  // 裝置拒絕
    EXPECT_EQ(v, 0x55u);
    EXPECT_EQ(t.port.read(0x2004, 4, v), MemResult::Ok);  // 失敗之後還能用
    EXPECT_EQ(v, 0xAB04u);
}

// 自己組封包：看得到每一種回應狀態，以及哪些欄位不能被改。
TEST(TlmBus, ResponseStatusSaysWhatWentWrong) {
    Bench t;
    std::array<unsigned char, 8> data{};
    ::tlm::tlm_generic_payload p;
    const auto send = [&](uint64_t addr, unsigned len, ::tlm::tlm_command cmd) {
        p.set_command(cmd);
        p.set_address(addr);
        p.set_data_ptr(data.data());
        p.set_data_length(len);
        p.set_streaming_width(len);
        p.set_response_status(::tlm::TLM_INCOMPLETE_RESPONSE);
        sc_time d = sc_time(100, SC_NS);
        t.raw->b_transport(p, d);
        EXPECT_EQ(p.get_address(), addr);  // 匯流排換過位址，要換回來
        EXPECT_EQ(p.get_data_length(), len);
        EXPECT_EQ(p.get_command(), cmd);
        EXPECT_EQ(p.get_data_ptr(), data.data());
        return p.get_response_status();
    };
    using namespace ::tlm;
    EXPECT_EQ(send(0x1000, 4, TLM_WRITE_COMMAND), TLM_OK_RESPONSE);
    EXPECT_EQ(send(0x3000, 4, TLM_READ_COMMAND), TLM_ADDRESS_ERROR_RESPONSE);
    EXPECT_EQ(send(0x100E, 4, TLM_READ_COMMAND), TLM_ADDRESS_ERROR_RESPONSE);
    EXPECT_EQ(send(0x2000, 4, TLM_WRITE_COMMAND), TLM_GENERIC_ERROR_RESPONSE);
    EXPECT_EQ(send(0x1000, 8, TLM_READ_COMMAND), TLM_BURST_ERROR_RESPONSE);  // 裝置一次最多 4 個位元組
    EXPECT_EQ(send(0x1'0000'1000, 4, TLM_READ_COMMAND), TLM_ADDRESS_ERROR_RESPONSE);  // 位址是 64 位元，不能截斷
    EXPECT_EQ(send(0xFFFF'FFFF'FFFF'FFFE, 4, TLM_READ_COMMAND), TLM_ADDRESS_ERROR_RESPONSE);  // 加上長度會繞回 0
    unsigned char enable = 0xFF;
    p.set_byte_enable_ptr(&enable);
    p.set_byte_enable_length(1);
    EXPECT_EQ(send(0x1000, 4, TLM_WRITE_COMMAND), TLM_BYTE_ENABLE_ERROR_RESPONSE);
}

TEST(TlmBus, EveryHopAddsItsOwnLatency) {
    Bench t;
    uint32_t v = 0;
    t.port.read(0x1000, 4, v);
    EXPECT_EQ(take(t.port), sc_time(3 + 5, SC_NS));
    EXPECT_EQ(take(t.port), sc_core::SC_ZERO_TIME);  // 取走就歸零
    t.port.read(0x1000, 4, v);
    t.port.read(0x2000, 4, v);
    t.port.read(0x3000, 4, v);  // 沒有裝置：只有匯流排的時間
    EXPECT_EQ(take(t.port), sc_time((3 + 5) + (3 + 7) + 3, SC_NS));
}

TEST(TlmBus, RejectsOverlapsAndRegionsPastTheEnd) {
    Ram r{16};
    BusTlm bus("bus");  // 不開始模擬：只看 map 收不收
    DeviceTlm a("a", r), d("d", r);
    bus.map(0x1000, 16, a.socket);
    EXPECT_THROW(bus.map(0x100F, 16, d.socket), std::invalid_argument);
    EXPECT_THROW(bus.map(0xFFFFFFF8, 16, d.socket), std::invalid_argument);
    EXPECT_THROW(bus.map(0x5000, 0, d.socket), std::invalid_argument);
    EXPECT_NO_THROW(bus.map(0xFFFFFFF0, 16, d.socket));  // 剛好到 2^32
}
}  // namespace
