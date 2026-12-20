/* fw/lib/print.c — 印字串與數字。模擬器版與 x86 版共用，只依賴 fw_putchar。 */
#include "fwlib.h"

void fw_puts(const char* s) {
    while (*s) fw_putchar(*s++);
}

void fw_print_hex(uint32_t v) {
    static const char digits[] = "0123456789abcdef";
    fw_putchar('0');
    fw_putchar('x');
    for (int shift = 28; shift >= 0; shift -= 4) fw_putchar(digits[(v >> shift) & 0xF]);
}

void fw_print_udec(uint32_t v) {
    char buf[10]; /* 2^32 - 1 = 4294967295：最多 10 位 */
    int n = 0;
    do {
        buf[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    while (n > 0) fw_putchar(buf[--n]);
}

void fw_print_dec(int32_t v) {
    if (v < 0) {
        fw_putchar('-');
        /* -2^31 取負會溢位（C 的未定義行為）：先轉無號再取負，結果是 2^31。 */
        fw_print_udec(0u - (uint32_t)v);
    } else {
        fw_print_udec((uint32_t)v);
    }
}
