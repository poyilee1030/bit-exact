/* fw/lib/rv_console.c — 模擬器（與 Spike）上的 fw_putchar，以及編譯器可能自動呼叫的記憶體函式。
 *
 * console 是一個 ns16550 UART，位址 0x10000000（和 Spike 一樣）：
 *   偏移 0 THR：寫一個位元組就送出一個字元
 *   偏移 5 LSR：bit 5（THRE）= 1 表示可以再寫
 * 模擬器上 LSR 永遠是「可以寫」；照真正的 UART 的寫法先等它，同一份程式放到硬體上也對。 */
#include <stddef.h>
#include <stdint.h>

#include "fwlib.h"

#define UART_BASE 0x10000000u
#define UART_THR (*(volatile uint8_t*)(UART_BASE + 0))
#define UART_LSR (*(volatile uint8_t*)(UART_BASE + 5))
#define LSR_THRE 0x20u

void fw_putchar(char c) {
    while ((UART_LSR & LSR_THRE) == 0) {
    }
    UART_THR = (uint8_t)c;
}

/* 沒有 C 函式庫，但 gcc 在 -O2 下會把「清一塊陣列」「複製一個結構」換成 memset／memcpy 的呼叫
 * （C 標準允許編譯器這樣做），所以要自己提供。寫成最直接的迴圈：
 * 整個韌體用 -fno-tree-loop-distribute-patterns 編（fw/CMakeLists.txt），免得 gcc 把這些迴圈
 * 認成 memset／memcpy 再換回呼叫，變成自己呼叫自己。 */
void* memcpy(void* dst, const void* src, size_t n) {
    uint8_t* d = dst;
    const uint8_t* s = src;
    while (n--) *d++ = *s++;
    return dst;
}

void* memmove(void* dst, const void* src, size_t n) {
    uint8_t* d = dst;
    const uint8_t* s = src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else {
        while (n--) d[n] = s[n];
    }
    return dst;
}

void* memset(void* dst, int c, size_t n) {
    uint8_t* d = dst;
    while (n--) *d++ = (uint8_t)c;
    return dst;
}

int memcmp(const void* a, const void* b, size_t n) {
    const uint8_t* x = a;
    const uint8_t* y = b;
    for (; n; --n, ++x, ++y)
        if (*x != *y) return *x < *y ? -1 : 1;
    return 0;
}
