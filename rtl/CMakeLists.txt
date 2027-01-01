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
# Debug 建置也讓「每個週期都會跑到」的那些檔案開 -O1（Verilator 分得出來：OPT_FAST），RTL 測試快好幾倍；
# 只在開頭跑一次的檔案（名字有 __Slow）很長，開了重編要多花一分多鐘，不開。sanitizer 兩種都照樣開著。
set(rtl_opt "")
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(rtl_opt OPT_FAST -O1)
endif()
set(OBJCACHE_ENABLED OFF CACHE BOOL "不讓 verilate() 把 ccache 套到整個專案" FORCE)

# verilate() 只在參數改變時重新列出「產生了哪些 C++ 檔」；RTL 改了之後要是多產生一個檔案（例如常數表 V*__ConstPool），
# 增量建置就會少編它，連結時找不到符號。所以 .sv 的內容一變，就刪掉每個模組的那份清單，讓 verilate() 重列一次。
# 內容沒變的 C++ 檔 Verilator 不會重寫，不會多花編譯時間。
file(GLOB rtl_files CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.sv ${CMAKE_CURRENT_SOURCE_DIR}/sva/*.sv
     ${CMAKE_CURRENT_SOURCE_DIR}/cov/*.sv)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${rtl_files})
set(rtl_hash "")
foreach(f ${rtl_files})
    file(SHA256 ${f} h)
    string(APPEND rtl_hash "${h}")
endforeach()
if(NOT rtl_hash STREQUAL "$CACHE{BITEXACT_RTL_HASH}")
    file(GLOB lists ${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/bitexact_rtl.dir/V*.dir/V*_copy.cmake)
    if(lists)
        file(REMOVE ${lists})
    endif()
    set(BITEXACT_RTL_HASH "${rtl_hash}" CACHE INTERNAL "上次列出 Verilator 產物時 rtl/*.sv 的內容")
endif()

add_library(bitexact_rtl STATIC)

# 斷言（Step 29）：rtl/sva/ 用 bind 掛上去，和設計一起編；--assert 讓它們每個週期都檢查。違規時印出是哪一條，
# 模擬器裡的 RTL（--npu-model=rtl）會直接停下來，測試則記成失敗（test/rtl/dut.h）。
set(sva_gemm sva/sram_sva.sv sva/gemm_ctrl_sva.sv sva/gemm_sva.sv sva/bind_gemm.sv)
set(sva_npu_core ${sva_gemm} sva/dma_sva.sv sva/npu_core_sva.sv sva/bind_npu.sv)

# RTL 的覆蓋率（Step 29，scripts/rtl_coverage.sh）：行、翻轉、covergroup（rtl/cov/）。多出很多計數器，慢好幾倍，平常不開。
option(BITEXACT_RTL_COVERAGE "RTL 的行、翻轉、功能覆蓋率" OFF)
set(rtl_cov "")
if(BITEXACT_RTL_COVERAGE)
    set(rtl_cov --coverage-line --coverage-toggle --coverage-user)
    list(APPEND sva_npu_core cov/npu_core_cov.sv cov/gemm_ctrl_cov.sv cov/bind_cov.sv)
endif()

# 每個頂層模組一次 verilate()：-Wall 把可疑的寫法（寬度不合、該用 <= 卻用 =）都當錯誤；
# -y：頂層用到的其他模組（例如 requant 用 sat_clamp）到這個目錄找同名的檔案；
# TRACE_FST 讓測試可以錄波形（預設不錄，見 test/rtl/dut.h）。
foreach(top lane_buffer line_buffer read_ahead dma_window sat_clamp skew_delay requant mac_array gemm addr_gen avg_div ppu npu_core)
    verilate(bitexact_rtl
        PREFIX V${top}
        TOP_MODULE ${top}
        TRACE_FST
        ${rtl_opt}
        SOURCES npu_pkg.sv ${top}.sv ${sva_${top}}
        VERILATOR_ARGS -Wall --assert ${rtl_cov} -y ${CMAKE_CURRENT_SOURCE_DIR})
endforeach()
# 有參數 N 的模組另外編成小的 N：規格的手算例子是 N = 2，而且寬度與延遲都由 N 算出來，要用不同的 N 驗。
foreach(variant mac_array:2 mac_array:4 gemm:2)
    string(REPLACE ":" ";" variant ${variant})
    list(GET variant 0 top)
    list(GET variant 1 n)
    verilate(bitexact_rtl
        PREFIX V${top}_n${n}
        TOP_MODULE ${top}
        TRACE_FST
        ${rtl_opt}
        SOURCES npu_pkg.sv ${top}.sv ${sva_${top}}
        VERILATOR_ARGS -Wall --assert -y ${CMAKE_CURRENT_SOURCE_DIR} -GN=${n})
endforeach()
# line_buffer 預設是 OBUF 的樣子；WBUF 的埠 0 還要讀 12 個位元組。
verilate(bitexact_rtl
    PREFIX Vline_buffer_wbuf
    TOP_MODULE line_buffer
    TRACE_FST
    ${rtl_opt}
    SOURCES npu_pkg.sv line_buffer.sv
    VERILATOR_ARGS -Wall --assert -y ${CMAKE_CURRENT_SOURCE_DIR} -GRD0=12)
# 檢查模組自己也各編一份，當成頂層：測試直接撥它的輸入，故意違規，確認每一條斷言真的會叫（test/rtl/test_sva.cpp）。
foreach(top sram_sva dma_sva gemm_ctrl_sva gemm_sva npu_core_sva)
    verilate(bitexact_rtl
        PREFIX V${top}
        TOP_MODULE ${top}
        TRACE_FST
        ${rtl_opt}
        SOURCES npu_pkg.sv sva/${top}.sv
        VERILATOR_ARGS -Wall --assert)
endforeach()
# 用它的人（test/rtl/）把產生的標頭當成系統標頭：不對別人的標頭開警告。
get_target_property(rtl_includes bitexact_rtl INCLUDE_DIRECTORIES)
if(BITEXACT_RTL_COVERAGE)
    target_compile_definitions(bitexact_rtl INTERFACE BITEXACT_RTL_COVERAGE)
endif()
target_include_directories(bitexact_rtl SYSTEM INTERFACE ${rtl_includes})
