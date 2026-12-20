/* fw/apps/crc32.c — CRC-32（IEEE 802.3，zlib／PNG 用的那一個）。
 *
 * 查表法：先算 256 個項目的表（放在 .bss，順便檢查啟動碼有沒有清 .bss），再一個位元組查一次表。
 * 第一個字串的答案是標準的「check value」0xCBF43926：算錯就回傳 1。 */
#include <stdint.h>

#include "fwlib.h"

static uint32_t table[256];

static void make_table(void) {
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        table[i] = c;
    }
}

static uint32_t crc32(const uint8_t* p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) c = table[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static uint32_t length(const char* s) {
    uint32_t n = 0;
    while (s[n]) ++n;
    return n;
}

static void report(const char* name, uint32_t crc) {
    fw_puts("crc32(");
    fw_puts(name);
    fw_puts(") = ");
    fw_print_hex(crc);
    fw_putchar('\n');
}

int main(void) {
    static const char check[] = "123456789";
    static const char fox[] = "The quick brown fox jumps over the lazy dog";
    static uint8_t buf[4096];
    uint32_t x = 12345;
    for (uint32_t i = 0; i < sizeof buf; ++i) {
        x = x * 1103515245u + 12345u; /* 線性同餘：無號數的溢位是繞回，C 有定義 */
        buf[i] = (uint8_t)(x >> 16);
    }

    make_table();
    const uint32_t c1 = crc32((const uint8_t*)check, length(check));
    report("\"123456789\"", c1);
    report("fox", crc32((const uint8_t*)fox, length(fox)));
    report("random 4 KiB", crc32(buf, sizeof buf));
    return c1 == 0xCBF43926u ? 0 : 1;
}
