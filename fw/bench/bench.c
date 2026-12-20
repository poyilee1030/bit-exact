/* fw/bench/bench.c — 量模擬器速度用的固定程式（Step 10）。
 *
 * 把三種常見的工作各做 ROUNDS 輪：查表 CRC（讀記憶體、移位）、插入排序（比較、分支、讀寫）、
 * 整數矩陣乘法（乘法、位址計算）。最後印出一個總和：x86 版也印同一個數，scripts/bench.sh
 * 每跑一次都比一次，確保「變快」的模擬器沒有算錯。
 * 總共約 4800 萬條指令（-O2），在本機的模擬器上約一秒：夠長，啟動的時間可以忽略。 */
#include <stdint.h>

#include "fwlib.h"

#define ROUNDS 300
#define BUF 4096
#define SORT_N 256
#define MAT_N 12

static uint32_t table[256];
static uint8_t buf[BUF];
static int32_t arr[SORT_N];
static int32_t ma[MAT_N][MAT_N], mb[MAT_N][MAT_N], mc[MAT_N][MAT_N];

static uint32_t lcg(uint32_t* x) {
    *x = *x * 1103515245u + 12345u;
    return *x >> 8;
}

static uint32_t crc_round(void) {
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < BUF; ++i) c = table[(c ^ buf[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static uint32_t sort_round(uint32_t* seed) {
    for (int i = 0; i < SORT_N; ++i) arr[i] = (int32_t)(lcg(seed) & 0xFFFF) - 0x8000;
    for (int i = 1; i < SORT_N; ++i) {
        const int32_t v = arr[i];
        int j = i - 1;
        while (j >= 0 && arr[j] > v) {
            arr[j + 1] = arr[j];
            --j;
        }
        arr[j + 1] = v;
    }
    return (uint32_t)arr[0] ^ (uint32_t)arr[SORT_N / 2] ^ (uint32_t)arr[SORT_N - 1];
}

static uint32_t mat_round(uint32_t* seed) {
    for (int i = 0; i < MAT_N; ++i)
        for (int j = 0; j < MAT_N; ++j) {
            ma[i][j] = (int32_t)(lcg(seed) & 0xFF) - 128;
            mb[i][j] = (int32_t)(lcg(seed) & 0xFF) - 128;
        }
    uint32_t sum = 0;
    for (int i = 0; i < MAT_N; ++i)
        for (int j = 0; j < MAT_N; ++j) {
            int32_t acc = 0;
            for (int k = 0; k < MAT_N; ++k) acc += ma[i][k] * mb[k][j];
            mc[i][j] = acc;
            sum += (uint32_t)acc;
        }
    return sum;
}

int main(void) {
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        table[i] = c;
    }
    uint32_t seed = 2026;
    for (uint32_t i = 0; i < BUF; ++i) buf[i] = (uint8_t)lcg(&seed);

    uint32_t total = 0;
    for (int r = 0; r < ROUNDS; ++r) {
        buf[r] ^= (uint8_t)r; /* 每一輪的輸入都不一樣，編譯器不能把迴圈算一次就好 */
        total = total * 31u + crc_round();
        total = total * 31u + sort_round(&seed);
        total = total * 31u + mat_round(&seed);
    }
    fw_puts("bench: ");
    fw_print_hex(total);
    fw_putchar('\n');
    return 0;
}
