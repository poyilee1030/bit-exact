/* linux/tests/module_tool.c — 在客體裡操作核心模組的小工具（Step 48），由 tests/test_linux_*.sh 帶進去。
 *
 * 這個 Linux 沒有 shell，也沒有 insmod、cat。每個參數是一個動作，照順序做，有一個不成功就停，結束碼 1：
 *   load[=參數]   載入 /bitexact_npu.ko，參數用逗號隔開（load=selftest=1,repeat=9）
 *   unload        卸載
 *   reload=N      卸載再載入，N 次
 *   bound／unbound  核心有沒有把驅動配給 NPU
 *   cat=檔案      印出來
 *   exec=程式,參數,…  跑一支程式，結束碼要是 0
 *   dmaleft       NPU 還有沒有沒還的 DMA 緩衝區（要除錯用的核心）；有就印出來
 *   leaks         請核心找漏掉的記憶體（要除錯用的核心，加上核心參數 kmemleak=on）；找到就印出來 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

static int load(const char *params) {
    char text[256];
    snprintf(text, sizeof text, "%s", params);
    for (char *p = text; *p; ++p)
        if (*p == ',') *p = ' ';
    int fd = open("/bitexact_npu.ko", O_RDONLY);
    int bad = fd < 0 || syscall(SYS_finit_module, fd, text, 0) != 0;
    if (bad) printf("load: %s\n", strerror(errno));
    if (fd >= 0) close(fd);
    return bad;
}

static int unload(void) {
    int bad = syscall(SYS_delete_module, "bitexact_npu", O_NONBLOCK) != 0;
    if (bad) printf("unload: %s\n", strerror(errno));
    return bad;
}

static int bound(void) { return access("/sys/bus/platform/drivers/bitexact-npu/10010000.npu", F_OK) == 0; }

static void debugfs(void) {
    if (access("/sys/kernel/debug/dma-api", F_OK) != 0) mount("none", "/sys/kernel/debug", "debugfs", 0, NULL);
}

/* 印出整個檔案，回傳印了幾個位元組；開不起來是 -1。 */
static long cat(const char *path) {
    char buf[4096];
    long total = 0, n;
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        printf("%s: %s\n", path, strerror(errno));
        return -1;
    }
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        fwrite(buf, 1, (size_t)n, stdout);
        total += n;
    }
    close(fd);
    if (n < 0) return printf("%s: read: %s\n", path, strerror(errno)), -1; /* 讀不到不能當成「裡面是空的」 */
    return total;
}

/* DMA 除錯記著每一塊配出去的緩衝區，一行一塊。平台裝置卸載時它不會主動說還有沒還的（PCI 才會），所以自己去問。 */
static int dma_left(void) {
    static const char file[] = "/sys/kernel/debug/dma-api/dump";
    char line[512];
    int left = 0;
    debugfs();
    FILE *f = fopen(file, "r");
    if (!f) return printf("dmaleft: %s: %s\n", file, strerror(errno)), 1;
    while (fgets(line, sizeof line, f))
        if (strstr(line, "10010000.npu")) left = 1, printf("dmaleft: %s", line);
    fclose(f);
    return left;
}

static int leaks(void) {
    static const char file[] = "/sys/kernel/debug/kmemleak";
    debugfs();
    int fd = open(file, O_WRONLY);
    if (fd < 0) return printf("leaks: %s: %s\n", file, strerror(errno)), 1;
    sleep(6);                 /* 配來不到 5 秒的它不說：可能只是還沒記下來 */
    for (int i = 0; i < 2; ++i)  /* 掃兩次：內容和上一次掃的時候不同的，它當成還在用 */
        if (write(fd, "scan", 4) != 4) return printf("leaks: scan: %s\n", strerror(errno)), 1;
    close(fd);
    long found = cat(file);
    printf("leaks: %s\n", found == 0 ? "none" : "FOUND");
    return found != 0;
}

static int run(char *words) {
    char *args[16] = {NULL};
    int n = 0, status = 0;
    for (char *w = strtok(words, ","); w && n < 15; w = strtok(NULL, ",")) args[n++] = w;
    fflush(stdout);
    pid_t child = fork();
    if (child == 0) {
        execv(args[0], args);
        printf("exec: %s: %s\n", args[0], strerror(errno));
        fflush(stdout);
        _exit(127);
    }
    return child < 0 || waitpid(child, &status, 0) != child || status != 0;
}

static int act(char *a) {
    char *value = strchr(a, '=');
    if (value) *value++ = '\0';
    if (!strcmp(a, "load")) return load(value ? value : "");
    if (!strcmp(a, "unload")) return unload();
    if (!strcmp(a, "bound")) return !bound();
    if (!strcmp(a, "unbound")) return bound();
    if (!strcmp(a, "cat") && value) return cat(value) < 0;
    if (!strcmp(a, "exec") && value) return run(value);
    if (!strcmp(a, "leaks")) return leaks();
    if (!strcmp(a, "dmaleft")) return dma_left();
    if (!strcmp(a, "reload") && value) {
        for (int i = atoi(value); i > 0; --i)
            if (unload() || load("")) return 1;
        return 0;
    }
    printf("unknown action\n");
    return 1;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);  /* 和核心自己的訊息照先後交錯 */
    for (int i = 1; i < argc; ++i) {
        printf("# %s\n", argv[i]);
        if (act(argv[i]) != 0) return printf("FAILED: %s\n", argv[i]), 1;
    }
    return 0;
}
