// trap：例外發生時從哪裡跳到哪裡、存下什麼；MRET 怎麼回去。
//
// 依據：特權規格「Machine-Mode Traps」與 mcause 的例外編號表。只做 M-mode。中斷的編號也在這裡。
#pragma once

#include <cstdint>

#include "bitexact/csr.h"

namespace bitexact {

// 例外的原因編號（特權規格的 mcause 表，Exception Code）。
namespace cause {
constexpr uint32_t kInstrAddrMisaligned = 0;
constexpr uint32_t kInstrAccessFault = 1;
constexpr uint32_t kIllegalInstr = 2;
constexpr uint32_t kBreakpoint = 3;
constexpr uint32_t kLoadAddrMisaligned = 4;
constexpr uint32_t kLoadAccessFault = 5;
constexpr uint32_t kStoreAddrMisaligned = 6;
constexpr uint32_t kStoreAccessFault = 7;
constexpr uint32_t kEcallFromM = 11;
// 中斷：mcause 的最高位元是 1，低位元是中斷編號（特權規格的 mcause 表）。
constexpr uint32_t kInterrupt = 0x80000000u;
constexpr uint32_t kMachineSoftwareInterrupt = kInterrupt | 3;
constexpr uint32_t kMachineTimerInterrupt = kInterrupt | 7;
constexpr uint32_t kMachineExternalInterrupt = kInterrupt | 11;
}  // namespace cause

// 進入 trap：mepc = 出事的指令、mcause、mtval；mstatus 的 MPIE ← MIE、MIE ← 0。回傳新的 PC（mtvec）。
// 和硬體一樣不做任何檢查：程式在設定 mtvec 之前就出事，會跳到重置值 0；那裡沒有東西的話會一直
// 取指令錯誤、蓋掉第一次的 mcause。執行器要在 step() 回傳 trapped 時記下（或印出）第一次的原因。
uint32_t enter_trap(CsrFile& csrs, uint32_t pc, uint32_t cause, uint32_t tval);

// MRET：mstatus 的 MIE ← MPIE、MPIE ← 1。回傳新的 PC（mepc）。
uint32_t leave_trap(CsrFile& csrs);

}  // namespace bitexact
