# GoogleTest 用 apt 的 libgtest-dev（決策 D2，docs/planning-review.md）。
find_package(GTest 1.11 REQUIRED)
include(GoogleTest)

add_executable(bitexact_tests
    test_branch_predictor.cpp
    test_bus.cpp
    test_clint.cpp
    test_console.cpp
    test_conv2d.cpp
    test_conv_vectors.cpp
    test_csr.cpp
    test_decode_cache.cpp
    test_decode.cpp
    test_depthwise.cpp
    test_elf.cpp
    test_layers.cpp
    test_mac_array.cpp
    test_tiling.cpp
    test_npu_c_api.cpp
    test_npu_device.cpp
    test_interrupt.cpp
    test_hart.cpp
    test_model_format.cpp
    test_muldiv.cpp
    test_npu_regs.cpp
    test_pipeline.cpp
    test_quant_vectors.cpp
    test_requantize.cpp
    test_smoke.cpp
    test_stats.cpp
    test_system.cpp
    test_tensor.cpp
    test_tohost.cpp
    test_trace.cpp
    test_trap.cpp)
# 測試讀的資料檔（scripts/ 產生的向量表）放在 test/vectors/。
target_compile_definitions(bitexact_tests PRIVATE BITEXACT_VECTOR_DIR="${CMAKE_CURRENT_SOURCE_DIR}/vectors"
                                                  BITEXACT_MODEL_DIR="${CMAKE_SOURCE_DIR}/models")
# 驗收用的組語（test/asm/*.S）：用交叉工具鏈組譯、連結到 0x80000000，再 objcopy 成純二進位，
# test_hart.cpp 直接把它載進 RAM。找不到工具鏈就停下來：沒有它，驗收測試沒辦法跑。
find_program(RV_GCC riscv64-unknown-elf-gcc)
find_program(RV_OBJCOPY riscv64-unknown-elf-objcopy)
if(NOT RV_GCC OR NOT RV_OBJCOPY)
    message(FATAL_ERROR "找不到 riscv64-unknown-elf-gcc / -objcopy；跑 scripts/check_host_env.sh 看怎麼安裝")
endif()
set(ASM_OUT ${CMAKE_CURRENT_BINARY_DIR}/asm)
set(ASM_BINS)
foreach(name sum_1_to_10 trap_mcause)
    set(src ${CMAKE_CURRENT_SOURCE_DIR}/asm/${name}.S)
    add_custom_command(
        OUTPUT ${ASM_OUT}/${name}.bin
        COMMAND ${CMAKE_COMMAND} -E make_directory ${ASM_OUT}
        COMMAND ${RV_GCC} -march=rv32i_zicsr -mabi=ilp32 -nostdlib -Wl,-Ttext=0x80000000
                -o ${ASM_OUT}/${name}.elf ${src}
        COMMAND ${RV_OBJCOPY} -O binary ${ASM_OUT}/${name}.elf ${ASM_OUT}/${name}.bin
        DEPENDS ${src}
        COMMENT "組譯 test/asm/${name}.S"
        VERBATIM)
    list(APPEND ASM_BINS ${ASM_OUT}/${name}.bin)
endforeach()
# ELF 載入器的測試檔：用照 riscv-tests 寫的連結腳本連結（.text、.tohost、.data、.bss），
# 另外用三個獨立的工具產生標準答案：objcopy（記憶體內容）、nm（符號位址）、strip（沒有符號表的版本）。
find_program(RV_NM riscv64-unknown-elf-nm)
find_program(RV_STRIP riscv64-unknown-elf-strip)
if(NOT RV_NM OR NOT RV_STRIP)
    message(FATAL_ERROR "找不到 riscv64-unknown-elf-nm / -strip；跑 scripts/check_host_env.sh 看怎麼安裝")
endif()
add_custom_command(
    OUTPUT ${ASM_OUT}/elf_sample.elf ${ASM_OUT}/elf_sample.bin ${ASM_OUT}/elf_sample.nm
           ${ASM_OUT}/elf_sample.stripped
    COMMAND ${CMAKE_COMMAND} -E make_directory ${ASM_OUT}
    COMMAND ${RV_GCC} -march=rv32i_zicsr -mabi=ilp32 -nostdlib
            -T ${CMAKE_CURRENT_SOURCE_DIR}/asm/elf_sample.ld
            -o ${ASM_OUT}/elf_sample.elf ${CMAKE_CURRENT_SOURCE_DIR}/asm/elf_sample.S
    COMMAND ${RV_OBJCOPY} -O binary ${ASM_OUT}/elf_sample.elf ${ASM_OUT}/elf_sample.bin
    COMMAND ${RV_NM} ${ASM_OUT}/elf_sample.elf > ${ASM_OUT}/elf_sample.nm
    COMMAND ${RV_STRIP} -o ${ASM_OUT}/elf_sample.stripped ${ASM_OUT}/elf_sample.elf
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/asm/elf_sample.S ${CMAKE_CURRENT_SOURCE_DIR}/asm/elf_sample.ld
    COMMENT "組譯 test/asm/elf_sample.S（ELF 載入器的測試檔）")
list(APPEND ASM_BINS ${ASM_OUT}/elf_sample.elf)
# 用 elf_sample.ld 連結成 ELF、交給 System 跑到 tohost 的小程式：
#   muldiv_sweep：M 擴充的掃描程式（Step 8），回歸裡也拿它和 Spike 逐指令比對
#   console_hello：往 console 寫 "Hi\n"（Step 9）
#   console_regs：console 的每一個暫存器讀寫一遍，回歸裡和 Spike 逐指令比對（Step 9）
#   selfmod：自己改寫自己的程式，解碼快取要看到新的指令（Step 10），回歸裡也和 Spike 比
#   npu_relu：經 MMIO 啟動 NPU 跑一層，量出第幾條指令看得到 DONE（Step 17）
#   npu_irq：同一層改用中斷，量出核心在哪一條指令之前進 trap（Step 18）
#   npu_access_width：對 NPU 讀寫 1、2 個位元組，核心要收到 access fault（Step 45），模擬器與 QEMU 都跑
#   mip：開機時的 mip、寫 mip、設好 mtimecmp 之後的 mip，回歸裡和 Spike 比（Step 35）
#   wfi_race：計時器中斷落在「查旗標」與 wfi 之間的每一個位置，都要醒得來（Step 35）；wfi_race_bad 是會睡死的寫法
foreach(name muldiv_sweep console_hello console_regs selfmod mip npu_relu npu_irq npu_access_width wfi_race wfi_race_bad)
    add_custom_command(
        OUTPUT ${ASM_OUT}/${name}.elf
        COMMAND ${CMAKE_COMMAND} -E make_directory ${ASM_OUT}
        COMMAND ${RV_GCC} -march=rv32im_zicsr_zifencei -mabi=ilp32 -nostdlib
                -I${CMAKE_CURRENT_SOURCE_DIR}/asm -T ${CMAKE_CURRENT_SOURCE_DIR}/asm/elf_sample.ld
                -o ${ASM_OUT}/${name}.elf ${CMAKE_CURRENT_SOURCE_DIR}/asm/${name}.S
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/asm/${name}.S ${CMAKE_CURRENT_SOURCE_DIR}/asm/wfi_race.inc ${CMAKE_CURRENT_SOURCE_DIR}/asm/elf_sample.ld
        COMMENT "組譯 test/asm/${name}.S"
        VERBATIM)
    list(APPEND ASM_BINS ${ASM_OUT}/${name}.elf)
endforeach()
add_custom_target(bitexact_asm DEPENDS ${ASM_BINS})
add_dependencies(bitexact_tests bitexact_asm)
target_compile_definitions(bitexact_tests PRIVATE BITEXACT_ASM_DIR="${ASM_OUT}")

target_link_libraries(bitexact_tests PRIVATE bitexact_core bitexact_npu GTest::gtest_main)
# 每個 TEST 在 ctest 裡是一項，失敗時 ctest 直接列出名字。
gtest_discover_tests(bitexact_tests)

# 把隨機層寫成檔案（Step 46），給 QEMU 與 Linux 驅動的測試當題目。
add_executable(dump_random_layers tools/dump_random_layers.cpp)
target_link_libraries(dump_random_layers PRIVATE bitexact_core)
