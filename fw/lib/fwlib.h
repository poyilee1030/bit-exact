/* fw/lib/fwlib.h — 韌體的最小函式庫：只有印字。
 *
 * 同一份應用程式（fw/apps 底下的 .c）有兩種建法，輸出要一模一樣：
 *   - 在模擬器上：fw_putchar 寫 console 裝置（fw/lib/rv_console.c）
 *   - 在 x86 上：fw_putchar 呼叫 C 函式庫的 putchar（fw/lib/host.c）
 * 印數字的函式（fw/lib/print.c）兩邊共用，只依賴 fw_putchar。
 * 不用 printf：沒有 C 函式庫可以靠，自己寫的東西要小到看得懂。 */
#ifndef FWLIB_H
#define FWLIB_H

#include <stdint.h>

void fw_putchar(char c);
void fw_puts(const char* s);           /* 不自動換行 */
void fw_print_hex(uint32_t v);         /* 0x 加 8 位十六進位 */
void fw_print_udec(uint32_t v);        /* 無號十進位 */
void fw_print_dec(int32_t v);          /* 有號十進位 */

#endif
