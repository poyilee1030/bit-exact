/* fw/drivers/npu.h — NPU 的驅動（Step 18）：設定一層、啟動、等它做完、檢查錯誤。
 *
 * 暫存器的位址與位元全部來自 include/bitexact/npu/regs.h：和模擬器的 NPU 模型是同一份產生的標頭
 * （由 spec/npu_regs.toml 產生，Step 14），驅動裡不手抄任何位址。
 *
 * 用法：
 *   npu_init(NPU_WAIT_IRQ);              一次：選等法（中斷版會設好 mtvec、mie.MEIE、mstatus.MIE）
 *   npu_job_t job = {layer, in, out, h, w, c, zp};
 *   int err = npu_run(&job, &result);    0 = 成功；否則是 ERR_CODE（docs/npu-spec.md 7.3）
 */
#ifndef FW_NPU_H
#define FW_NPU_H

#include <stdint.h>

#include "bitexact/npu/regs.h"

typedef enum { NPU_WAIT_POLL, NPU_WAIT_IRQ } npu_wait_t;

typedef struct {
    const void* layer;  /* 一筆層紀錄（u32 種類、u32 B、B 位元組；4 位元組對齊） */
    const int8_t* in;   /* 輸入 NHWC，N = 1 */
    int8_t* out;        /* 輸出要寫到哪裡 */
    uint32_t h, w, c;   /* 輸入形狀 */
    int32_t zp;         /* 輸入的 zero point */
} npu_job_t;

typedef struct {
    uint32_t h, w, c;   /* 輸出形狀（OUT_H／W／C） */
    uint32_t cycles;    /* 這一層的 NPU 週期（CYCLES） */
} npu_result_t;

void npu_init(npu_wait_t wait);
int npu_run(const npu_job_t* job, npu_result_t* result);

/* npu_run 的兩半，中間怎麼等由呼叫的人決定（FreeRTOS 版在 npu_rtos.c）。 */
void npu_start(const npu_job_t* job, int irq);             /* 寫設定、START；irq：做完要不要拉中斷線 */
int npu_finish(uint32_t status, npu_result_t* result);     /* status：等到的 STATUS；讀結果，回傳錯誤碼 */

#define NPU_ERR_TIMEOUT (-1) /* 不是硬體的錯誤碼：等太久（只有 npu_rtos.c 會回傳） */
const char* npu_error_name(int code);
uint32_t npu_irq_count(void); /* 中斷處理程式跑了幾次 */

/* 中斷處理程式（npu_trap.S 存好暫存器之後呼叫）。 */
void npu_trap_handler(uint32_t mcause, uint32_t mepc);

#endif
