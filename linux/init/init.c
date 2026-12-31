/* linux/init/init.c — 核心開好機之後跑的第一支程式（PID 1，Step 47）。
 *
 * 發行版的這個位置是 systemd。這裡只做四件事：掛上三個虛擬檔案系統、載入核心模組（有的話）、
 * 跑一支指定的程式、關機。
 *
 *   核心 ──▶ /init --run 程式 參數…      （來自核心命令列裡「--」後面的部分）
 *             ├─ 掛 /dev、/proc、/sys
 *             ├─ 載入 /lib/modules/ 底下的每一個 .ko（Step 48）
 *             ├─ fork＋exec 那支程式，等它結束
 *             └─ 印「init: result N」，關機
 *
 * 結束碼沒有辦法直接傳到外面：關機就是關機，QEMU 的結束碼永遠是 0。所以印出來，讓 scripts/run_linux.sh 去讀。
 * PID 1 不能結束（核心會 panic），所以每一條路最後都要走到關機。 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <termios.h>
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

/* 載入模組：把整個 .ko 交給核心，連結與初始化都在核心裡做。沒有這個目錄就是沒有模組，不算錯。 */
static int load_modules(void) {
    static const char dir[] = "/lib/modules";
    DIR *d = opendir(dir);
    if (!d) return 0;
    int result = 0;
    for (struct dirent *e; (e = readdir(d));) {
        const char *dot = strrchr(e->d_name, '.');
        if (!dot || strcmp(dot, ".ko") != 0) continue;
        char path[sizeof dir + 1 + sizeof e->d_name];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        int fd = open(path, O_RDONLY);
        if (fd < 0 || syscall(SYS_finit_module, fd, "", 0) != 0) {
            printf("init: cannot load %s: %s\n", path, strerror(errno));
            result = CANNOT_RUN;
        }
        if (fd >= 0) close(fd);
    }
    closedir(d);
    return result;
}

/* 跑一支程式，等它結束。回傳它的結束碼；被訊號殺掉就是 128 + 訊號（也和 shell 相同）。 */
static int run(char **argv) {
    fflush(stdout); /* 不清掉的話，fork 之後兩邊各印一次 */
    pid_t child = fork();
    if (child < 0) { /* 不檢查的話，底下的 wait 也回傳 -1，看起來就像小孩正常結束了 */
        printf("init: fork: %s\n", strerror(errno));
        return CANNOT_RUN;
    }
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

/* 核心不認得的字也會放進 argv，排在「--」那些的前面：所以找到 --run 才算數，不是拿 argv[1]。 */
static char **program(char **argv) {
    while (*argv && strcmp(*argv, "--run") != 0) ++argv;
    return *argv ? argv + 1 : argv;
}

int main(int argc, char **argv) {
    (void)argc;
    struct utsname u;
    uname(&u);
    printf("init: Linux %s %s\n", u.release, u.machine);
    fflush(stdout); /* 載入模組時核心也會印字：先後順序要對 */
    int result = mount_all();
    if (result == 0) result = load_modules();
    char **what = program(argv);
    if (result == 0 && *what) result = run(what);
    /* 前面的換行：那支程式的最後一行可能沒有換行。 */
    printf("\ninit: result %d\n", result & 0xFF);
    fflush(stdout);
    tcdrain(STDOUT_FILENO); /* fflush 只送到核心的緩衝區：等 UART 送完再關機 */
    reboot(RB_POWER_OFF);
    printf("init: cannot power off: %s\n", strerror(errno));
    fflush(stdout);
    for (;;) pause();
}
