#include "bitexact/stats.h"

#include <cinttypes>
#include <cstdio>

namespace bitexact {

std::string format_stats(const RunStats& s) {
    char line[128];
    if (s.seconds > 0.0) {
        const double mips = static_cast<double>(s.insns) / s.seconds / 1e6;
        std::snprintf(line, sizeof line, "STATS    %" PRIu64 " 條指令、%.3f 秒、%.2f MIPS", s.insns,
                      s.seconds, mips);
    } else {
        // 計時器量到 0：不除（除了會得到 inf），直接說量不出來。
        std::snprintf(line, sizeof line, "STATS    %" PRIu64 " 條指令、%.3f 秒、MIPS 無法計算（時間太短）",
                      s.insns, s.seconds);
    }
    return line;
}

}  // namespace bitexact
