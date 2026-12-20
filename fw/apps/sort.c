/* fw/apps/sort.c — 快速排序 1000 個有號整數。
 *
 * 遞迴（用到堆疊）、有號比較（BLT）、整個結構的複製（-O0 時 gcc 會呼叫 memcpy，-O2 時直接展開）。
 * 排完自己檢查是不是由小到大，再印出幾個統計值。 */
#include <stdint.h>

#include "fwlib.h"

#define N 1000

typedef struct {
    int32_t v[N];
} Array;

static void quicksort(int32_t* a, int lo, int hi) {
    while (lo < hi) {
        const int32_t pivot = a[lo + (hi - lo) / 2];
        int i = lo, j = hi;
        while (i <= j) {
            while (a[i] < pivot) ++i;
            while (a[j] > pivot) --j;
            if (i <= j) {
                const int32_t t = a[i];
                a[i] = a[j];
                a[j] = t;
                ++i;
                --j;
            }
        }
        /* 較短的一邊遞迴、較長的一邊用迴圈：堆疊深度不超過 log2(N)。 */
        if (j - lo < hi - i) {
            quicksort(a, lo, j);
            lo = i;
        } else {
            quicksort(a, i, hi);
            hi = j;
        }
    }
}

int main(void) {
    static Array original, sorted;
    uint32_t x = 2026;
    for (int i = 0; i < N; ++i) {
        x = x * 1103515245u + 12345u;
        original.v[i] = (int32_t)(x >> 8) - (1 << 23); /* -2^23 .. 2^23 - 1：有正有負 */
    }
    sorted = original; /* 結構整個複製 */
    quicksort(sorted.v, 0, N - 1);

    int ok = 1;
    uint32_t sum = 0;
    for (int i = 0; i < N; ++i) {
        if (i > 0 && sorted.v[i - 1] > sorted.v[i]) ok = 0;
        sum += (uint32_t)sorted.v[i];
    }
    fw_puts("min    = ");
    fw_print_dec(sorted.v[0]);
    fw_puts("\nmedian = ");
    fw_print_dec(sorted.v[N / 2]);
    fw_puts("\nmax    = ");
    fw_print_dec(sorted.v[N - 1]);
    fw_puts("\nsum    = ");
    fw_print_hex(sum);
    fw_puts("\nfirst  =");
    for (int i = 0; i < 5; ++i) {
        fw_putchar(' ');
        fw_print_dec(sorted.v[i]);
    }
    fw_puts(ok ? "\nsorted: yes\n" : "\nsorted: NO\n");
    return ok ? 0 : 1;
}
