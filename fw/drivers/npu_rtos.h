/* fw/drivers/npu_rtos.h — FreeRTOS 上的 NPU 驅動（Step 38）：等的時候去睡，中斷叫醒。 */
#ifndef FW_NPU_RTOS_H
#define FW_NPU_RTOS_H

#include "npu.h"

void npu_rtos_init(void); /* 在建立工作之前呼叫一次 */
/* 和 npu_run 一樣，只是等的時候讓出 CPU；超過 NPU_RTOS_TIMEOUT 個 tick 回傳 NPU_ERR_TIMEOUT。
 * 同一時間只能有一個工作呼叫。 */
int npu_rtos_run(const npu_job_t* job, npu_result_t* result);

#endif
