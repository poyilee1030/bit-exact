# RTL 的單元測試：自己一支執行檔，ctest 裡標成 rtl（回歸的 unit-* 不含它，rtl-unit 只跑它）。
find_package(GTest 1.11 REQUIRED)
include(GoogleTest)

add_executable(bitexact_rtl_tests
    test_sat_clamp.cpp
    test_skew_delay.cpp)
target_link_libraries(bitexact_rtl_tests PRIVATE bitexact_rtl GTest::gtest_main)
gtest_discover_tests(bitexact_rtl_tests PROPERTIES LABELS rtl)
