/* fw/apps/npu_demo.c — 在 RV32 核心上用 NPU 跑完小 CNN（Step 18）。
 *
 * 模型的解析與逐層的流程在 tiny_cnn.c；這裡選等法、跑 100 張、印結果。
 * 印出的格式和 scripts/npu_fw_reference.py 一樣，tests/test_npu_fw.sh 逐行比對。
 *
 * 同一份程式建四種（fw/CMakeLists.txt 的 -D）：
 *   NPU_DEMO_WAIT_IRQ  等中斷（沒定義就輪詢）
 *   NPU_DEMO_BAD       第 0 層故意把 IN_C 寫錯：要讀到 ERR_SHAPE、印出來、以非 0 結束
 *   NPU_DEMO_CPU_ONLY  不碰 NPU：只做純 CPU 的部分（解析、搬層紀錄、CRC、argmax），拿去和 Spike 逐指令比 */
#include <stdint.h>

#include "fwlib.h"
#include "npu.h"
#include "tiny_cnn.h"

#ifndef NPU_DEMO_IMAGES
#define NPU_DEMO_IMAGES 100
#endif

int main(void) {
    int err = cnn_load(NPU_DEMO_IMAGES);
    if (err) return err;

#ifdef NPU_DEMO_CPU_ONLY
    fw_puts("npu_demo: cpu-only\n");
#elif defined(NPU_DEMO_WAIT_IRQ)
    fw_puts("npu_demo: irq\n");
    npu_init(NPU_WAIT_IRQ);
#else
    fw_puts("npu_demo: poll\n");
    npu_init(NPU_WAIT_POLL);
#endif

    static char pred[NPU_DEMO_IMAGES + 1];
    uint32_t correct = 0;
    /* 從 0 數起，不是記下起點再相減：起點和 Spike 差 5（它的開機碼），差值存進堆疊的時候逐指令比就會不同。 */
    __asm__ volatile("csrw minstret, zero");
    for (uint32_t n = 0; n < NPU_DEMO_IMAGES; ++n) {
        uint32_t best;
        err = cnn_infer(n, npu_run, &best);
        if (err) return err;
        pred[n] = (char)('0' + best % 10);
        correct += best == cnn_label(n);
    }
    uint32_t instret;
    __asm__ volatile("csrr %0, minstret" : "=r"(instret));
    cnn_report(pred, correct, NPU_DEMO_IMAGES);
#ifndef NPU_DEMO_CPU_ONLY
    fw_puts("stats npu_cycles ");
    fw_print_udec(cnn_npu_cycles());
    fw_puts("\nstats irqs ");
    fw_print_udec(npu_irq_count());
    fw_putchar('\n');
#endif
    fw_puts("stats core_instret ");
    fw_print_udec(instret);
    fw_putchar('\n');
    return 0;
}
