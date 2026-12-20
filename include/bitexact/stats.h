// 執行統計（Step 10）：跑了幾條指令、花多少時間、每秒幾百萬條（MIPS）。
#pragma once

#include <cstdint>
#include <string>

namespace bitexact {

struct RunStats {
    uint64_t insns = 0;    // 退休的指令數（= RunResult::steps）
    double seconds = 0.0;  // 牆上時間（steady_clock），只算 System::run，不算載入 ELF
};

// 一行文字，給人看，也給 scripts/bench.sh 解析：
//   STATS    48000000 條指令、1.000 秒、48.00 MIPS
std::string format_stats(const RunStats& s);

// 解碼快取的命中次數（Step 10）：
//   STATS    解碼快取命中 990 次、沒命中 10 次（命中率 99.00 %）
std::string format_cache_stats(uint64_t hits, uint64_t misses);

}  // namespace bitexact
