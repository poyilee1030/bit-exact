/* fw/rtos/rtos_main.c — FreeRTOS 需要應用程式提供的部分：啟動、結束，以及出錯時要做什麼。 */
#include "rtos_main.h"

#include <stdint.h>

#include "FreeRTOS.h"
#include "fwlib.h"
#include "task.h"

extern volatile uint32_t tohost;
void freertos_risc_v_trap_handler(void); /* portASM.S */

uint32_t rtos_time_base; /* 開始排程時的 mtime（FreeRTOSConfig.h） */

void rtos_start(void) {
    __asm__ volatile("csrw mtvec, %0" ::"r"(freertos_risc_v_trap_handler)); /* direct 模式：所有 trap 同一個入口 */
    vTaskStartScheduler();                                                  /* 不會回來 */
    rtos_exit(97);
}

void rtos_exit(int code) {
    portDISABLE_INTERRUPTS();
    tohost = ((uint32_t)code << 1) | 1;
    for (;;) {
    }
}

void rtos_assert_failed(const char* file, int line) {
    portDISABLE_INTERRUPTS();
    const char* base = file; /* 只印檔名：路徑每台電腦不同 */
    for (const char* p = file; *p; ++p)
        if (*p == '/') base = p + 1;
    fw_puts("ASSERT ");
    fw_puts(base);
    fw_putchar(':');
    fw_print_dec(line);
    fw_putchar('\n');
    rtos_exit(90);
}

void vApplicationStackOverflowHook(TaskHandle_t task, char* name) {
    (void)task;
    portDISABLE_INTERRUPTS();
    fw_puts("STACK OVERFLOW ");
    fw_puts(name);
    fw_putchar('\n');
    rtos_exit(91);
}

void vApplicationMallocFailedHook(void) {
    portDISABLE_INTERRUPTS();
    fw_puts("MALLOC FAILED\n");
    rtos_exit(92);
}

/* 閒置工作：沒有人要跑。停住，直到下一個中斷（第 35 章）。
 * 不用先關中斷：這裡不等任何旗標，每個 tick 都會醒，睡過頭的問題不存在。 */
void vApplicationIdleHook(void) { __asm__ volatile("wfi"); }

/* ecall 以外的例外（讀到不存在的位址、不合法的指令……）。移植層把 mcause 放在 a0。 */
void freertos_risc_v_application_exception_handler(uint32_t mcause) {
    uint32_t mepc, mtval;
    __asm__ volatile("csrr %0, mepc" : "=r"(mepc));
    __asm__ volatile("csrr %0, mtval" : "=r"(mtval));
    fw_puts("TRAP mcause=");
    fw_print_dec((int32_t)mcause);
    fw_puts(" mepc=");
    fw_print_hex(mepc);
    fw_puts(" mtval=");
    fw_print_hex(mtval);
    fw_putchar('\n');
    rtos_exit(93);
}
