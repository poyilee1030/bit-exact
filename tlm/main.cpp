// tlm/main.cpp — bitexact-tlm：SystemC／TLM 平台的執行檔（Phase 10）。
//
// SystemC 的函式庫自己有 main()，它準備好排程器之後呼叫 sc_main()。
#include <systemc>

#include <cstdio>
#include <cstring>

#include "demo.h"

// SC_THREAD 有自己的堆疊，AddressSanitizer 會誤判（決策 D84）：預設關掉那兩個檢查。沒有開 sanitizer 時沒有作用。
extern "C" const char* __asan_default_options() { return "detect_stack_use_after_return=0:detect_leaks=0"; }

int sc_main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "demo") == 0) return bitexact::tlm::run_demo();
    std::fprintf(stderr, "用法：bitexact-tlm demo    延遲線與計時器：每一個 delta cycle、每一個事件\n");
    return 2;
}
