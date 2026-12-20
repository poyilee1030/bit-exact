// ELF32 載入器。標準答案來自三個獨立的工具：objcopy -O binary（記憶體內容）、nm（符號位址）、
// strip（沒有符號表的版本）；它們在建置時由 test/CMakeLists.txt 產生。
#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "bitexact/elf.h"

using bitexact::ElfError;
using bitexact::ElfImage;
using bitexact::load_elf;

namespace {

const std::string kDir = BITEXACT_ASM_DIR;

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

// nm 的輸出：「位址 型別 名稱」。
std::map<std::string, uint32_t> read_nm(const std::string& path) {
    std::map<std::string, uint32_t> syms;
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string addr, type, name;
        if (in >> addr >> type >> name)
            syms[name] = static_cast<uint32_t>(std::stoul(addr, nullptr, 16));
    }
    return syms;
}

// 把 image 的所有段攤平成「從 base 開始」的位元組陣列（.bss 補 0），和 objcopy 的結果比。
std::vector<uint8_t> flatten(const ElfImage& img, uint32_t base, size_t size) {
    std::vector<uint8_t> mem(size, 0);
    for (const auto& seg : img.segments) {
        for (size_t k = 0; k < seg.bytes.size(); ++k) {
            const size_t at = seg.addr - base + k;
            if (at < mem.size()) mem[at] = seg.bytes[k];
        }
    }
    return mem;
}

// 改檔案裡的一個位元組，看載入器會不會拒收。
std::string reject_reason(std::vector<uint8_t> file) {
    try {
        load_elf(file);
    } catch (const ElfError& e) {
        return e.what();
    }
    return "（沒有拒收）";
}

TEST(Elf, LoadsWhatObjcopySees) {
    const ElfImage img = load_elf(read_file(kDir + "/elf_sample.elf"));
    const auto bin = read_file(kDir + "/elf_sample.bin");
    ASSERT_FALSE(bin.empty());
    EXPECT_EQ(flatten(img, 0x80000000u, bin.size()), bin);
}

TEST(Elf, EntryAndTohostMatchNm) {
    const ElfImage img = load_elf(read_file(kDir + "/elf_sample.elf"));
    const auto syms = read_nm(kDir + "/elf_sample.nm");
    ASSERT_TRUE(syms.count("_start") && syms.count("tohost"));
    EXPECT_EQ(img.entry, syms.at("_start"));
    ASSERT_TRUE(img.tohost.has_value());
    EXPECT_EQ(*img.tohost, syms.at("tohost"));
}

TEST(Elf, SegmentsCarryBssAsMemszBeyondFileBytes) {
    const ElfImage img = load_elf(read_file(kDir + "/elf_sample.elf"));
    const auto syms = read_nm(kDir + "/elf_sample.nm");
    ASSERT_EQ(img.segments.size(), 2u);  // .text；.tohost + .data + .bss
    EXPECT_EQ(img.segments[0].addr, 0x80000000u);
    const auto& data = img.segments[1];
    EXPECT_GT(data.memsz, data.bytes.size());            // .bss 在檔案裡沒有內容
    EXPECT_EQ(data.addr + data.memsz, syms.at("_end"));  // 段的終點就是連結腳本的 _end
}

TEST(Elf, StrippedFileHasNoTohost) {
    const ElfImage img = load_elf(read_file(kDir + "/elf_sample.stripped"));
    EXPECT_FALSE(img.tohost.has_value());
    EXPECT_EQ(img.entry, 0x80000000u);
}

TEST(Elf, RejectsWhatItCannotLoad) {
    const auto good = read_file(kDir + "/elf_sample.elf");
    ASSERT_GT(good.size(), 64u);

    EXPECT_NE(reject_reason({'h', 'e', 'l', 'l', 'o'}).find("不是 ELF"), std::string::npos);
    auto bad = good;
    bad[1] = 'X';  // 魔術數字
    EXPECT_NE(reject_reason(bad).find("不是 ELF"), std::string::npos);
    bad = good;
    bad[4] = 2;  // EI_CLASS = ELFCLASS64
    EXPECT_NE(reject_reason(bad).find("32 位元"), std::string::npos);
    bad = good;
    bad[5] = 2;  // EI_DATA = 大端序
    EXPECT_NE(reject_reason(bad).find("小端序"), std::string::npos);
    bad = good;
    bad[16] = 1;  // e_type = ET_REL（.o 檔）
    EXPECT_NE(reject_reason(bad).find("執行檔"), std::string::npos);
    bad = good;
    bad[18] = 62;  // e_machine = x86-64
    bad[19] = 0;
    EXPECT_NE(reject_reason(bad).find("RISC-V"), std::string::npos);
}

TEST(Elf, RejectsContentOutsideTheFile) {
    const auto good = read_file(kDir + "/elf_sample.elf");
    // 只留前 100 個位元組：program header 還在，但段的內容不在檔案裡。
    const std::vector<uint8_t> cut(good.begin(), good.begin() + 100);
    EXPECT_NE(reject_reason(cut).find("超出檔案"), std::string::npos);
    // 只有 20 個位元組：連 ELF 標頭都不完整。
    const std::vector<uint8_t> tiny(good.begin(), good.begin() + 20);
    EXPECT_NE(reject_reason(tiny).find("超出檔案"), std::string::npos);
}

uint32_t get32(const std::vector<uint8_t>& f, size_t off) {
    return uint32_t{f[off]} | uint32_t{f[off + 1]} << 8 | uint32_t{f[off + 2]} << 16 |
           uint32_t{f[off + 3]} << 24;
}
void put32(std::vector<uint8_t>& f, size_t off, uint32_t v) {
    for (size_t i = 0; i < 4; ++i) f[off + i] = static_cast<uint8_t>(v >> (8 * i));
}

TEST(Elf, SymbolTableMustLinkToAStringTable) {
    // 把 .symtab 的 sh_link 指向它自己：連到的段不是字串表，名字會從亂七八糟的位元組讀出來。
    auto bad = read_file(kDir + "/elf_sample.elf");
    const uint32_t shoff = get32(bad, 32);
    const uint16_t shnum = static_cast<uint16_t>(bad[48] | bad[49] << 8);
    bool patched = false;
    for (uint32_t i = 0; i < shnum; ++i) {
        const size_t sh = shoff + size_t{i} * 40;
        if (get32(bad, sh + 4) == 2) {  // SHT_SYMTAB
            put32(bad, sh + 24, i);
            patched = true;
        }
    }
    ASSERT_TRUE(patched);
    EXPECT_NE(reject_reason(bad).find("不是字串表"), std::string::npos);
}

TEST(Elf, NoProgramHeadersIgnoresTheirOffset) {
    // e_phnum = 0：program header 表是空的，e_phoff 指到哪裡都不該檢查。
    auto f = read_file(kDir + "/elf_sample.elf");
    f[44] = 0;
    f[45] = 0;
    put32(f, 28, 0xFFFF0000u);
    const ElfImage img = load_elf(f);
    EXPECT_TRUE(img.segments.empty());
    EXPECT_TRUE(img.tohost.has_value());
}

TEST(Elf, MissingFileIsAnElfError) {
    EXPECT_THROW(bitexact::load_elf_file(kDir + "/no_such_file.elf"), ElfError);
}

}  // namespace
