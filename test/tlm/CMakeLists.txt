# SystemC／TLM 的單元測試（Phase 10）：自己一支執行檔，ctest 裡標成 tlm（回歸的 tlm-unit）。
find_package(GTest 1.11 REQUIRED)
include(GoogleTest)

add_executable(bitexact_tlm_tests main.cpp test_arbiter.cpp test_bus_tlm.cpp test_delay_line.cpp test_npu_tlm.cpp test_timer.cpp)

target_link_libraries(bitexact_tlm_tests PRIVATE bitexact_tlm GTest::gtest)
target_compile_definitions(bitexact_tlm_tests PRIVATE BITEXACT_MODEL_DIR="${CMAKE_SOURCE_DIR}/models")
if(BITEXACT_RTL)
    target_link_libraries(bitexact_tlm_tests PRIVATE bitexact_rtl)
    target_compile_definitions(bitexact_tlm_tests PRIVATE BITEXACT_HAVE_RTL)
endif()
gtest_discover_tests(bitexact_tlm_tests PROPERTIES LABELS tlm)
