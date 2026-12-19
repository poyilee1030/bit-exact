// 版本字串：由 CMake 的 project(VERSION) 決定，main 的 --version 與測試都讀這裡。
#pragma once

#include <string_view>

namespace bitexact {

std::string_view version();

}  // namespace bitexact
