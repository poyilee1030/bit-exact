#include "bitexact/elf.h"

#include <fstream>
#include <iterator>
#include <string_view>

namespace bitexact {

namespace {

// ELF 的常數（System V ABI；RISC-V psABI 的 EM_RISCV）。
constexpr uint8_t kClass32 = 1;       // EI_CLASS = ELFCLASS32
constexpr uint8_t kLittleEndian = 1;  // EI_DATA = ELFDATA2LSB
constexpr uint16_t kTypeExec = 2;     // e_type = ET_EXEC
constexpr uint16_t kMachineRiscv = 243;
constexpr uint32_t kPtLoad = 1;     // p_type
constexpr uint32_t kShtSymtab = 2;  // sh_type
constexpr uint32_t kShtStrtab = 3;
constexpr size_t kEhdrSize = 52, kPhdrSize = 32, kShdrSize = 40, kSymSize = 16;

// 從檔案讀小端序的整數；超出檔案就丟例外。所有讀取都經過這裡，所以壞掉的檔案不會讀到陣列外面。
// 每張表在讀之前都先用 need() 整段檢查過（訊息寫出是哪張表），所以這裡的「ELF 標頭」只會出現在標頭。
class Reader {
  public:
    explicit Reader(const std::vector<uint8_t>& f) : f_(f) {}
    void need(uint64_t off, uint64_t len, const char* what) const {
        if (off + len > f_.size())
            throw ElfError(std::string(what) + "超出檔案（檔案只有 " + std::to_string(f_.size()) +
                           " 位元組）");
    }
    uint8_t u8(uint64_t off) const {
        need(off, 1, "ELF 標頭");
        return f_[off];
    }
    uint16_t u16(uint64_t off) const {
        need(off, 2, "ELF 標頭");
        return static_cast<uint16_t>(f_[off] | f_[off + 1] << 8);
    }
    uint32_t u32(uint64_t off) const {
        need(off, 4, "ELF 標頭");
        return uint32_t{f_[off]} | uint32_t{f_[off + 1]} << 8 | uint32_t{f_[off + 2]} << 16 |
               uint32_t{f_[off + 3]} << 24;
    }
    const std::vector<uint8_t>& bytes() const { return f_; }

  private:
    const std::vector<uint8_t>& f_;
};

// 在符號表裡找名字叫 name 的符號。沒有符號表或找不到時回傳空的。
std::optional<uint32_t> find_symbol(const Reader& r, std::string_view name) {
    const uint32_t shoff = r.u32(32);
    const uint16_t shentsize = r.u16(46), shnum = r.u16(48);
    if (shoff == 0 || shnum == 0) return std::nullopt;  // strip 過：沒有 section header
    if (shentsize != kShdrSize) throw ElfError("section header 的大小不是 40 位元組");
    r.need(shoff, uint64_t{shnum} * kShdrSize, "section header 表");
    for (uint16_t i = 0; i < shnum; ++i) {
        const uint64_t sh = shoff + uint64_t{i} * kShdrSize;
        if (r.u32(sh + 4) != kShtSymtab) continue;
        const uint32_t symoff = r.u32(sh + 16), symsize = r.u32(sh + 20), link = r.u32(sh + 24);
        if (link >= shnum) throw ElfError("符號表連到不存在的字串表");
        const uint64_t str = shoff + uint64_t{link} * kShdrSize;
        if (r.u32(str + 4) != kShtStrtab) throw ElfError("符號表連到的段不是字串表");
        const uint32_t stroff = r.u32(str + 16), strsize = r.u32(str + 20);
        r.need(symoff, symsize, "符號表");
        r.need(stroff, strsize, "字串表");
        for (uint64_t s = symoff; s + kSymSize <= uint64_t{symoff} + symsize; s += kSymSize) {
            const uint32_t nameoff = r.u32(s);
            if (nameoff >= strsize) continue;
            // 字串表裡的名字以 '\0' 結尾；最多比到字串表的結尾。
            const char* p = reinterpret_cast<const char*>(r.bytes().data() + stroff + nameoff);
            const size_t max = strsize - nameoff;
            size_t len = 0;
            while (len < max && p[len] != '\0') ++len;
            if (std::string_view(p, len) == name) return r.u32(s + 4);  // st_value
        }
    }
    return std::nullopt;
}

}  // namespace

ElfImage load_elf(const std::vector<uint8_t>& file) {
    const Reader r(file);
    if (file.size() < 4 || file[0] != 0x7F || file[1] != 'E' || file[2] != 'L' || file[3] != 'F')
        throw ElfError("不是 ELF 檔（開頭不是 0x7F 'E' 'L' 'F'）");
    r.need(0, kEhdrSize, "ELF 標頭");
    if (r.u8(4) != kClass32)
        throw ElfError("不是 32 位元 ELF（EI_CLASS 不是 ELFCLASS32；RV64 的程式？）");
    if (r.u8(5) != kLittleEndian) throw ElfError("不是小端序的 ELF");
    if (r.u16(16) != kTypeExec) throw ElfError("不是可執行檔（e_type 不是 ET_EXEC；.o 要先連結）");
    if (r.u16(18) != kMachineRiscv)
        throw ElfError("不是 RISC-V 的 ELF（e_machine = " + std::to_string(r.u16(18)) + "）");
    // 不看 e_flags 的 RVC 位元：它只表示檔案裡「可能」有壓縮指令。官方的 rv32mi-p-ma_fetch 就有
    // 這個位元，程式先讀 misa 確認沒有 C 擴充再決定怎麼測；真的遇到壓縮指令時是非法指令例外。

    ElfImage img;
    img.entry = r.u32(24);
    const uint32_t phoff = r.u32(28);
    const uint16_t phentsize = r.u16(42), phnum = r.u16(44);
    if (phnum > 0 && phentsize != kPhdrSize) throw ElfError("program header 的大小不是 32 位元組");
    if (phnum > 0) r.need(phoff, uint64_t{phnum} * kPhdrSize, "program header 表");
    for (uint16_t i = 0; i < phnum; ++i) {
        const uint64_t ph = phoff + uint64_t{i} * kPhdrSize;
        if (r.u32(ph) != kPtLoad) continue;  // 只有 PT_LOAD 要放進記憶體
        const uint32_t offset = r.u32(ph + 4), paddr = r.u32(ph + 12);
        const uint32_t filesz = r.u32(ph + 16), memsz = r.u32(ph + 20);
        if (filesz > memsz) throw ElfError("段的檔案大小比記憶體大小還大");
        r.need(offset, filesz, "段的內容");
        // 沒有 MMU：用實體位址 p_paddr（riscv-tests 的虛擬、實體位址相同）。
        ElfSegment seg;
        seg.addr = paddr;
        seg.memsz = memsz;
        seg.bytes.assign(file.begin() + offset, file.begin() + offset + filesz);
        img.segments.push_back(std::move(seg));
    }
    img.tohost = find_symbol(r, "tohost");
    return img;
}

ElfImage load_elf_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw ElfError("打不開檔案：" + path);
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(f),
                                     std::istreambuf_iterator<char>()};
    return load_elf(bytes);
}

}  // namespace bitexact
