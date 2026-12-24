/* fw/minirtos/sched.c — 建立工作、選下一個、設下一次的時間（說明在 sched.h，換暫存器在 switch.S）。 */
#include "sched.h"

#include "fwlib.h"

#define CLINT_MSIP (*(volatile uint32_t*)0x02000000u)
#define CLINT_MTIMECMP ((volatile uint32_t*)0x02004000u)
#define CLINT_MTIME ((volatile uint32_t*)0x0200BFF8u)
#define MIE_MSIE (1u << 3)
#define MIE_MTIE (1u << 7)
#define MSTATUS_MIE (1u << 3)
#define MSTATUS_FIRST 0x1880u /* MPP = M、MPIE = 1：mret 之後在 M 模式，中斷打開 */
#define CAUSE_SOFTWARE 0x80000003u
#define CAUSE_TIMER 0x80000007u
#define FRAME_WORDS 32        /* switch.S 的存檔大小 */
#define MAIN (-1)             /* 呼叫 sched_run 的那個程式：其他人都做完才輪到它 */

typedef struct {
    uint32_t* sp; /* 沒在跑的時候，整個工作就是堆疊上的一份存檔；記得它在哪裡就夠了 */
    int done;
} task_t;

static task_t tasks[SCHED_MAX_TASKS];
static int count;
static int current = MAIN;
static uint32_t* main_sp;
static uint32_t slice_steps;
static uint32_t switches;

extern volatile uint32_t tohost;
void sched_trap_entry(void);
uint32_t* sched_switch(uint32_t* sp, uint32_t mcause);

static uint64_t now(void) { /* 讀兩半之間低半可能進位：高半前後不一樣就重讀 */
    uint32_t hi, lo;
    do {
        hi = CLINT_MTIME[1];
        lo = CLINT_MTIME[0];
    } while (hi != CLINT_MTIME[1]);
    return ((uint64_t)hi << 32) | lo;
}

static void set_timer(uint64_t when) { /* 高半先設成最大，中間不會變成一個早就過去的時間（第 35 章） */
    CLINT_MTIMECMP[1] = 0xFFFFFFFFu;
    CLINT_MTIMECMP[0] = (uint32_t)when;
    CLINT_MTIMECMP[1] = (uint32_t)(when >> 32);
}

void task_yield(void) {
    __asm__ volatile("" ::: "memory"); /* 換出去之前，改過的變數都要真的寫回記憶體 */
    CLINT_MSIP = 1;
}

int task_id(void) { return current; }
uint32_t sched_switches(void) { return switches; }

/* 工作的函式 return 之後來到這裡（存檔的 ra 指到它）。 */
static void task_exit(void) {
    tasks[current].done = 1;
    task_yield();
    __asm__ volatile("csrs mstatus, %0" ::"r"(MSTATUS_MIE)); /* 工作可能關著中斷就 return：不開，就永遠換不走 */
    for (;;) __asm__ volatile("wfi"); /* 再也不會輪到它 */
}

int task_create(void (*func)(void), uint32_t* stack, uint32_t words) {
    if (count == SCHED_MAX_TASKS || words < 2 * FRAME_WORDS) return -1;
    /* 還沒跑過的工作沒有「被打斷的樣子」，就假造一份：還原之後正好站在 func 的第一條指令。 */
    uint32_t* top = (uint32_t*)((uintptr_t)(stack + words) & ~(uintptr_t)15); /* psABI：16 位元組對齊 */
    uint32_t* frame = top - FRAME_WORDS;
    for (int i = 0; i < FRAME_WORDS; ++i) frame[i] = 0;
    frame[0] = (uint32_t)(uintptr_t)func;      /* mepc */
    frame[1] = (uint32_t)(uintptr_t)task_exit; /* ra */
    frame[2] = MSTATUS_FIRST;                  /* mstatus */
    __asm__ volatile("mv %0, gp" : "=r"(frame[3])); /* 全部的工作用同一個 gp */
    tasks[count].sp = frame;
    tasks[count].done = 0;
    ++count;
    return 0;
}

static int next_task(void) { /* 從現在的下一個開始繞一圈；都做完了才是 main */
    for (int k = 1; k <= count; ++k) {
        const int i = (current + k) % count;
        if (!tasks[i].done) return i;
    }
    return MAIN;
}

/* switch.S 存好暫存器之後呼叫；中斷是關著的，而且還在被打斷的工作的堆疊上。 */
uint32_t* sched_switch(uint32_t* sp, uint32_t mcause) {
    if (mcause != CAUSE_TIMER && mcause != CAUSE_SOFTWARE) {
        fw_puts("trap mcause=");
        fw_print_hex(mcause);
        fw_puts(" mepc=");
        fw_print_hex(sp[0]);
        fw_puts("\n");
        tohost = (98u << 1) | 1;
        for (;;) {
        }
    }
    CLINT_MSIP = 0;
    if (current == MAIN) main_sp = sp;
    else tasks[current].sp = sp;
    const int next = next_task();
    switches += next != current;
    current = next;
    set_timer(now() + slice_steps);
    return current == MAIN ? main_sp : tasks[current].sp;
}

void sched_run(uint32_t slice) {
    uint32_t old_mtvec;
    const uint32_t old_mie = irq_save();
    slice_steps = slice < SCHED_MIN_SLICE ? SCHED_MIN_SLICE : slice;
    switches = 0;
    __asm__ volatile("csrrw %0, mtvec, %1" : "=r"(old_mtvec) : "r"(sched_trap_entry));
    set_timer(now() + slice_steps);
    __asm__ volatile("csrs mie, %0" ::"r"(MIE_MSIE | MIE_MTIE));
    task_yield();
    __asm__ volatile("csrs mstatus, %0" ::"r"(MSTATUS_MIE)); /* 從這裡被換出去，全部做完才回來 */
    while (next_task() != MAIN) __asm__ volatile("wfi" ::: "memory"); /* 回來時 tasks 已經被改過，要重讀 */
    __asm__ volatile("csrc mstatus, %0" ::"r"(MSTATUS_MIE));
    __asm__ volatile("csrc mie, %0" ::"r"(MIE_MSIE | MIE_MTIE));
    __asm__ volatile("csrw mtvec, %0" ::"r"(old_mtvec));
    irq_restore(old_mie);
    count = 0;
}
