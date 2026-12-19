# GoogleTest 用 apt 的 libgtest-dev（決策 D2，docs/planning-review.md）。
find_package(GTest 1.11 REQUIRED)
include(GoogleTest)

add_executable(bitexact_tests
    test_decode.cpp
    test_smoke.cpp)
# 測試讀的資料檔（scripts/ 產生的向量表）放在 test/vectors/。
target_compile_definitions(bitexact_tests PRIVATE BITEXACT_VECTOR_DIR="${CMAKE_CURRENT_SOURCE_DIR}/vectors")
target_link_libraries(bitexact_tests PRIVATE bitexact_core GTest::gtest_main)
# 每個 TEST 在 ctest 裡是一項，失敗時 ctest 直接列出名字。
gtest_discover_tests(bitexact_tests)
