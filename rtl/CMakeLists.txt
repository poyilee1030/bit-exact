# RTL（SystemVerilog）→ C++：Verilator 把每個頂層模組編成一個 C++ 類別（V<模組名>），測試程式直接 new 它。
#
# 找不到 Verilator 就停下來，和交叉編譯器一樣：沒有它，RTL 的驗收沒辦法跑。
# 只想建模擬器時用 -DBITEXACT_RTL=OFF 跳過整個 rtl/。
if(POLICY CMP0144)  # CMake 3.27 起：find_package 也看全大寫的 VERILATOR_ROOT（verilate() 自己會設它），明說照新的做，不印警告
    cmake_policy(SET CMP0144 NEW)
endif()
find_package(verilator 5.050 QUIET HINTS $ENV{VERILATOR_ROOT})
if(NOT verilator_FOUND)
    message(FATAL_ERROR "找不到 Verilator 5.050 以上：跑 scripts/build_verilator.sh，並把它的 bin 加進 PATH"
                        "（docs/setup.md）；只建模擬器可以加 -DBITEXACT_RTL=OFF")
endif()

# Verilator 產生的 C++ 不是我們寫的，過不了 -Wconversion 這類警告：這個目錄把繼承來的編譯選項清掉，
# 只留 sanitizer。我們自己寫的測試在 test/rtl/，警告照樣全開。
set_property(DIRECTORY PROPERTY COMPILE_OPTIONS "")
if(BITEXACT_SANITIZE AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
endif()
set(OBJCACHE_ENABLED OFF CACHE BOOL "不讓 verilate() 把 ccache 套到整個專案" FORCE)

add_library(bitexact_rtl STATIC)
# 每個頂層模組一次 verilate()：-Wall 把可疑的寫法（寬度不合、該用 <= 卻用 =）都當錯誤；
# -y：頂層用到的其他模組（例如 requant 用 sat_clamp）到這個目錄找同名的檔案；
# TRACE_FST 讓測試可以錄波形（預設不錄，見 test/rtl/dut.h）。
foreach(top sat_clamp skew_delay requant mac_array)
    verilate(bitexact_rtl
        PREFIX V${top}
        TOP_MODULE ${top}
        TRACE_FST
        SOURCES npu_pkg.sv ${top}.sv
        VERILATOR_ARGS -Wall -y ${CMAKE_CURRENT_SOURCE_DIR})
endforeach()
# MAC 陣列另外編成 N = 2 與 N = 4：手算例子是 N = 2，而且寬度與延遲都由 N 算出來，要用不同的 N 驗。
foreach(n 2 4)
    verilate(bitexact_rtl
        PREFIX Vmac_array_n${n}
        TOP_MODULE mac_array
        TRACE_FST
        SOURCES npu_pkg.sv mac_array.sv
        VERILATOR_ARGS -Wall -y ${CMAKE_CURRENT_SOURCE_DIR} -GN=${n})
endforeach()
# 用它的人（test/rtl/）把產生的標頭當成系統標頭：不對別人的標頭開警告。
get_target_property(rtl_includes bitexact_rtl INCLUDE_DIRECTORIES)
target_include_directories(bitexact_rtl SYSTEM INTERFACE ${rtl_includes})
