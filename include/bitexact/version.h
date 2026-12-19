// 版本字串：由 CMake 的 project(VERSION) 決定，main 的 --version 與測試都讀這裡。
#pragma once  // 同一個標頭只會被 include 一次（取代 #ifndef/#define/#endif 的 include guard）

#include <string_view>

// 本 repo 的程式都放在 bitexact 命名空間裡，避免和標準函式庫或 GoogleTest 的名字撞在一起。
namespace bitexact {

// 回傳 "0.1.0" 這種字串。std::string_view 是「指向一段字元的指標＋長度」，不複製、不配置記憶體。
std::string_view version();

}  // namespace bitexact
