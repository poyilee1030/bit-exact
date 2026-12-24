/* fw/apps/rtos_queue.c — Step 37：FreeRTOS 上的兩個工作與一個佇列。
 *
 *   送的人連續送 1 到 100，佇列只有 4 格：滿了就睡，等有空位
 *   收的人收到就檢查順序；每收 10 個去睡 2 個 tick，佇列就會滿。送的人每送 25 個睡 5 個 tick，佇列就會空
 *   最後檢查 vTaskDelay(10) 剛好過了 10 個 tick
 * 開頭是 stats 的行和時間有關，兩邊不同；其他每一行，本模擬器與 Spike 要一樣。
 *
 * 故意出錯的版本（-D）：RTOS_BAD_STACK 把堆疊用爆、RTOS_BAD_ASSERT 拿 NULL 當佇列、RTOS_BAD_TRAP 讀不存在的位址。 */
#include <stdint.h>

#include "FreeRTOS.h"
#include "fwlib.h"
#include "queue.h"
#include "rtos_main.h"
#include "task.h"

#define ITEMS 100u
#define QUEUE_LENGTH 4u

static QueueHandle_t queue;
static uint32_t found_full, found_empty;

#ifdef RTOS_BAD_STACK
static void __attribute__((noinline)) use_stack(int depth) {
    volatile uint32_t block[32];
    for (int i = 0; i < 32; ++i) block[i] = 0;
    if (depth > 0) use_stack(depth - 1);
    block[0] = block[31];
}
#endif

static void sender(void* arg) {
    (void)arg;
#ifdef RTOS_BAD_STACK
    use_stack(4); /* 5 層 × 128 位元組以上，堆疊只有 128 個字 */
    taskYIELD();  /* 換出去的時候才會檢查堆疊；在那之前，被蓋掉的是別人的記憶體（這裡是佇列） */
#endif
#ifdef RTOS_BAD_ASSERT
    xQueueSend(NULL, &found_full, 0);
#endif
#ifdef RTOS_BAD_TRAP
    *(volatile uint32_t*)0x40000000u = 1;
#endif
    for (uint32_t i = 1; i <= ITEMS; ++i) {
        if (uxQueueSpacesAvailable(queue) == 0) ++found_full;
        xQueueSend(queue, &i, portMAX_DELAY); /* 滿了就睡，有空位才醒 */
        if (i % 25 == 0) vTaskDelay(5);
    }
    vTaskDelete(NULL); /* 工作的函式不能 return */
}

static void receiver(void* arg) {
    (void)arg;
    uint32_t bad = 0, sum = 0;
    for (uint32_t want = 1; want <= ITEMS; ++want) {
        uint32_t got = 0;
        if (uxQueueMessagesWaiting(queue) == 0) ++found_empty;
        xQueueReceive(queue, &got, portMAX_DELAY);
        if (got != want) ++bad;
        sum += got;
        if (want % 10 == 0) vTaskDelay(2);
    }
    fw_puts("received 100, out of order ");
    fw_print_udec(bad);
    fw_puts(", sum ");
    fw_print_udec(sum);
    fw_puts(found_full > 0 && found_empty > 0 ? "\nqueue was full and empty\n" : "\nqueue was never full or never empty\n");

    vTaskDelay(1); /* 先對齊：接下來的兩行剛好在一個 tick 的開頭 */
    const TickType_t before = xTaskGetTickCount();
    vTaskDelay(10);
    const uint32_t waited = xTaskGetTickCount() - before;
    fw_puts("vTaskDelay(10) took ");
    fw_print_udec(waited);
    fw_puts(" ticks\nstats full ");
    fw_print_udec(found_full);
    fw_puts("\nstats empty ");
    fw_print_udec(found_empty);
    fw_puts("\nstats ticks ");
    fw_print_udec(xTaskGetTickCount());
    fw_puts("\n");
    rtos_exit(bad != 0 || sum != ITEMS * (ITEMS + 1) / 2 || waited != 10 || found_full == 0 || found_empty == 0);
}

int main(void) {
    queue = xQueueCreate(QUEUE_LENGTH, sizeof(uint32_t));
    configASSERT(queue != NULL);
    configASSERT(xTaskCreate(sender, "sender", configMINIMAL_STACK_SIZE, NULL, 1, NULL) == pdPASS);
    configASSERT(xTaskCreate(receiver, "receiver", 2 * configMINIMAL_STACK_SIZE, NULL, 1, NULL) == pdPASS);
    rtos_start();
    return 97;
}
