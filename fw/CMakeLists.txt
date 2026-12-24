# 韌體（Step 9）：同一份 C 程式建兩種。
#   - RV32IM 的 ELF：用交叉編譯器，-O0 與 -O2 各一份，在 bitexact（與 Spike）上跑
#   - x86 的執行檔：用一般的編譯器，產生標準答案的輸出
# scripts/run_fw_apps.sh 比較兩邊的輸出。
find_program(RV_GCC riscv64-unknown-elf-gcc)
if(NOT RV_GCC)
    message(FATAL_ERROR "找不到 riscv64-unknown-elf-gcc；跑 scripts/check_host_env.sh 看怎麼安裝")
endif()

set(FW_APPS crc32 sort matmul)
set(FW_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(FW_COMMON ${FW_DIR}/crt0.S ${FW_DIR}/lib/print.c ${FW_DIR}/lib/rv_console.c)
set(FW_ELFS)

foreach(app ${FW_APPS})
    foreach(opt O0 O2)
        set(elf ${CMAKE_CURRENT_BINARY_DIR}/${app}-${opt}.elf)
        add_custom_command(
            OUTPUT ${elf}
            # -march 不含 c：不產生壓縮指令。-ffreestanding -nostdlib：沒有 C 函式庫，啟動碼是自己的。
            # -fno-tree-loop-distribute-patterns：不要把 memset 的迴圈「認出來」換成 memset 呼叫
            # （rv_console.c 裡的 memset 就是那個迴圈，換了會自己呼叫自己）。
            # -lgcc：64 位元的乘除法之類由 libgcc 提供（這三支程式其實用不到）。
            # --no-warn-rwx-segments：只有一塊 RAM，程式和資料在同一個可讀寫執行的段（第 1 章同一件事）。
            COMMAND ${RV_GCC} -march=rv32im_zicsr -mabi=ilp32 -${opt} -g
                    -ffreestanding -nostdlib -nostartfiles -fno-tree-loop-distribute-patterns
                    -Wall -Wextra -Werror -Wl,--no-warn-rwx-segments -I${FW_DIR}/lib -T ${FW_DIR}/link.ld
                    -o ${elf} ${FW_COMMON} ${FW_DIR}/apps/${app}.c -lgcc
            DEPENDS ${FW_COMMON} ${FW_DIR}/apps/${app}.c ${FW_DIR}/lib/fwlib.h ${FW_DIR}/link.ld
            COMMENT "交叉編譯 fw/apps/${app}.c（-${opt}）"
            VERBATIM)
        list(APPEND FW_ELFS ${elf})
    endforeach()
    # x86 版：用和模擬器同樣的編譯器與警告設定（Debug 時也開 sanitizer：應用程式本身的未定義行為也抓）。
    add_executable(host_${app} ${FW_DIR}/apps/${app}.c ${FW_DIR}/lib/print.c ${FW_DIR}/lib/host.c)
    target_include_directories(host_${app} PRIVATE ${FW_DIR}/lib)
endforeach()

# 量速度用的固定程式（Step 10）：只建 -O2，不放進三方比對（約 4800 萬條指令，Spike 逐指令比太久）；
# scripts/bench.sh 每跑一次都和 host_bench 的輸出比。
set(BENCH_ELF ${CMAKE_CURRENT_BINARY_DIR}/bench-O2.elf)
add_custom_command(
    OUTPUT ${BENCH_ELF}
    COMMAND ${RV_GCC} -march=rv32im_zicsr -mabi=ilp32 -O2 -g
            -ffreestanding -nostdlib -nostartfiles -fno-tree-loop-distribute-patterns
            -Wall -Wextra -Werror -Wl,--no-warn-rwx-segments -I${FW_DIR}/lib -T ${FW_DIR}/link.ld
            -o ${BENCH_ELF} ${FW_COMMON} ${FW_DIR}/bench/bench.c -lgcc
    DEPENDS ${FW_COMMON} ${FW_DIR}/bench/bench.c ${FW_DIR}/lib/fwlib.h ${FW_DIR}/link.ld
    COMMENT "交叉編譯 fw/bench/bench.c（-O2）"
    VERBATIM)
add_executable(host_bench ${FW_DIR}/bench/bench.c ${FW_DIR}/lib/print.c ${FW_DIR}/lib/host.c)
target_include_directories(host_bench PRIVATE ${FW_DIR}/lib)
# NPU 的驅動與示範程式（Step 18）：同一份 npu_demo.c 用 -D 建四種，tests/test_npu_fw.sh 全部跑一遍。
#   poll：輪詢 STATUS；irq：等中斷；bad：故意給錯的參數；cpu：不碰 NPU（純 CPU 的部分，和 Spike 逐指令比）
# 暫存器的標頭用模擬器同一份（include/bitexact/npu/regs.h）；模型檔與影像用 .incbin 放進 ELF（-Wa,-I 給路徑）。
set(CNN_SRC ${FW_DIR}/apps/tiny_cnn.c ${FW_DIR}/apps/npu_blobs.S ${FW_DIR}/drivers/npu.c ${FW_DIR}/drivers/npu_trap.S)
set(NPU_DEMO_SRC ${FW_DIR}/apps/npu_demo.c ${CNN_SRC})
set(CNN_DEPS ${CNN_SRC} ${FW_COMMON} ${FW_DIR}/apps/tiny_cnn.h ${FW_DIR}/drivers/npu.h ${FW_DIR}/lib/fwlib.h ${FW_DIR}/link.ld
    ${PROJECT_SOURCE_DIR}/include/bitexact/npu/regs.h
    ${PROJECT_SOURCE_DIR}/models/tiny_cnn.bin ${PROJECT_SOURCE_DIR}/models/test_inputs.bin)
set(NPU_DEMO_ELFS)
foreach(variant poll irq bad cpu)
    set(defs)
    if(variant STREQUAL "irq")
        set(defs -DNPU_DEMO_WAIT_IRQ)
    elseif(variant STREQUAL "bad")
        set(defs -DNPU_DEMO_BAD)
    elseif(variant STREQUAL "cpu")
        set(defs -DNPU_DEMO_CPU_ONLY)
    endif()
    set(elf ${CMAKE_CURRENT_BINARY_DIR}/npu_demo_${variant}.elf)
    add_custom_command(
        OUTPUT ${elf}
        COMMAND ${RV_GCC} -march=rv32im_zicsr -mabi=ilp32 -O2 -g ${defs}
                -ffreestanding -nostdlib -nostartfiles -fno-tree-loop-distribute-patterns
                -Wall -Wextra -Werror -Wl,--no-warn-rwx-segments
                -I${FW_DIR}/lib -I${FW_DIR}/drivers -I${PROJECT_SOURCE_DIR}/include
                -Wa,-I${PROJECT_SOURCE_DIR}/models -T ${FW_DIR}/link.ld
                -o ${elf} ${FW_COMMON} ${NPU_DEMO_SRC} -lgcc
        DEPENDS ${FW_DIR}/apps/npu_demo.c ${CNN_DEPS}
        COMMENT "交叉編譯 fw/apps/npu_demo.c（${variant}）"
        VERBATIM)
    list(APPEND NPU_DEMO_ELFS ${elf})
endforeach()
# 最小的工作切換（Step 36）。tests/test_minirtos.sh 會拿改過的 switch.S 再建幾次（同樣的參數）。
set(TWO_TASKS_ELF ${CMAKE_CURRENT_BINARY_DIR}/two_tasks.elf)
set(TWO_TASKS_SRC ${FW_DIR}/apps/two_tasks.c ${FW_DIR}/apps/reg_task.S ${FW_DIR}/minirtos/sched.c ${FW_DIR}/minirtos/switch.S)
add_custom_command(
    OUTPUT ${TWO_TASKS_ELF}
    COMMAND ${RV_GCC} -march=rv32im_zicsr -mabi=ilp32 -O2 -g
            -ffreestanding -nostdlib -nostartfiles -fno-tree-loop-distribute-patterns
            -Wall -Wextra -Werror -Wl,--no-warn-rwx-segments -I${FW_DIR}/lib -I${FW_DIR}/minirtos -T ${FW_DIR}/link.ld
            -o ${TWO_TASKS_ELF} ${FW_COMMON} ${TWO_TASKS_SRC} -lgcc
    DEPENDS ${FW_COMMON} ${TWO_TASKS_SRC} ${FW_DIR}/minirtos/sched.h ${FW_DIR}/lib/fwlib.h ${FW_DIR}/link.ld
    COMMENT "交叉編譯 fw/apps/two_tasks.c"
    VERBATIM)
# FreeRTOS（Step 37）。核心是第三方程式：先合成一個 .o，不開 -Werror；自己寫的部分照樣開。
set(RTOS_SRC ${PROJECT_SOURCE_DIR}/third_party/FreeRTOS-Kernel)
set(RTOS_PORT ${RTOS_SRC}/portable/GCC/RISC-V)
set(RTOS_ELFS)
# 事後才抓子模組的話，下一次建置要自動重新設定。
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${RTOS_SRC})
if(NOT EXISTS ${RTOS_SRC}/tasks.c)
    message(WARNING "third_party/FreeRTOS-Kernel 是空的，不建 FreeRTOS 的韌體；要的話跑 git submodule update --init third_party/FreeRTOS-Kernel")
else()
    set(RTOS_KERNEL_SRC ${RTOS_SRC}/tasks.c ${RTOS_SRC}/queue.c ${RTOS_SRC}/list.c ${RTOS_SRC}/portable/MemMang/heap_4.c
        ${RTOS_PORT}/port.c ${RTOS_PORT}/portASM.S)
    set(RTOS_FLAGS -march=rv32im_zicsr -mabi=ilp32 -O2 -g -ffreestanding -nostdlib -nostartfiles
        -fno-tree-loop-distribute-patterns -I${FW_DIR}/lib -I${FW_DIR}/rtos -I${FW_DIR}/rtos/include
        -I${RTOS_SRC}/include -I${RTOS_PORT} -I${RTOS_PORT}/chip_specific_extensions/RV32I_CLINT_no_extensions)
    set(RTOS_HEADERS ${FW_DIR}/rtos/FreeRTOSConfig.h ${FW_DIR}/rtos/rtos_main.h ${FW_DIR}/rtos/include/string.h ${FW_DIR}/rtos/include/stdlib.h)
    set(RTOS_KERNEL ${CMAKE_CURRENT_BINARY_DIR}/freertos.o)
    add_custom_command(
        OUTPUT ${RTOS_KERNEL}
        COMMAND ${RV_GCC} ${RTOS_FLAGS} -r -o ${RTOS_KERNEL} ${RTOS_KERNEL_SRC}
        DEPENDS ${RTOS_KERNEL_SRC} ${RTOS_HEADERS}
        COMMENT "交叉編譯 FreeRTOS-Kernel"
        VERBATIM)
    # 示範（佇列）與三種故意出錯的版本。
    foreach(variant ok stack assert trap)
        set(defs)
        if(NOT variant STREQUAL "ok")
            string(TOUPPER ${variant} upper)
            set(defs -DRTOS_BAD_${upper})
        endif()
        set(elf ${CMAKE_CURRENT_BINARY_DIR}/rtos_queue_${variant}.elf)
        add_custom_command(
            OUTPUT ${elf}
            COMMAND ${RV_GCC} ${RTOS_FLAGS} ${defs} -Wall -Wextra -Werror -Wl,--no-warn-rwx-segments -T ${FW_DIR}/link.ld
                    -o ${elf} ${FW_COMMON} ${RTOS_KERNEL} ${FW_DIR}/rtos/rtos_main.c ${FW_DIR}/apps/rtos_queue.c -lgcc
            DEPENDS ${FW_COMMON} ${RTOS_KERNEL} ${RTOS_HEADERS} ${FW_DIR}/rtos/rtos_main.c ${FW_DIR}/apps/rtos_queue.c
                    ${FW_DIR}/lib/fwlib.h ${FW_DIR}/link.ld
            COMMENT "交叉編譯 fw/apps/rtos_queue.c（${variant}）"
            VERBATIM)
        list(APPEND RTOS_ELFS ${elf})
    endforeach()
    # NPU 的推論當成一個工作（Step 38）。idle：沒有背景工作，看得出閒置多少；noirq：NPU 的中斷沒開，要逾時。
    foreach(variant bg idle noirq)
        set(defs)
        if(NOT variant STREQUAL "bg")
            string(TOUPPER ${variant} upper)
            set(defs -DNPU_RTOS_${upper})
        endif()
        set(elf ${CMAKE_CURRENT_BINARY_DIR}/npu_rtos_${variant}.elf)
        set(src ${FW_DIR}/rtos/rtos_main.c ${FW_DIR}/drivers/npu_rtos.c ${FW_DIR}/apps/npu_rtos.c)
        add_custom_command(
            OUTPUT ${elf}
            COMMAND ${RV_GCC} ${RTOS_FLAGS} ${defs} -Wall -Wextra -Werror -Wl,--no-warn-rwx-segments -T ${FW_DIR}/link.ld
                    -I${FW_DIR}/drivers -I${PROJECT_SOURCE_DIR}/include -Wa,-I${PROJECT_SOURCE_DIR}/models
                    -o ${elf} ${FW_COMMON} ${RTOS_KERNEL} ${src} ${CNN_SRC} -lgcc
            DEPENDS ${RTOS_KERNEL} ${RTOS_HEADERS} ${src} ${FW_DIR}/drivers/npu_rtos.h ${CNN_DEPS}
            COMMENT "交叉編譯 fw/apps/npu_rtos.c（${variant}）"
            VERBATIM)
        list(APPEND RTOS_ELFS ${elf})
    endforeach()
endif()
add_custom_target(fw_elfs ALL DEPENDS ${FW_ELFS} ${BENCH_ELF} ${NPU_DEMO_ELFS} ${TWO_TASKS_ELF} ${RTOS_ELFS})
