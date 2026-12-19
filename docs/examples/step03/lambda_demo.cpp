// docs/examples/step03/lambda_demo.cpp — 從函式指標到 lambda：同一件事的三種寫法。
#include <algorithm>
#include <array>
#include <cstdio>

// 1. 經典 C++：一個普通函式，用函式指標傳進去。
bool is_odd(int x) { return x % 2 != 0; }

// 2. C++98 的 functor：一個多載了 operator() 的類別，可以帶狀態（這裡是門檻 limit）。
struct GreaterThan {
    int limit;
    bool operator()(int x) const { return x > limit; }
};

int main() {
    std::array<int, 6> v = {3, 8, 1, 9, 4, 7};
    int limit = 5;

    long a = std::count_if(v.begin(), v.end(), is_odd);             // 函式指標
    long b = std::count_if(v.begin(), v.end(), GreaterThan{limit});  // functor
    // 3. C++11 的 lambda：就地寫一個 functor。[limit] 是「把外面的 limit 複製進來」。
    long c = std::count_if(v.begin(), v.end(), [limit](int x) { return x > limit; });

    std::printf("odd=%ld  >%d (functor)=%ld  >%d (lambda)=%ld\n", a, limit, b, limit, c);
    return 0;
}
