/* fw/apps/matmul.c — 16×16 的整數矩陣乘法 C = A × B。
 *
 * 用到 MUL（M 擴充）；值都很小（-8..7），乘加的結果放得進 int32_t，不會有號溢位。
 * 印出對角線的和（trace）與一個加權的檢查碼。也用 C = A × I 檢查乘法本身。 */
#include <stdint.h>

#include "fwlib.h"

#define N 16

static int32_t a[N][N], b[N][N], c[N][N];

static void matmul(int32_t out[N][N], int32_t x[N][N], int32_t y[N][N]) {
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < N; ++j) {
            int32_t s = 0;
            for (int k = 0; k < N; ++k) s += x[i][k] * y[k][j];
            out[i][j] = s;
        }
}

int main(void) {
    uint32_t x = 7;
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < N; ++j) {
            x = x * 1103515245u + 12345u;
            a[i][j] = (int32_t)((x >> 16) & 15) - 8;
            x = x * 1103515245u + 12345u;
            b[i][j] = (int32_t)((x >> 16) & 15) - 8;
        }

    /* A × I = A：乘法本身對不對。 */
    int32_t eye[N][N] = {{0}}; /* 區域陣列清成 0：gcc 會呼叫 memset（-O0、-O2 都是） */
    for (int i = 0; i < N; ++i) eye[i][i] = 1;
    matmul(c, a, eye);
    int ok = 1;
    for (int i = 0; i < N; ++i)
        for (int j = 0; j < N; ++j)
            if (c[i][j] != a[i][j]) ok = 0;

    matmul(c, a, b);
    int32_t trace = 0;
    uint32_t check = 0;
    for (int i = 0; i < N; ++i) {
        trace += c[i][i];
        for (int j = 0; j < N; ++j) check = check * 31u + (uint32_t)c[i][j];
    }
    fw_puts("c[0][0] = ");
    fw_print_dec(c[0][0]);
    fw_puts("\nc[15][15] = ");
    fw_print_dec(c[N - 1][N - 1]);
    fw_puts("\ntrace   = ");
    fw_print_dec(trace);
    fw_puts("\ncheck   = ");
    fw_print_hex(check);
    fw_puts(ok ? "\nA*I == A: yes\n" : "\nA*I == A: NO\n");
    return ok ? 0 : 1;
}
