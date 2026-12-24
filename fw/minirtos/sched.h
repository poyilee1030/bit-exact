/* fw/minirtos/sched.h — 最小的工作排程（Step 36）：固定的時間片，輪流跑。
 *
 * 用法：
 *   task_create(func, stack, sizeof stack / 4);   幾個都行，最多 SCHED_MAX_TASKS 個
 *   sched_run(100);                               時間片 100 步；全部的工作都 return 之後才回來
 *
 * 沒有優先權、佇列、睡眠：那些是 FreeRTOS 的事（Step 37）。 */
#ifndef FW_SCHED_H
#define FW_SCHED_H

#include <stdint.h>

#define SCHED_MAX_TASKS 4
/* 時間片最少幾步。計時器設好之後，還要約 60 條指令才 mret：比這短的話，一出來馬上又進 trap，誰都做不了事。 */
#define SCHED_MIN_SLICE 100

int task_create(void (*func)(void), uint32_t* stack, uint32_t words); /* 0 = 成功 */
void sched_run(uint32_t slice); /* 太短就用 SCHED_MIN_SLICE；期間 mtvec、mie 的 MSIE 與 MTIE 歸它用，回來時還原 mtvec 與 MIE */
void task_yield(void);          /* 不等時間到，現在就換人 */
int task_id(void);              /* 現在是第幾個建立的工作，從 0 開始 */
uint32_t sched_switches(void);  /* 這一次 sched_run 換了幾次工作（時間到了、但輪到的還是自己，不算） */

/* 關中斷，回傳原本有沒有開；還原時交回去。中間這一段不會被別的工作打斷。 */
static inline uint32_t irq_save(void) {
    uint32_t old;
    __asm__ volatile("csrrci %0, mstatus, 8" : "=r"(old)::"memory");
    return old & 8u;
}
static inline void irq_restore(uint32_t old) { __asm__ volatile("csrs mstatus, %0" ::"r"(old) : "memory"); }

#endif
