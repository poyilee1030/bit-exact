# bit-exact：RV32IM 指令集模擬器與 NPU C-Model。
cmake_minimum_required(VERSION 3.22)
project(bitexact VERSION 0.1.0 LANGUAGES CXX C)

# C++20：<bit>（std::bit_cast、std::countl_zero）與有號數的二補數語意（P1236）都從這版開始。
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# C 只用在韌體的 x86 版（fw/）：和交叉編譯的韌體同一份原始碼。
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Debug / Release / RelWithDebInfo" FORCE)
endif()

# 警告一律當錯誤：CI 用 GCC 與 clang 各建一次，任一個有警告就失敗。
add_compile_options(-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)

# Debug 開 AddressSanitizer 與 UndefinedBehaviorSanitizer。
# 模擬器大量做移位與有號／無號轉換；未定義行為會讓模型「在這台電腦上剛好對」，
# 所以單元測試都在 sanitizer 下跑，而且遇到 UB 就中止（-fno-sanitize-recover）。
option(BITEXACT_SANITIZE "Debug 建置開 ASan + UBSan" ON)
if(BITEXACT_SANITIZE AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

# 程式碼覆蓋率（Step 28）：GCC 在每一段直線程式後面加一個計數器，跑完把次數寫進 .gcda，gcovr 讀出來。
# 不最佳化，行才對得上；和 sanitizer 分開（用 Release 建，scripts/code_coverage.sh）。
option(BITEXACT_COVERAGE "GCC 的程式碼覆蓋率（--coverage）" OFF)
if(BITEXACT_COVERAGE)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        message(FATAL_ERROR "BITEXACT_COVERAGE 要用 GCC 建（clang 的格式 gcovr 讀不了）")
    endif()
    add_compile_options(--coverage -O0)
    add_link_options(--coverage)
endif()

# 模擬器的核心邏輯放在靜態函式庫，執行檔與單元測試都連它：同一份程式碼只編一次，
# 單元測試測到的就是執行檔用的那一份。
# NPU 模型自己的部分。另外列出來，因為給 QEMU 用的函式庫（下面的 bitexact_npu）也編同一份。
set(NPU_MODEL_SOURCES
    src/npu/conv.cpp
    src/npu/device.cpp
    src/npu/dma.cpp
    src/npu/layer_config.cpp
    src/npu/layers.cpp
    src/npu/mac_array.cpp
    src/npu/model.cpp
    src/npu/quant.cpp
    src/npu/tiling.cpp)
add_library(bitexact_core STATIC
    src/branch_predictor.cpp
    src/bus.cpp
    src/cli.cpp
    src/clint.cpp
    src/console.cpp
    src/csr.cpp
    src/decode.cpp
    src/elf.cpp
    src/hart.cpp
    src/npu/explain.cpp
    src/pipeline.cpp
    src/ram.cpp
    src/stats.cpp
    src/system.cpp
    src/trace.cpp
    src/tohost.cpp
    src/trap.cpp
    src/version.cpp
    ${NPU_MODEL_SOURCES})
# PUBLIC：連到 bitexact_core 的目標（執行檔、測試）也自動拿到 include/ 這個標頭路徑。
target_include_directories(bitexact_core PUBLIC include)
# PRIVATE：這個巨集只有編 bitexact_core 自己時看得到。
target_compile_definitions(bitexact_core PRIVATE BITEXACT_VERSION="${PROJECT_VERSION}")

add_executable(bitexact src/main.cpp)
target_link_libraries(bitexact PRIVATE bitexact_core)

# NPU 模型的共享函式庫（Step 45）：QEMU 執行時載入它（include/bitexact/npu/c_api.h）。
# 一定不開 sanitizer 與覆蓋率：QEMU 沒有開，載不進有開的函式庫。
add_library(bitexact_npu SHARED src/npu/c_api.cpp ${NPU_MODEL_SOURCES})
target_include_directories(bitexact_npu PUBLIC include)
target_compile_options(bitexact_npu PRIVATE -fvisibility=hidden -fno-sanitize=all
                       -fno-profile-arcs -fno-test-coverage)
target_link_options(bitexact_npu PRIVATE -fno-sanitize=all -Wl,--no-undefined
                    -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/npu/c_api.map)
set_target_properties(bitexact_npu PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/npu/c_api.map)

# RTL（Step 20 起）：要 Verilator。關掉時模擬器照樣建得起來，只是沒有 --npu-model=rtl（Step 26）。
option(BITEXACT_RTL "建置 rtl/ 與它的測試（要 Verilator）" ON)
if(BITEXACT_RTL)
    add_subdirectory(rtl)
    add_library(bitexact_rtl_engine STATIC src/npu/rtl_engine.cpp)
    target_link_libraries(bitexact_rtl_engine PUBLIC bitexact_core PRIVATE bitexact_rtl)
    target_link_libraries(bitexact PRIVATE bitexact_rtl_engine)
    target_compile_definitions(bitexact PRIVATE BITEXACT_HAVE_RTL)
endif()

# SystemC／TLM 平台（Step 39 起）：要 libsystemc-dev。沒有裝就略過，模擬器照樣建得起來。
# 各章的突變示範只複製一部分的目錄出去改，沒有 tlm/ 時也略過。
option(BITEXACT_TLM "建置 tlm/ 與它的測試（要 SystemC）" ON)
if(BITEXACT_TLM AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tlm)
    find_path(SYSTEMC_INCLUDE_DIR systemc)
    find_library(SYSTEMC_LIBRARY systemc)
    if(NOT SYSTEMC_INCLUDE_DIR OR NOT SYSTEMC_LIBRARY)
        message(WARNING "找不到 SystemC，不建 bitexact-tlm；要的話 apt install libsystemc-dev")
        set(BITEXACT_TLM OFF)
    else()
        add_subdirectory(tlm)
    endif()
endif()

# 把隨機層寫成檔案（Step 46），給 QEMU 與 Linux 驅動的測試當題目。Linux 那一組不建 test/，所以放在這裡。
add_executable(dump_random_layers EXCLUDE_FROM_ALL test/tools/dump_random_layers.cpp)
target_link_libraries(dump_random_layers PRIVATE bitexact_core)

# 只要模型的時候可以關掉（Step 48：Linux 那一組回歸只用 bitexact_npu），就不需要裸機的 RISC-V 編譯器與 GoogleTest。
option(BITEXACT_TESTS "建置 test/ 的單元測試與 fw/ 的韌體" ON)
if(BITEXACT_TESTS)
    enable_testing()
    add_subdirectory(test)
    add_subdirectory(fw)
    if(BITEXACT_RTL)
        add_subdirectory(test/rtl)
    endif()
    if(BITEXACT_TLM)
        add_subdirectory(test/tlm)
    endif()
endif()
