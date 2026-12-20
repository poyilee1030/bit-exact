// include/bitexact/npu/regs.h（由 spec/npu_regs.toml 產生，Step 14）在專案自己的編譯設定下也要乾淨，
// 而且暫存器表本身要合乎規格（docs/npu-spec.md 第 6 節）。
#include "bitexact/npu/regs.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "bitexact/npu/model.h"

namespace {

struct Reg {
    const char* name;
    uint32_t offset, reset, rw, w1c, w1p;
};

#define BX_REG_ROW(name, off, reset, rw, w1c, w1p) Reg{#name, off, reset, rw, w1c, w1p},
const std::vector<Reg> kRegs = {NPU_REGISTER_LIST(BX_REG_ROW)};
#undef BX_REG_ROW

TEST(NpuRegs, TableIsOrderedAlignedAndInsideTheBlock) {
    ASSERT_FALSE(kRegs.empty());
    for (size_t i = 0; i < kRegs.size(); ++i) {
        EXPECT_EQ(kRegs[i].offset % 4, 0u) << kRegs[i].name;
        EXPECT_LT(kRegs[i].offset, NPU_SIZE) << kRegs[i].name;
        if (i > 0) {
            EXPECT_GT(kRegs[i].offset, kRegs[i - 1].offset) << kRegs[i].name;
        }
    }
    EXPECT_EQ(NPU_BASE_ADDR % NPU_SIZE, 0u);  // 區塊對齊自己的大小：位址解碼只看高位元
}

TEST(NpuRegs, AccessMasksDoNotOverlapAndResetFits) {
    for (const Reg& r : kRegs) {
        EXPECT_EQ(r.rw & r.w1c, 0u) << r.name;
        EXPECT_EQ(r.rw & r.w1p, 0u) << r.name;
        EXPECT_EQ(r.w1c & r.w1p, 0u) << r.name;
        EXPECT_EQ(r.reset & r.w1p, 0u) << r.name << "：w1p 讀回 0";
    }
}

TEST(NpuRegs, ValuesTheSpecFixes) {
    EXPECT_EQ(NPU_ID_RESET, 0x4E505530u);  // "NPU0"
    EXPECT_EQ(NPU_CONFIG_RESET & NPU_CONFIG_ARRAY_N_MASK, 8u);
    EXPECT_EQ(NPU_STATUS_BUSY_MASK & NPU_STATUS_RO_MASK, NPU_STATUS_BUSY_MASK);
    EXPECT_EQ(NPU_STATUS_DONE_MASK | NPU_STATUS_ERROR_MASK, NPU_STATUS_W1C_MASK);
    EXPECT_EQ(NPU_CTRL_START_MASK | NPU_CTRL_SOFT_RESET_MASK, NPU_CTRL_W1P_MASK);
}

TEST(NpuRegs, LayerCodesMatchTheModelFormat) {
    using bitexact::npu::LayerType;
    EXPECT_EQ(NPU_OP_CONV2D, static_cast<uint32_t>(LayerType::Conv2d));
    EXPECT_EQ(NPU_OP_DEPTHWISE, static_cast<uint32_t>(LayerType::Depthwise));
    EXPECT_EQ(NPU_OP_MAX_POOL, static_cast<uint32_t>(LayerType::MaxPool));
    EXPECT_EQ(NPU_OP_AVG_POOL, static_cast<uint32_t>(LayerType::AvgPool));
    EXPECT_EQ(NPU_OP_RELU, static_cast<uint32_t>(LayerType::Relu));
    EXPECT_EQ(NPU_OP_FULLY_CONNECTED, static_cast<uint32_t>(LayerType::FullyConnected));
}

}  // namespace
