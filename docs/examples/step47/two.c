/* 第 47 章：兩支程式，同一個位址，不同的內容；寫錯位址只有自己被殺掉。 */
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

static int x = 1;

int main(void) {
    printf("x at %p\n", (void *)&x);
    fflush(stdout);
    if (fork() == 0) { /* 小孩：從這裡開始是另一支程式 */
        x = 2;
        printf("child : %p = %d, now writing 0x80200000\n", (void *)&x, x);
        fflush(stdout);
        *(volatile int *)0x80200000 = 0; /* 韌體（第 18 章）可以這樣寫；這裡不行 */
        printf("never printed\n");
        return 0;
    }
    int status;
    wait(&status);
    printf("parent: %p = %d, child killed by signal %d\n", (void *)&x, x, WTERMSIG(status));
    return 0;
}
