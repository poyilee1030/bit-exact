/* fw/rtos/include/string.h — FreeRTOS-Kernel 要的那幾個（交叉編譯器沒有 C 函式庫，決策 D85）。函式在 fw/lib/rv_console.c。 */
#ifndef FW_STRING_H
#define FW_STRING_H
#include <stddef.h>
void* memcpy(void* dst, const void* src, size_t n);
void* memset(void* dst, int c, size_t n);
int memcmp(const void* a, const void* b, size_t n);
#endif
