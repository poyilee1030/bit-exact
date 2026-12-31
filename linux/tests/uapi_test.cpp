// linux/tests/uapi_test.cpp — 照 docs/npu-uapi.md 一條一條檢查 /dev/bitexact-npu（Step 51）。一般程式，在客體裡跑。
//
// 用法：uapi_test <題目檔> <第幾項的名稱…>    題目與答案（BXRL，由 NumPy 算）的格式見 test/tools/dump_random_layers.cpp
// 每一項印一行 PASS 或 FAIL；有一項沒過，結束碼 1。
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include "bitexact/npu/regs.h"  // NPU_ERR_*
#include "bitexact_npu.h"

namespace {

// 約定的排列：改了任何一個欄位，已經編好的程式就壞了。
static_assert(sizeof(bitexact_npu_info) == 32 && sizeof(bitexact_npu_run) == 64);
static_assert(offsetof(bitexact_npu_run, in_zero_point) == 24 && offsetof(bitexact_npu_run, error) == 32 &&
              offsetof(bitexact_npu_run, reserved) == 52);
static_assert(BITEXACT_NPU_IOC_INFO == 0x8020BE00u && BITEXACT_NPU_IOC_RUN == 0xC040BE01u);

constexpr size_t kSize = 256 * 1024;
int failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    std::fflush(stdout);
    failures += !ok;
}

// 開檔、對應，離開時還回去。
struct Device {
    int fd = open("/dev/bitexact-npu", O_RDWR);
    uint8_t* buf = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
    Device() {
        if (fd < 0 || buf == MAP_FAILED) {
            std::printf("FAIL  cannot open or map /dev/bitexact-npu: %s\n", std::strerror(errno));
            std::exit(1);
        }
    }
    ~Device() {
        munmap(buf, kSize);
        close(fd);
    }
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
};

struct Question {
    uint32_t seed, in_h, in_w, in_c, in_zp, out_h, out_w, out_c, cycles, overflow, record_size, input_size;
    std::vector<uint8_t> record, input, want;
};
std::vector<Question> questions;

bool read_questions(const char* path) {
    std::ifstream f(path, std::ios::binary);
    const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    size_t pos = 16;
    while (pos + 48 <= b.size()) {
        Question q{};
        std::memcpy(&q.seed, b.data() + pos, 48);  // 12 個連續的整數
        pos += 48;
        auto take = [&](size_t n) {
            const auto p = b.begin() + static_cast<std::ptrdiff_t>(pos);
            pos += n;
            return pos <= b.size() ? std::vector<uint8_t>(p, p + static_cast<std::ptrdiff_t>(n)) : std::vector<uint8_t>();
        };
        q.record = take(q.record_size);
        q.input = take(q.input_size);
        q.want = take(size_t{q.out_h} * q.out_w * q.out_c);
        questions.push_back(q);
    }
    return !questions.empty() && pos == b.size();
}

// 把一題放進緩衝區，回傳填好的參數。三樣東西照順序排，每一樣從 64 的倍數開始。
bitexact_npu_run put(const Device& d, const Question& q) {
    bitexact_npu_run run{};
    run.input = (q.record_size + 63) / 64 * 64;
    run.output = (run.input + q.input_size + 63) / 64 * 64;
    run.in_h = q.in_h, run.in_w = q.in_w, run.in_c = q.in_c;
    run.in_zero_point = static_cast<int32_t>(q.in_zp);
    std::copy(q.record.begin(), q.record.end(), d.buf + run.layer);
    std::copy(q.input.begin(), q.input.end(), d.buf + run.input);
    std::memset(d.buf + run.output, 0x5A, q.want.size());
    return run;
}

// 送出一層。回傳 0 或 errno。
int submit(int fd, bitexact_npu_run* run) { return ioctl(fd, BITEXACT_NPU_IOC_RUN, run) == 0 ? 0 : errno; }

bool right(const Device& d, const bitexact_npu_run& run, const Question& q) {
    return run.error == 0 && run.out_h == q.out_h && run.out_w == q.out_w && run.out_c == q.out_c && run.cycles == q.cycles &&
           std::equal(q.want.begin(), q.want.end(), d.buf + run.output);
}

bool solve(const Device& d, const Question& q) {
    bitexact_npu_run run = put(d, q);
    return submit(d.fd, &run) == 0 && right(d, run, q);
}

void info() {
    Device d;
    bitexact_npu_info i;
    std::memset(&i, 0xFF, sizeof i);
    check(ioctl(d.fd, BITEXACT_NPU_IOC_INFO, &i) == 0 && i.uapi_version == 1 && i.npu_version == 0x104 && i.array_n == 8 &&
              i.buffer_size == kSize && !i.reserved[0] && !i.reserved[1] && !i.reserved[2] && !i.reserved[3],
          "INFO：約定 1、硬體 1.4、8×8、256 KiB，保留的都是 0");
}

void layers() {
    Device d;
    size_t good = 0;
    for (const Question& q : questions) good += solve(d, q);
    check(good == questions.size(), "每一題的輸出、形狀、週期都對（" + std::to_string(good) + "/" + std::to_string(questions.size()) + "）");
}

void bad_arguments() {
    Device d;
    const Question& q = questions[0];
    struct Case {
        const char* what;
        std::function<void(bitexact_npu_run&)> change;
    };
    const Case cases[] = {
        {"layer 剛好在緩衝區外", [](auto& r) { r.layer = kSize; }},
        {"layer 是 0xFFFFFFFC", [](auto& r) { r.layer = 0xFFFFFFFCu; }},
        {"input 剛好在緩衝區外", [](auto& r) { r.input = kSize; }},
        {"output 剛好在緩衝區外", [](auto& r) { r.output = kSize; }},
        {"output 是 0xFFFFFFFF", [](auto& r) { r.output = 0xFFFFFFFFu; }},
        {"in_h 是 1025", [](auto& r) { r.in_h = 1025; }},
        {"in_h 是 2056：低 11 個位元剛好是 8", [](auto& r) { r.in_h = 2048 + 8; }},
        {"in_w 是 1025", [](auto& r) { r.in_w = 1025; }},
        {"in_c 是 0x80000001", [](auto& r) { r.in_c = 0x80000001u; }},
        {"in_zero_point 是 128", [](auto& r) { r.in_zero_point = 128; }},
        {"in_zero_point 是 -129", [](auto& r) { r.in_zero_point = -129; }},
        {"flags 是 1", [](auto& r) { r.flags = 1; }},
        {"reserved[0] 是 1", [](auto& r) { r.reserved[0] = 1; }},
        {"reserved[1] 是 1", [](auto& r) { r.reserved[1] = 1; }},
        {"reserved[2] 是 1", [](auto& r) { r.reserved[2] = 1; }},
    };
    for (const Case& c : cases) {
        bitexact_npu_run run = put(d, q);
        c.change(run);
        run.error = 77;  // 沒有做，就不該填結果
        const int e = submit(d.fd, &run);
        check(e == EINVAL && run.error == 77 && d.buf[(q.record_size + 63) / 64 * 64 + 64] == 0x5A, std::string("EINVAL：") + c.what);
    }
    // 程式沒清的輸出欄位不影響。
    bitexact_npu_run run = put(d, q);
    run.error = run.out_h = run.out_w = run.out_c = run.cycles = 0xDEADBEEFu;
    check(submit(d.fd, &run) == 0 && right(d, run, q), "驅動填的欄位，進來時是什麼都沒關係");

    check(ioctl(d.fd, BITEXACT_NPU_IOC_RUN, nullptr) == -1 && errno == EFAULT, "EFAULT：RUN 的指標是 NULL");
    check(ioctl(d.fd, BITEXACT_NPU_IOC_INFO, nullptr) == -1 && errno == EFAULT, "EFAULT：INFO 的指標是 NULL");
    // 前半頁讀得到、後半頁沒有對應：複製到一半才出錯。
    const long page = sysconf(_SC_PAGESIZE);
    auto* two = static_cast<uint8_t*>(mmap(nullptr, static_cast<size_t>(2 * page), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    munmap(two + page, static_cast<size_t>(page));
    check(ioctl(d.fd, BITEXACT_NPU_IOC_RUN, two + page - 32) == -1 && errno == EFAULT, "EFAULT：結構有一半沒有對應到記憶體");
    // 讀得到、寫不回去的結構：層做完了，結果放不回去。
    run = put(d, q);
    std::memcpy(two, &run, sizeof run);
    mprotect(two, static_cast<size_t>(page), PROT_READ);
    check(ioctl(d.fd, BITEXACT_NPU_IOC_RUN, two) == -1 && errno == EFAULT, "EFAULT：結構是唯讀的，結果寫不回去");
    munmap(two, static_cast<size_t>(page));

    check(ioctl(d.fd, _IO(BITEXACT_NPU_IOC_MAGIC, 2)) == -1 && errno == ENOTTY, "ENOTTY：沒有這個號碼");
    check(ioctl(d.fd, _IOC(_IOC_READ | _IOC_WRITE, BITEXACT_NPU_IOC_MAGIC, 1, 60), &run) == -1 && errno == ENOTTY, "ENOTTY：號碼對，但結構的大小不同");
    char byte = 0;
    check(read(d.fd, &byte, 1) == -1 && errno == EINVAL && write(d.fd, &byte, 1) == -1 && errno == EINVAL, "EINVAL：read、write");
    check(solve(d, q), "錯了這麼多次之後，正常的一層照樣對");
}

// 驅動放行、NPU 自己說不行的：ioctl 成功，error 是規格 7.3 的碼。
void npu_errors() {
    Device d;
    const Question& q = questions[0];
    struct Case {
        const char* what;
        uint32_t code;
        std::function<void(bitexact_npu_run&, uint8_t*)> change;
    };
    const Case cases[] = {
        {"層紀錄沒對齊", NPU_ERR_ADDR, [](auto& r, uint8_t*) { r.layer = 2; }},
        {"標頭超出緩衝區", NPU_ERR_ADDR, [](auto& r, uint8_t*) { r.layer = kSize - 4; }},
        {"輸出超出緩衝區一個位元組", NPU_ERR_ADDR, [&q](auto& r, uint8_t*) { r.output = static_cast<uint32_t>(kSize - q.want.size() + 1); }},
        {"輸入超出緩衝區", NPU_ERR_ADDR, [](auto& r, uint8_t*) { r.input = kSize - 1; }},
        {"層紀錄說它有 4 GiB", NPU_ERR_ADDR, [](auto&, uint8_t* b) { std::memset(b + 4, 0xFF, 4); }},
        {"種類不認得", NPU_ERR_LAYER_TYPE, [](auto&, uint8_t* b) { b[0] = 9; }},
        {"長度和內容不符", NPU_ERR_LAYER_SIZE, [](auto&, uint8_t* b) { b[4] += 4; }},
        {"邊長是 0", NPU_ERR_SHAPE, [](auto& r, uint8_t*) { r.in_h = 0; }},
        {"通道數不符", NPU_ERR_SHAPE, [](auto& r, uint8_t*) { r.in_c = 2; }},
    };
    for (const Case& c : cases) {
        bitexact_npu_run run = put(d, q);
        c.change(run, d.buf);
        const std::vector<uint8_t> before(d.buf, d.buf + kSize);
        const int e = submit(d.fd, &run);
        const bool same = std::equal(before.begin(), before.end(), d.buf);
        check(e == 0 && run.error == c.code && run.out_h == 0 && run.out_w == 0 && run.out_c == 0 && run.cycles == 4 && same,
              std::string("NPU 錯誤碼 ") + std::to_string(c.code) + "：" + c.what);
    }
    check(solve(d, q), "之後正常的一層照樣對");
}

void mapping() {
    Device d;
    auto map = [](int fd, size_t size, int flags, off_t offset) { return mmap(nullptr, size, PROT_READ | PROT_WRITE, flags, fd, offset); };
    check(map(d.fd, kSize + 1, MAP_SHARED, 0) == MAP_FAILED && errno == EINVAL, "EINVAL：對應的長度多一個位元組");
    check(map(d.fd, 4096, MAP_SHARED, 4096) == MAP_FAILED && errno == EINVAL, "EINVAL：位移不是 0");
    check(map(d.fd, kSize, MAP_PRIVATE, 0) == MAP_FAILED && errno == EINVAL, "EINVAL：私有的對應");
    auto* part = static_cast<uint8_t*>(map(d.fd, 4096, MAP_SHARED, 0));
    d.buf[100] = 42;
    check(part != MAP_FAILED && part[100] == 42, "再對應前面一段：看到的是同一塊");
    check(mremap(part, 4096, 2 * kSize, MREMAP_MAYMOVE) == MAP_FAILED, "對應好的不能再拉長");
    munmap(part, 4096);

    // 唯讀開檔：看得到內容，不能寫。
    const int ro = open("/dev/bitexact-npu", O_RDONLY);
    auto* look = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ, MAP_SHARED, ro, 0));
    check(look != MAP_FAILED && look[0] == 0 && mprotect(look, kSize, PROT_READ | PROT_WRITE) == -1 && errno == EACCES, "O_RDONLY：可以對應成唯讀，之後也改不成可寫");
    check(map(ro, kSize, MAP_SHARED, 0) == MAP_FAILED && errno == EACCES, "EACCES：O_RDONLY 卻要對應成可寫");
    munmap(look, kSize);
    close(ro);

    // close 之後對應還在：最後一個 munmap 才歸還。
    int fd = open("/dev/bitexact-npu", O_RDWR);
    auto* p = static_cast<uint8_t*>(map(fd, kSize, MAP_SHARED, 0));
    p[7] = 99;
    close(fd);
    Device other;  // 這時候配到的不能是同一塊
    other.buf[7] = 1;
    check(p[7] == 99, "close 之後對應還在，也沒有給別人");
    munmap(p, kSize);
}

void fresh() {
    bool zero = true, separate = true;
    for (int i = 0; i < 20; ++i) {
        Device a, b;
        zero = zero && std::all_of(a.buf, a.buf + kSize, [](uint8_t x) { return x == 0; });
        std::memset(a.buf, 0xA5, kSize);  // 下一個人不能看到這些
        separate = separate && std::all_of(b.buf, b.buf + kSize, [](uint8_t x) { return x == 0; });
        std::memset(b.buf, 0x3C, kSize);
        separate = separate && std::all_of(a.buf, a.buf + kSize, [](uint8_t x) { return x == 0xA5; });
    }
    check(zero, "剛開的緩衝區全是 0，看不到上一個人留下的（20 次）");
    check(separate, "同時開兩個：各有各的緩衝區");
}

// 兩支程式同時各送 1000 層。
void two_programs() {
    pid_t children[2];
    for (pid_t& child : children) {
        child = fork();
        if (child == 0) {
            Device d;
            size_t good = 0;
            const size_t offset = &child == &children[0] ? 0 : 3;  // 兩支錯開：同一時刻做的是不同的層
            for (size_t i = 0; i < 1000; ++i) good += solve(d, questions[(i + offset) % questions.size()]);
            _exit(good == 1000 ? 0 : 1);
        }
    }
    bool ok = true;
    for (const pid_t child : children) {
        int status = -1;
        ok = waitpid(child, &status, 0) == child && status == 0 && ok;
    }
    check(ok, "兩支程式同時各送 1000 層：答案都對");
}

// 隨機的參數與內容，亂送 10 萬次。只有文件寫的那些結果可以出現。
void random_arguments() {
    Device d;
    std::mt19937 gen(51);
    auto rnd = [&gen](uint32_t n) { return static_cast<uint32_t>(gen()) % n; };
    auto number = [&](uint32_t near) {  // 一半接近合理的值，一半是容易出事的值
        const uint32_t edge[] = {0, 1, 7, 1024, 1025, 2047, 2048, kSize - 1, kSize, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu};
        return rnd(2) ? near : rnd(2) ? edge[rnd(12)] : static_cast<uint32_t>(gen());
    };
    int unexpected = 0, answered = 0, computed = 0;
    for (int i = 0; i < 100000; ++i) {
        const Question& q = questions[rnd(static_cast<uint32_t>(questions.size()))];
        bitexact_npu_run run = put(d, q);
        const bool wild = rnd(4) != 0;
        if (wild) {
            uint32_t* const fields[] = {&run.layer, &run.input, &run.output, &run.in_h, &run.in_w, &run.in_c,
                                        reinterpret_cast<uint32_t*>(&run.in_zero_point), &run.flags, &run.reserved[rnd(3)]};
            for (uint32_t n = 1 + rnd(3); n > 0; --n) {
                uint32_t& f = *fields[rnd(9)];
                f = number(f);
            }
        } else if (rnd(2)) {
            d.buf[rnd(q.record_size)] ^= static_cast<uint8_t>(1u << rnd(8));  // 層紀錄裡改一個位元
        }
        const int e = submit(d.fd, &run);
        answered += e == 0;
        computed += e == 0 && run.error == 0;
        if (e != 0 && e != EINVAL) ++unexpected;
        if (e == 0 && run.error > NPU_ERR_TOO_LARGE) ++unexpected;
    }
    std::printf("random: %d answered by the NPU, %d computed, %d unexpected\n", answered, computed, unexpected);
    check(unexpected == 0 && computed > 10000 && answered - computed > 5000 && answered < 90000, "隨機的參數 10 萬組：只出現文件寫的結果");
    check(solve(d, questions[0]), "之後正常的一層照樣對");
}

// 一直開到記憶體不夠：說 ENOMEM，不會拖垮別人；關掉之後又能用。
void memory() {
    std::vector<int> fds;
    int e = 0;
    while (e == 0 && fds.size() < 4000) {
        const int fd = open("/dev/bitexact-npu", O_RDWR);
        if (fd < 0) e = errno;
        else fds.push_back(fd);
    }
    for (const int fd : fds) close(fd);
    std::printf("memory: %zu buffers\n", fds.size());
    Device d;
    check(e == ENOMEM && fds.size() > 50 && solve(d, questions[0]), "ENOMEM：一直開到記憶體不夠；全部關掉之後，正常的一層照樣對");
}

// 裝置檔與模組的規矩。
void ownership() {
    struct stat st;
    check(stat("/dev/bitexact-npu", &st) == 0 && S_ISCHR(st.st_mode) && (st.st_mode & 0777) == 0600 && st.st_uid == 0, "裝置檔預設只有 root 能開");
    const pid_t child = fork();
    if (child == 0) {
        if (setuid(1000) != 0) _exit(2);
        _exit(open("/dev/bitexact-npu", O_RDWR) == -1 && errno == EACCES ? 0 : 1);
    }
    int status = -1;
    check(waitpid(child, &status, 0) == child && status == 0, "EACCES：不是 root");
    {
        Device d;
        check(syscall(SYS_delete_module, "bitexact_npu", O_NONBLOCK) == -1 && errno == EWOULDBLOCK, "EWOULDBLOCK：有人開著檔案時卸載模組");
        check(solve(d, questions[0]), "…被拒絕之後照樣能用");
    }
    check(access("/sys/bus/platform/drivers/bitexact-npu", F_OK) == 0 && access("/sys/bus/platform/drivers/bitexact-npu/unbind", F_OK) != 0,
          "不能從 /sys 單獨把驅動拿掉");
}

void on_alarm(int) {}

// 過一會兒收到 SIGALRM。另外開一支來送：我們的核心沒有開計時器的系統呼叫（setitimer）。
void alarm_in(useconds_t microseconds, int flags) {
    struct sigaction sa {};
    sa.sa_handler = on_alarm;
    sa.sa_flags = flags;
    sigaction(SIGALRM, &sa, nullptr);
    if (fork() == 0) {
        usleep(microseconds);
        kill(getppid(), SIGALRM);
        _exit(0);
    }
}

// 要配 x-test-hang=1（第一次啟動永遠做不完）與 timeout_ms=1500。
void timeout() {
    const pid_t child = fork();
    if (child == 0) {
        Device d;
        bitexact_npu_run run = put(d, questions[0]);
        _exit(submit(d.fd, &run) == ETIMEDOUT ? 0 : 1);
    }
    Device d;
    usleep(300000);  // 讓另一支先送出：它的那一層卡住了，後面的都在排隊
    bitexact_npu_run run = put(d, questions[0]);
    alarm_in(200000, 0);
    check(submit(d.fd, &run) == EINTR && d.buf[run.output] == 0x5A, "EINTR：排隊時收到訊號，這一層沒有開始");
    alarm_in(200000, SA_RESTART);
    check(submit(d.fd, &run) == 0 && right(d, run, questions[0]), "處理函式設了 SA_RESTART：核心自己重送，前一支逾時之後就輪到它，答案是對的");
    int status = -1;
    check(waitpid(child, &status, 0) == child && status == 0, "ETIMEDOUT：NPU 沒有回應的那一層，只有送出它的那一支知道");
}

// 要在沒有 NPU 的板子上跑。
void absent() { check(open("/dev/bitexact-npu", O_RDWR) == -1 && errno == ENOENT, "ENOENT：板子上沒有 NPU，就沒有這個檔案"); }

const struct {
    const char* name;
    void (*run)();
} kItems[] = {{"info", info},           {"layers", layers}, {"arguments", bad_arguments}, {"errors", npu_errors},       {"mapping", mapping},
              {"fresh", fresh},         {"two", two_programs}, {"random", random_arguments}, {"memory", memory},
              {"ownership", ownership}, {"timeout", timeout}, {"absent", absent}};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3 || !read_questions(argv[1])) {
        std::printf("FAIL  用法：uapi_test <題目檔> <名稱…>（或題目檔讀不進來）\n");
        return 1;
    }
    for (int i = 2; i < argc; ++i) {
        bool known = false;
        for (const auto& item : kItems)
            if (item.name == std::string(argv[i])) known = true, item.run();
        if (!known) check(false, std::string("沒有這一項：") + argv[i]);
    }
    return failures != 0;
}
