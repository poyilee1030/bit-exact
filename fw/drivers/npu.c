/* fw/drivers/npu.c — NPU 的驅動（Step 18）。見 npu.h。
 *
 * 一層的流程（docs/npu-spec.md 7.1）：寫 LAYER_ADDR、IN_ADDR、OUT_ADDR、IN_H／W／C、IN_ZP
 * → 寫 CTRL.START（中斷版連 IRQ_EN 一起寫）→ 等 → 讀 STATUS：ERROR 就回傳 ERR_CODE，否則讀 OUT_*、CYCLES
 * → 寫 1 清掉 DONE／ERROR（中斷版由中斷處理程式清，中斷線才會放開）。
 *
 * 中斷處理裡只做最少的事：讀 STATUS 記下來、寫 1 清除、設旗標。其他（讀結果、印字）都回到一般程式做。 */
#include "npu.h"

#include "fwlib.h"

#define NPU_REG(off) (*(volatile uint32_t*)(NPU_BASE_ADDR + (off)))

#define MCAUSE_MEI 0x8000000Bu /* 中斷 | 11：機器模式外部中斷 */
#define MIE_MEIE (1u << 11)
#define MSTATUS_MIE (1u << 3)

extern void npu_trap_entry(void); /* npu_trap.S */
extern volatile uint32_t tohost;  /* crt0.S：低 32 位元 */

static npu_wait_t g_wait;
static volatile uint32_t g_irq_status; /* 中斷處理程式讀到的 STATUS；0 = 還沒來 */
static volatile uint32_t g_irq_count;

void npu_init(npu_wait_t wait) {
    g_wait = wait;
    NPU_REG(NPU_CTRL_OFFSET) = NPU_CTRL_SOFT_RESET_MASK; /* 從乾淨的狀態開始 */
    if (wait == NPU_WAIT_IRQ) {
        __asm__ volatile("csrw mtvec, %0" ::"r"(&npu_trap_entry));
        __asm__ volatile("csrs mie, %0" ::"r"(MIE_MEIE));
        __asm__ volatile("csrs mstatus, %0" ::"r"(MSTATUS_MIE));
    }
}

void npu_trap_handler(uint32_t mcause, uint32_t mepc) {
    if (mcause != MCAUSE_MEI) {
        /* 不是 NPU 的中斷：一定是程式錯了（例外）。印出來、直接以失敗結束。 */
        fw_puts("unexpected trap mcause ");
        fw_print_hex(mcause);
        fw_puts(" mepc ");
        fw_print_hex(mepc);
        fw_putchar('\n');
        tohost = (99u << 1) | 1u;
        for (;;) {
        }
    }
    const uint32_t s = NPU_REG(NPU_STATUS_OFFSET);
    NPU_REG(NPU_STATUS_OFFSET) = s & (NPU_STATUS_DONE_MASK | NPU_STATUS_ERROR_MASK); /* 寫 1 清除：中斷線放開 */
    g_irq_status = s;
    g_irq_count = g_irq_count + 1;
}

uint32_t npu_irq_count(void) { return g_irq_count; }

static uint32_t wait_done(void) {
    if (g_wait == NPU_WAIT_POLL) {
        uint32_t s;
        do {
            s = NPU_REG(NPU_STATUS_OFFSET);
        } while (s & NPU_STATUS_BUSY_MASK);
        NPU_REG(NPU_STATUS_OFFSET) = s & (NPU_STATUS_DONE_MASK | NPU_STATUS_ERROR_MASK);
        return s;
    }
    /* 等中斷：關中斷 → 查旗標 → wfi → 開中斷。
     * 開著中斷查旗標會睡死：中斷剛好落在「查完旗標」與 wfi 之間時，處理程式已經把中斷線放開，wfi 等不到人
     * （test/asm/wfi_race.inc 把中斷放在每一個位置試）。wfi 不看 mstatus.MIE：關著中斷，待決了照樣醒。 */
    for (;;) {
        __asm__ volatile("csrc mstatus, %0" ::"r"(MSTATUS_MIE));
        const uint32_t s = g_irq_status;
        if (s == 0) __asm__ volatile("wfi");
        __asm__ volatile("csrs mstatus, %0" ::"r"(MSTATUS_MIE)); /* 待決的中斷在這之後的下一條之前進來 */
        if (s != 0) return s;
    }
}

void npu_start(const npu_job_t* job, int irq) {
    NPU_REG(NPU_LAYER_ADDR_OFFSET) = (uint32_t)(uintptr_t)job->layer;
    NPU_REG(NPU_IN_ADDR_OFFSET) = (uint32_t)(uintptr_t)job->in;
    NPU_REG(NPU_OUT_ADDR_OFFSET) = (uint32_t)(uintptr_t)job->out;
    NPU_REG(NPU_IN_H_OFFSET) = job->h;
    NPU_REG(NPU_IN_W_OFFSET) = job->w;
    NPU_REG(NPU_IN_C_OFFSET) = job->c;
    NPU_REG(NPU_IN_ZP_OFFSET) = (uint32_t)job->zp & 0xFFu;
    NPU_REG(NPU_CTRL_OFFSET) = (irq ? NPU_CTRL_IRQ_EN_MASK : 0u) | NPU_CTRL_START_MASK;
}

int npu_finish(uint32_t s, npu_result_t* result) {
    result->cycles = NPU_REG(NPU_CYCLES_OFFSET);
    if (s & NPU_STATUS_ERROR_MASK) return (int)NPU_REG(NPU_ERR_CODE_OFFSET);
    result->h = NPU_REG(NPU_OUT_H_OFFSET);
    result->w = NPU_REG(NPU_OUT_W_OFFSET);
    result->c = NPU_REG(NPU_OUT_C_OFFSET);
    return 0;
}

int npu_run(const npu_job_t* job, npu_result_t* result) {
    g_irq_status = 0; /* 要在 START 之前：做完的中斷可能馬上就來 */
    npu_start(job, g_wait == NPU_WAIT_IRQ);
    return npu_finish(wait_done(), result);
}

const char* npu_error_name(int code) {
    static const char* const names[] = {"NONE", "BUSY", "LAYER_TYPE", "LAYER_SIZE",
                                        "SHAPE", "ADDR", "OVERFLOW", "TOO_LARGE"};
    if (code == NPU_ERR_TIMEOUT) return "TIMEOUT";
    return code >= 0 && code < 8 ? names[code] : "?";
}
