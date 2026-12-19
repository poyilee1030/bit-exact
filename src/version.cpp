#include "bitexact/version.h"

namespace bitexact {

// BITEXACT_VERSION 由 CMakeLists.txt 的 target_compile_definitions 傳進來（-DBITEXACT_VERSION="0.1.0"）。
// 字串常數存在程式的唯讀區，整個程式執行期間都在，回傳指向它的 string_view 是安全的。
std::string_view version() {
    return BITEXACT_VERSION;
}

}  // namespace bitexact
