// linux/tests/stress.cpp — 很多程式同時用 NPU，中途殺掉其中幾支（Step 53）。一般程式，在客體裡跑。
//
// 用法：stress <題目檔> <長的一層> <種子> <名稱=次數…>
//   share=N      N 支程式同時把整個題目檔各做一遍：每一層都對；沒有誰排得特別久
//   kill=N       隨機的時刻殺掉正在用的程式，N 次：別人的答案不受影響，還回去的緩衝區沒有人再寫
//   hang=N       要配 x-test-hang：N 支程式同時跑，只有一層收到逾時
//   killhang=1   要配 x-test-hang=1：NPU 卡住的時候殺掉送出的那一支，不必等到逾時
// 種子印在輸出裡，同一個種子殺的是同樣的時刻（實際停在哪一行還是看當時的排程）。每一項印 PASS 或 FAIL；有一項沒過，結束碼 1。
#include <signal.h>
#include <sys/wait.h>

#include <atomic>
#include <chrono>
#include <new>
#include <random>

#include "npu_client.h"

namespace {

std::vector<Question> questions, slow;
std::mt19937 gen;
uint32_t rnd(uint32_t n) { return static_cast<uint32_t>(gen()) % n; }

// 所有程式共用的計數。
struct Shared {
    std::atomic<uint32_t> finished{0}, wrong{0}, timeouts{0}, ready{0}, extra{0};
    std::atomic<uint32_t> waited[40]{};  // waited[k]：有幾層等的時候，別人剛好做完 k 層；最後一格是 39 以上
    std::atomic<bool> stop{false};
};
Shared* shared;

template <typename F>
pid_t spawn(F work) {
    const pid_t child = fork();
    if (child == 0) {
        work();
        _exit(0);
    }
    if (child < 0) std::printf("FAIL  fork: %s\n", std::strerror(errno)), std::exit(1);
    return child;
}

void reset_counters() { new (shared) Shared; }

// 等到有 n 支說準備好了。有人開不了裝置就永遠湊不齊，所以最多等 20 秒，等不到就整個結束。
void wait_ready(uint32_t n) {
    for (int i = 0; shared->ready < n; ++i) {
        usleep(50);
        if (i > 400000) std::printf("FAIL  只有 %u 支程式準備好（要 %u 支）\n", shared->ready.load(), n), std::fflush(stdout), _exit(1);
    }
}

void share(uint32_t programs) {
    reset_counters();
    std::vector<pid_t> children;
    for (uint32_t p = 0; p < programs; ++p)
        children.push_back(spawn([p, programs] {
            Device d;
            ++shared->ready;
            wait_ready(programs);  // 等大家都到齊才開始
            for (size_t i = 0; i < questions.size(); ++i) {
                const Question& q = questions[(i + p * 131) % questions.size()];
                bitexact_npu_run run = put(d, q);
                const uint32_t before = shared->finished;
                const bool ok = submit(d.fd, &run) == 0 && right(d, run, q);
                const uint32_t passed = shared->finished++ - before;  // 我等的時候，別人做完了幾層
                shared->wrong += !ok;
                ++shared->waited[std::min<uint32_t>(passed, 39)];
                if (passed > programs) shared->extra += passed - programs;
            }
        }));
    bool ok = true;
    for (const pid_t c : children) {
        int status = -1;
        ok = waitpid(c, &status, 0) == c && status == 0 && ok;
    }
    const auto total = static_cast<uint32_t>(questions.size()) * programs;
    std::printf("share: %u programs, %u layers, %u wrong\n", programs, shared->finished.load(), shared->wrong.load());
    std::printf("waits: ");
    for (uint32_t k = 0; k < 40; ++k)
        if (shared->waited[k] != 0) std::printf(" %u:%u", k, shared->waited[k].load());
    std::printf("\n");
    check(ok && shared->finished == total && shared->wrong == 0, std::to_string(programs) + " 支程式同時用：每一層都對");
    // 先來先做：我排進去的時候，前面就是其他每一支各一層。計數和送出不是同一刻，偶爾會多幾層，所以容許平均每 20 層多 1 層。
    // 加總的是「多等了幾層」：常常多等一點，和偶爾等很久，都看得出來。
    check(shared->extra * 20 <= total, "先來先做：等的時候，別人只做了各一層（合計多等了 " + std::to_string(shared->extra) + " 層）");
}

void kill_users(uint32_t rounds) {
    reset_counters();
    pid_t bystanders[2];
    for (pid_t& b : bystanders)
        b = spawn([] {
            Device d;
            while (!shared->stop)
                for (const Question& q : questions) {
                    if (shared->stop) break;
                    shared->wrong += !solve(d, q);
                    ++shared->finished;
                }
        });
    uint32_t dirty = 0, broken = 0;
    for (uint32_t r = 0; r < rounds; ++r) {
        shared->ready = 0;
        pid_t victims[2];
        for (pid_t& v : victims)
            v = spawn([] {
                Device d;
                ++shared->ready;
                for (;;) solve(d, slow[0]);  // 一層約 0.4 毫秒：殺到一半的機會很大
            });
        wait_ready(2);
        usleep(rnd(500));
        for (const pid_t v : victims) kill(v, SIGKILL);
        for (const pid_t v : victims) waitpid(v, nullptr, 0);
        // 剛還回去的緩衝區很可能又配到這裡：如果 NPU 還在替死掉的那一支做事，就會寫進來。
        Device d;
        const auto clean = [&d] { return std::all_of(d.buf, d.buf + kSize, [](uint8_t x) { return x == 0; }); };
        bool zero = clean();
        usleep(600);
        zero = clean() && zero;
        dirty += !zero;
        broken += !solve(d, questions[rnd(static_cast<uint32_t>(questions.size()))]);
    }
    shared->stop = true;
    bool ok = true;
    for (const pid_t b : bystanders) {
        int status = -1;
        ok = waitpid(b, &status, 0) == b && status == 0 && ok;
    }
    std::printf("kill: %u programs killed; meanwhile the others did %u layers, %u wrong\n", 2 * rounds, shared->finished.load(), shared->wrong.load());
    check(ok && shared->finished > rounds && shared->wrong == 0, "殺掉別人的時候，自己的答案不受影響");
    check(dirty == 0, "還回去的緩衝區沒有人再寫（" + std::to_string(dirty) + " 次有人寫）");
    check(broken == 0, "殺掉之後送出的第一層就對（" + std::to_string(broken) + " 次不對）");
}

void hang(uint32_t programs) {
    reset_counters();
    std::vector<pid_t> children;
    for (uint32_t p = 0; p < programs; ++p)
        children.push_back(spawn([] {
            Device d;
            for (int i = 0; i < 200; ++i) {
                const Question& q = questions[static_cast<size_t>(i) % questions.size()];
                bitexact_npu_run run = put(d, q);
                const int e = submit(d.fd, &run);
                if (e == ETIMEDOUT) ++shared->timeouts;
                else shared->wrong += !(e == 0 && right(d, run, q));
                ++shared->finished;
            }
        }));
    for (const pid_t c : children) waitpid(c, nullptr, 0);
    std::printf("hang: %u layers, %u timed out, %u wrong\n", shared->finished.load(), shared->timeouts.load(), shared->wrong.load());
    check(shared->finished == 200 * programs && shared->timeouts == 1 && shared->wrong == 0, "NPU 卡住一次：只有那一層逾時，其他程式照常");
}

void kill_hung(uint32_t) {
    reset_counters();
    const pid_t victim = spawn([] {
        Device d;
        bitexact_npu_run run = put(d, questions[0]);
        ++shared->ready;
        submit(d.fd, &run);
    });
    wait_ready(1);
    usleep(200000);  // 說完準備好，到真的啟動，只差一個系統呼叫
    const auto start = std::chrono::steady_clock::now();
    kill(victim, SIGKILL);
    int status = 0;
    waitpid(victim, &status, 0);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    std::printf("killhang: gone after %lld ms\n", static_cast<long long>(ms));
    check(WIFSIGNALED(status) && ms < 1000, "NPU 卡住時殺掉送出的程式：馬上結束，不必等到逾時");
    Device d;
    check(solve(d, questions[0]), "之後的第一層就對");
}

const struct {
    const char* name;
    void (*run)(uint32_t);
} kItems[] = {{"share", share}, {"kill", kill_users}, {"hang", hang}, {"killhang", kill_hung}};

}  // namespace

int main(int argc, char** argv) {
    if (argc > 4) questions = read_questions(argv[1]), slow = read_questions(argv[2]);
    if (questions.empty() || slow.empty()) {
        std::printf("FAIL  用法：stress <題目檔> <長的一層> <種子> <名稱=次數…>（或題目檔讀不進來）\n");
        return 1;
    }
    std::printf("seed %s\n", argv[3]);
    gen.seed(static_cast<uint32_t>(std::strtoul(argv[3], nullptr, 10)));
    void* p = mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return 1;
    shared = static_cast<Shared*>(p);
    for (int i = 4; i < argc; ++i) {
        const std::string a = argv[i];
        bool known = false;
        for (const auto& item : kItems)
            if (a.starts_with(std::string(item.name) + "=")) {
                known = true;
                item.run(static_cast<uint32_t>(std::strtoul(a.c_str() + a.find('=') + 1, nullptr, 10)));
            }
        if (!known) check(false, "沒有這一項：" + a);
    }
    return failures != 0;
}
