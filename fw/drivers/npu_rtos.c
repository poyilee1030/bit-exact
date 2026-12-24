/* fw/drivers/npu_rtos.c — FreeRTOS 上的 NPU 驅動（Step 38）。啟動與讀結果用 npu.c 的，這裡只寫「等」。 */
#include "npu_rtos.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#define NPU_REG(off) (*(volatile uint32_t*)(NPU_BASE_ADDR + (off)))
#define MCAUSE_MEI 0x8000000Bu /* 中斷 | 11：機器模式外部中斷 */
#define NPU_RTOS_TIMEOUT 20 /* tick，200000 步；小 CNN 最長的一層不到 1000 個週期 */

static SemaphoreHandle_t done;
static volatile uint32_t irq_status;

void npu_rtos_init(void) {
    done = xSemaphoreCreateBinary();
    configASSERT(done != NULL);
    NPU_REG(NPU_CTRL_OFFSET) = NPU_CTRL_SOFT_RESET_MASK;
}

/* 計時器以外的中斷，移植層都轉到這裡（用中斷自己的堆疊）。只有 NPU。
 * 中斷裡只能用 FromISR 的版本：一般的版本等不到會去睡，中斷不是工作，沒有辦法睡。 */
void freertos_risc_v_application_interrupt_handler(uint32_t mcause) {
    const uint32_t s = NPU_REG(NPU_STATUS_OFFSET);
    /* 不是 NPU 做完：一定是哪裡設錯了。當成完成的話，推論會拿到算到一半的輸出。 */
    configASSERT(mcause == MCAUSE_MEI && (s & (NPU_STATUS_DONE_MASK | NPU_STATUS_ERROR_MASK)) != 0);
    BaseType_t woken = pdFALSE;
    irq_status = s;
    NPU_REG(NPU_STATUS_OFFSET) = s & (NPU_STATUS_DONE_MASK | NPU_STATUS_ERROR_MASK); /* 中斷線放開 */
    xSemaphoreGiveFromISR(done, &woken);
    portYIELD_FROM_ISR(woken); /* 叫醒的人比較重要，就直接回到他那裡，不用等下一個 tick */
}

int npu_rtos_run(const npu_job_t* job, npu_result_t* result) {
#ifdef NPU_RTOS_NOIRQ
    npu_start(job, 0); /* 故意的：沒有人會叫醒 */
#else
    npu_start(job, 1);
#endif
    if (xSemaphoreTake(done, NPU_RTOS_TIMEOUT) != pdTRUE) {
        NPU_REG(NPU_CTRL_OFFSET) = NPU_CTRL_SOFT_RESET_MASK;
        xSemaphoreTake(done, 0); /* 剛好在放棄的時候做完：不要留到下一層 */
        return NPU_ERR_TIMEOUT;
    }
    return npu_finish(irq_status, result);
}
