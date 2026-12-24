/* fw/rtos/rtos_main.h — FreeRTOS 的程式共用的啟動與結束（Step 37）。 */
#ifndef FW_RTOS_MAIN_H
#define FW_RTOS_MAIN_H

void rtos_start(void);                                /* 工作都建立好之後呼叫；不會回來 */
void rtos_exit(int code) __attribute__((noreturn));   /* 結束模擬：0 = 通過（和 main 的回傳值同一個意思） */

#endif
