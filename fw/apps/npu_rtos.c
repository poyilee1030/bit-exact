/* fw/apps/npu_rtos.c — Step 38：推論變成 FreeRTOS 的一個工作。
 *
 *   推論（優先權 3）：一張一張跑，每一層啟動 NPU 之後去睡；答案送進佇列
 *   印結果（優先權 2）：從佇列收答案；收齊就印（格式和 npu_demo.c 一樣）
 *   背景（優先權 1）：一直算質數的個數，拿別人剩下的時間；每一輪的答案都要對
 * -DNPU_RTOS_IDLE：沒有背景工作，看閒置有多少。-DNPU_RTOS_NOIRQ：NPU 的中斷沒開，要逾時（npu_rtos.c）。 */
#include <stdint.h>

#include "FreeRTOS.h"
#include "fwlib.h"
#include "npu_rtos.h"
#include "queue.h"
#include "rtos_main.h"
#include "task.h"
#include "tiny_cnn.h"

#define IMAGES 100

typedef struct {
    uint32_t image, pred;
} answer_t;

static QueueHandle_t answers;
static TaskHandle_t infer_task, print_task, background_task;
static volatile uint32_t rounds, rounds_bad;

static void infer(void* arg) {
    (void)arg;
    for (uint32_t n = 0; n < IMAGES; ++n) {
        answer_t a = {n, 0};
        const int err = cnn_infer(n, npu_rtos_run, &a.pred);
        if (err) rtos_exit(err < 0 ? 80 : err);
        xQueueSend(answers, &a, portMAX_DELAY);
    }
    vTaskSuspend(NULL);
}

static void stat(const char* name, TaskHandle_t task) {
    fw_puts("stats ");
    fw_puts(name);
    fw_putchar(' ');
    fw_print_udec(task == NULL ? 0 : ulTaskGetRunTimeCounter(task));
    fw_putchar('\n');
}

static void print(void* arg) {
    (void)arg;
    static char preds[IMAGES + 1];
    uint32_t correct = 0;
    for (uint32_t i = 0; i < IMAGES; ++i) {
        answer_t a;
        xQueueReceive(answers, &a, portMAX_DELAY);
        preds[a.image] = (char)('0' + a.pred % 10);
        correct += a.pred == cnn_label(a.image);
    }
    const uint32_t during = rounds; /* 推論期間背景做了幾輪；印字的時間不算 */
    stat("infer", infer_task);
    stat("print", print_task);
    stat("background", background_task);
    stat("idle", xTaskGetIdleTaskHandle());
    fw_puts("stats rounds ");
    fw_print_udec(during);
    fw_puts("\nstats npu_cycles ");
    fw_print_udec(cnn_npu_cycles());
    fw_putchar('\n');
    cnn_report(preds, correct, IMAGES);
#ifndef NPU_RTOS_IDLE
    fw_puts(rounds_bad == 0 ? "background ok\n" : "background BAD\n");
    rtos_exit(rounds_bad == 0 ? 0 : 1);
#endif
    rtos_exit(0);
}

#ifndef NPU_RTOS_IDLE
static void background(void* arg) {
    (void)arg;
    for (;;) {
        uint32_t primes = 0;
        for (uint32_t n = 2; n < 100; ++n) {
            uint32_t d = 2;
            while (d * d <= n && n % d != 0) ++d;
            primes += d * d > n;
        }
        if (primes != 25) ++rounds_bad;
        ++rounds;
    }
}
#endif

int main(void) {
    const int err = cnn_load(IMAGES);
    if (err) return err;
    npu_rtos_init();
    answers = xQueueCreate(8, sizeof(answer_t));
    configASSERT(answers != NULL);
    configASSERT(xTaskCreate(infer, "infer", 256, NULL, 3, &infer_task) == pdPASS);
    configASSERT(xTaskCreate(print, "print", 256, NULL, 2, &print_task) == pdPASS);
#ifndef NPU_RTOS_IDLE
    configASSERT(xTaskCreate(background, "background", 256, NULL, 1, &background_task) == pdPASS);
#endif
    rtos_start();
    return 97;
}
