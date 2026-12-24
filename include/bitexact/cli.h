// 命令列共用的部分：bitexact（src/main.cpp）與 bitexact-tlm（tlm/main.cpp，Step 40）的參數與結果要一樣。
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "bitexact/system.h"

namespace bitexact {

// 只收十進位的正整數：strtoull 會接受前面的空白、'+'、'-'（"-1" 變成 2^64 - 1），所以先自己檢查。
std::optional<uint64_t> parse_count(const char* s);

// 印出 PASS／FAIL／TIMEOUT 與出錯時的線索（stderr），回傳結束碼：0 = 通過、1 = 沒有、2 = 程式的輸出寫不出去。
// pc：停下來時的 PC。
int report_run(const std::string& path, const RunResult& r, uint32_t pc);

}  // namespace bitexact
