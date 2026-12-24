/* fw/apps/two_tasks.c — Step 36：兩個工作輪流跑，檢查換工作有沒有弄壞東西。
 *
 *   1. 31 個暫存器：時間片 100 到 200 步各跑一次，換工作的點落在不同的指令上
 *   2. 各印各的字母：看得到時間片
 *   3. 兩個工作加同一個計數器：不保護會少，關中斷保護就不會
 * 開頭是 stats 的行和時間有關（在 Spike 上不同）；其他每一行，兩邊要一樣。main 回傳錯了幾項。 */
#include <stdint.h>

#include "fwlib.h"
#include "sched.h"

#define STACK_WORDS 256
#define ADDS 2000u

void reg_loop(uint32_t seed, uint32_t loops, uint32_t* out); /* reg_task.S */

static uint32_t stacks[2][STACK_WORDS];
static uint32_t regs_out[2][32];
static uint32_t reg_loops, reg_slice;
static volatile uint32_t shared;
extern volatile uint32_t tohost;
static int failures;

static void run_two(void (*func)(void), uint32_t slice) {
    for (int i = 0; i < 2; ++i)
        if (task_create(func, stacks[i], STACK_WORDS) != 0) ++failures;
    sched_run(slice);
}

static void letters(void) {
    const char c = (char)('A' + task_id());
    for (int i = 0; i < 40; ++i) fw_putchar(c);
}

/* 印出不對的暫存器，回傳有幾個。 */
static int check_regs(uint32_t id, uint32_t slice) {
    const uint32_t* got = regs_out[id];
    const uint32_t base = (id + 1) * 0x11110000u + reg_loops;
    /* x5 是圈數，數到 0 才停：它壞了，看起來會是其他每一個都差一樣多。 */
    const uint32_t off = got[1] - (base + 1);
    int only_x5 = off != 0;
    for (uint32_t r = 3; r < 32; ++r)
        if (r != 5 && got[r] - (base + r) != off) only_x5 = 0;
    int bad = 0;
    for (uint32_t r = 1; r < 32; ++r) {
        if (r == 2) continue; /* sp：壞了就根本回不來 */
        if (r == 5 ? !only_x5 : only_x5 || got[r] == base + r) continue;
        ++bad;
        fw_puts("bad x");
        fw_print_udec(r);
        fw_puts(" task ");
        fw_print_udec(id);
        fw_puts(" slice ");
        fw_print_udec(slice);
        fw_puts("\n");
    }
    return bad;
}

static void regs(void) {
    const uint32_t id = (uint32_t)task_id();
    reg_loop((id + 1) * 0x11110000u, reg_loops, regs_out[id]);
    /* 中斷還關著。有錯就當場停：連 main 的暫存器都不能信了。 */
    if (check_regs(id, reg_slice) != 0) {
        tohost = (1u << 1) | 1;
        for (;;) {
        }
    } /* 關著中斷就 return：排程器要處理得了 */
}

static void add_unsafe(void) {
    for (uint32_t i = 0; i < ADDS; ++i) shared++; /* lw、addi、sw：三條之間都可能換人 */
}

static void add_safe(void) {
    for (uint32_t i = 0; i < ADDS; ++i) {
        const uint32_t old = irq_save();
        shared++;
        irq_restore(old);
    }
}

static uint32_t run_regs(uint32_t slice, uint32_t loops) {
    reg_slice = slice;
    reg_loops = loops;
    run_two(regs, slice);
    return sched_switches();
}

int main(void) {
    uint32_t switches = 0;
    for (uint32_t slice = 100; slice <= 200; ++slice) switches += run_regs(slice, 60);
    switches += run_regs(1, 60);     /* 太短的時間片：會被換成最小的，不是卡死 */
    switches += run_regs(100, 5000); /* Spike 每 5000 條指令才看一次時間，要夠長才會被打斷 */
    fw_puts("registers ok\n");
    fw_puts("stats switches ");
    fw_print_udec(switches);

    fw_puts("\nstats letters ");
    run_two(letters, 200);

    shared = 0;
    run_two(add_unsafe, 100);
    fw_puts("\nstats unsafe ");
    fw_print_udec(shared);
    shared = 0;
    run_two(add_safe, 100);
    fw_puts("\nsafe ");
    fw_print_udec(shared);
    fw_puts("\n");
    if (shared != 2 * ADDS) ++failures;
    return failures;
}
