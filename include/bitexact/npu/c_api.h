/* NPU 模型的 C 介面（Step 45）：給不是 C++ 的程式用，第一個使用者是 QEMU 裡的裝置（qemu/hw/bitexact_npu.c）。
 *
 * 這個標頭 C 與 C++ 都能讀。模型本身是 libbitexact_npu.so（CMake 的 bitexact_npu），只露出一個函式
 * bx_npu_get_api()，它回傳一張函式指標的表。所以使用者執行時才載入（dlopen），改了模型不用重編使用者。
 *
 *   const bx_npu_api *api = bx_npu_get_api();
 *   if (api->version != BX_NPU_API_VERSION) …兩邊不是同一版，不能用…
 *   bx_npu *npu = api->create(0x80000000, 16 << 20, my_dma, my_data);
 *   api->write(npu, 0x010, 4, 1);              // CTRL.START
 *   …過了 api->cycles_to_event(npu) 個週期之後…
 *   api->run_to_event(npu);                     // 做完：寫輸出、DONE = 1
 *
 * 時間由使用者管：模型只說「還要幾個週期會有事」，使用者排好鬧鐘，時間到再叫它。
 * 行為照 docs/npu-spec.md 第 6、7、10 節，和模擬器裡的 NpuDevice 是同一份程式。 */
#ifndef BITEXACT_NPU_C_API_H
#define BITEXACT_NPU_C_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 這張表的樣子或意思一變就加 1。QEMU 是另外編的，新舊混用時要停下來，不能拿錯的函式指標去叫。 */
#define BX_NPU_API_VERSION 1u

/* 回傳值。BROKEN 是模型自己出了問題（C++ 丟了例外），不是韌體的錯；原因用 error() 問。 */
enum { BX_NPU_OK = 0, BX_NPU_FAULT = 1, BX_NPU_BROKEN = 2 };

typedef struct bx_npu bx_npu; /* 裡面是什麼，使用者不用知道 */

/* NPU 要讀寫 RAM 時叫這個函式：搬 size 個位元組。回傳 0 = 成功，其他 = 那裡沒有東西。
 * 會在 write()、run_to_event() 執行到一半的時候被叫，所以裡面不能再叫同一個 NPU 的函式。 */
typedef int (*bx_npu_dma)(void *opaque, uint32_t addr, void *data, uint32_t size, int is_write);

typedef struct bx_npu_api {
    uint32_t version; /* 一定是第一個欄位：版本不同時，後面的都不能相信 */
    /* [ram_base, ram_base + ram_size) 是規格 7.2 說的「RAM」。失敗回傳 NULL。 */
    bx_npu *(*create)(uint32_t ram_base, uint32_t ram_size, bx_npu_dma dma, void *opaque);
    void (*destroy)(bx_npu *npu);
    /* offset 是相對於 NPU 基底的位移。不是對齊的 4 個位元組就回傳 BX_NPU_FAULT。 */
    int (*read)(bx_npu *npu, uint32_t offset, unsigned size, uint32_t *value);
    int (*write)(bx_npu *npu, uint32_t offset, unsigned size, uint32_t value);
    int (*irq)(const bx_npu *npu);                  /* 中斷線現在是不是高的 */
    uint64_t (*cycles_to_event)(const bx_npu *npu); /* 再幾個週期會有事；沒在算就是 0 */
    int (*run_to_event)(bx_npu *npu);               /* 走到那一刻 */
    int (*reset)(bx_npu *npu);                      /* 回到剛建立時的樣子，正在算的層中止 */
    const char *(*error)(const bx_npu *npu);        /* 最近一次 BX_NPU_BROKEN 的原因 */
} bx_npu_api;

const bx_npu_api *bx_npu_get_api(void);
typedef const bx_npu_api *(*bx_npu_get_api_fn)(void); /* dlsym 拿到的指標轉成這一種 */

#ifdef __cplusplus
}
#endif
#endif
