/* fw/rtos/FreeRTOSConfig.h — FreeRTOS-Kernel 的設定（Step 37）。沒寫的用核心的預設值。 */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/* 計時器：CLINT，位址和 Spike 相同（第 35 章）。
 * mtime 每一步加 1。當成 10 MHz、每秒 1000 個 tick：一個 tick 是 10000 步，每個 tick 134 條指令、換工作時約 260 條，佔不到 3 %。 */
#define configMTIME_BASE_ADDRESS 0x0200BFF8UL
#define configMTIMECMP_BASE_ADDRESS 0x02004000UL
#define configCPU_CLOCK_HZ 10000000UL
#define configTICK_RATE_HZ 1000
#define configTICK_TYPE_WIDTH_IN_BITS TICK_TYPE_WIDTH_32_BITS

/* 排程：搶先式，同樣優先權的輪流。 */
#define configUSE_PREEMPTION 1
#define configUSE_TIME_SLICING 1
#define configMAX_PRIORITIES 5

/* 記憶體（單位：字，4 位元組；堆積是位元組）。中斷有自己的堆疊，工作的堆疊只要多留一份存檔（31 個字）。 */
#define configMINIMAL_STACK_SIZE 128
#define configISR_STACK_SIZE_WORDS 512
#define configTOTAL_HEAP_SIZE (64 * 1024)
#define configSUPPORT_DYNAMIC_ALLOCATION 1
#define configSUPPORT_STATIC_ALLOCATION 0

/* 閒著的時候停住（vApplicationIdleHook 裡的 wfi）。 */
#define configUSE_IDLE_HOOK 1
#define configUSE_TICK_HOOK 0

/* 出錯就說出原因、以非 0 結束（rtos_main.c），不是默默卡住。 */
#define configCHECK_FOR_STACK_OVERFLOW 2 /* 換出去的時候，看堆疊最底下的 16 個位元組有沒有被改過 */
#define configUSE_MALLOC_FAILED_HOOK 1
#ifndef __ASSEMBLER__
void rtos_assert_failed(const char* file, int line) __attribute__((noreturn));
#endif
#define configASSERT(x) \
    do { \
        if (!(x)) rtos_assert_failed(__FILE__, __LINE__); \
    } while (0)

/* 每個工作用掉多少時間（Step 38）：換手的時候讀一次 mtime 的低 32 位元。中斷的時間算在被打斷的人頭上。
 * 從開始排程的那一刻算起：mtime 從開機就在走，不扣掉的話，清 .bss 的十萬步會算給第一個跑的工作。 */
#define configGENERATE_RUN_TIME_STATS 1
#ifndef __ASSEMBLER__
extern uint32_t rtos_time_base; /* rtos_main.c */
#endif
#define RTOS_MTIME (*(volatile uint32_t*)configMTIME_BASE_ADDRESS)
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS() (rtos_time_base = RTOS_MTIME)
#define portGET_RUN_TIME_COUNTER_VALUE() (RTOS_MTIME - rtos_time_base)

/* 用到的函式。 */
#define INCLUDE_xTaskGetIdleTaskHandle 1
#define INCLUDE_vTaskDelay 1
#define INCLUDE_vTaskDelete 1
#define INCLUDE_vTaskSuspend 1

#endif
