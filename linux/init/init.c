/* linux/init/init.c — 核心開好機之後跑的第一支程式（PID 1，Step 47）。
 *
 * 發行版的這個位置是 systemd。這裡只做三件事：掛上三個虛擬檔案系統、跑一支指定的程式、關機。
 *
 *   核心 ──▶ /init [程式 參數…]      （參數來自核心命令列裡「--」後面的部分）
 *             ├─ 掛 /dev、/proc、/sys
 *             ├─ fork＋exec 那支程式，等它結束
 *             └─ 印「init: result N」，關機
 *
 * 結束碼沒有辦法直接傳到外面：關機就是關機，QEMU 的結束碼永遠是 0。所以印出來，讓 scripts/run_linux.sh 去讀。
 * PID 1 不能結束（核心會 panic），所以每一條路最後都要走到關機。 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

enum { CANNOT_RUN = 127 }; /* 和 shell 相同：沒有跑成。原因在前一行 */

/* 掛載點（空的目錄）已經在 initramfs 裡，見 scripts/make_initramfs.py。 */
static int mount_all(void) {
    static const char *const what[][2] = {{"devtmpfs", "/dev"}, {"proc", "/proc"}, {"sysfs", "/sys"}};
    for (unsigned i = 0; i < sizeof what / sizeof *what; ++i) {
        if (mount("none", what[i][1], what[i][0], 0, NULL) != 0) {
            printf("init: cannot mount %s on %s: %s\n", what[i][0], what[i][1], strerror(errno));
            return CANNOT_RUN;
        }
    }
    return 0;
}

/* 跑一支程式，等它結束。回傳它的結束碼；被訊號殺掉就是 128 + 訊號（也和 shell 相同）。 */
static int run(char **argv) {
    fflush(stdout); /* 不清掉的話，fork 之後兩邊各印一次 */
    pid_t child = fork();
    if (child == 0) {
        execv(argv[0], argv);
        printf("init: cannot run %s: %s\n", argv[0], strerror(errno));
        fflush(stdout);
        _exit(CANNOT_RUN);
    }
    int status = 0;
    /* PID 1 也會收到別人留下的孤兒：等到的不是那一支就繼續等。 */
    for (;;) {
        pid_t done = wait(&status);
        if (done == child) break;
        if (done < 0 && errno != EINTR) {
            printf("init: wait: %s\n", strerror(errno));
            return CANNOT_RUN;
        }
    }
    return WIFSIGNALED(status) ? 128 + WTERMSIG(status) : WEXITSTATUS(status);
}

int main(int argc, char **argv) {
    struct utsname u;
    uname(&u);
    printf("init: Linux %s %s\n", u.release, u.machine);
    int result = mount_all();
    if (result == 0 && argc > 1) result = run(argv + 1);
    /* 前面的換行：那支程式的最後一行可能沒有換行。 */
    printf("\ninit: result %d\n", result & 0xFF);
    fflush(stdout);
    reboot(RB_POWER_OFF);
    printf("init: cannot power off: %s\n", strerror(errno));
    fflush(stdout);
    for (;;) pause();
}
