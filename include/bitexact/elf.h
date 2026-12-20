// ELF32 載入器：只讀模擬器需要的部分。
//
// 依據：System V ABI 的 ELF 格式（ELF 標頭、program header、section header、符號表）
// 與 RISC-V ELF psABI（e_machine = 243）。
// 讀的東西只有三樣：入口位址、要載入記憶體的段（PT_LOAD）、tohost 符號的位址。
#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace bitexact {

// 一個要放進記憶體的段：從 addr 開始放 bytes，再補 0 補到 memsz 個位元組（.bss 就是補 0 的部分）。
struct ElfSegment {
    uint32_t addr = 0;
    std::vector<uint8_t> bytes;
    uint32_t memsz = 0;
};

struct ElfImage {
    uint32_t entry = 0;
    std::vector<ElfSegment> segments;
    std::optional<uint32_t> tohost;  // 沒有符號表或沒有 tohost 符號時是空的
};

// 不是我們能載入的檔案（不是 ELF、不是 32 位元小端序 RISC-V 執行檔、內容超出檔案）。
// what() 是給人看的中文說明。
class ElfError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

ElfImage load_elf(const std::vector<uint8_t>& file);
ElfImage load_elf_file(const std::string& path);  // 讀不到檔案也丟 ElfError

}  // namespace bitexact
