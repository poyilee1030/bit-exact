// test/tlm/main.cpp — SystemC 測試的入口。
//
// 一個行程裡，模擬開始之後就不能再建立模組，所以每個測試要有自己的行程。ctest 本來就一次只跑一個；
// 直接執行整支時，這裡替每個測試 fork 一個子行程。
#include <gtest/gtest.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <string>
#include <systemc>
#include <vector>

extern "C" const char* __asan_default_options() { return "detect_stack_use_after_return=0:detect_leaks=0"; }  // D84

int sc_main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    std::vector<std::string> names;
    const auto* u = ::testing::UnitTest::GetInstance();
    const std::string filter = GTEST_FLAG_GET(filter);
    if (GTEST_FLAG_GET(list_tests) || filter != "*") return RUN_ALL_TESTS();
    for (int s = 0; s < u->total_test_suite_count(); ++s)
        for (int t = 0; t < u->GetTestSuite(s)->total_test_count(); ++t)
            names.push_back(std::string(u->GetTestSuite(s)->name()) + "." + u->GetTestSuite(s)->GetTestInfo(t)->name());
    size_t failed = 0;
    for (const std::string& name : names) {
        std::fflush(nullptr);
        const pid_t pid = fork();
        if (pid == 0) {
            GTEST_FLAG_SET(filter, name);
            const int rc = RUN_ALL_TESTS();
            std::fflush(nullptr);
            _exit(rc);
        }
        int status = 0;
        if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            ++failed;
            std::printf("沒過：%s\n", name.c_str());
        }
    }
    std::printf("%zu 個測試，%zu 個沒過\n", names.size(), failed);
    return failed == 0 ? 0 : 1;
}
