/* fw/lib/host.c — x86 版的 fw_putchar：交給 C 函式庫。用來產生「標準答案」的輸出。 */
#include <stdio.h>

#include "fwlib.h"

void fw_putchar(char c) { putchar((unsigned char)c); }
