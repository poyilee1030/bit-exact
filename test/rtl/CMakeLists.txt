# RTL 的單元測試：自己一支執行檔，ctest 裡標成 rtl（回歸的 unit-* 不含它，rtl-unit 只跑它）。
find_package(GTest 1.11 REQUIRED)
include(GoogleTest)

add_executable(bitexact_rtl_tests
    test_addr_gen.cpp
    test_buffers.cpp
    test_dma_window.cpp
    test_gemm.cpp
    test_layer_compute.cpp
    test_mac_array.cpp
    test_npu_core.cpp
    test_npu_random.cpp
    test_avg_div.cpp
    test_ppu.cpp
    test_requant.cpp
    test_sat_clamp.cpp
    test_skew_delay.cpp
    test_sva.cpp)
target_link_libraries(bitexact_rtl_tests PRIVATE bitexact_rtl bitexact_core GTest::gtest_main)
target_compile_definitions(bitexact_rtl_tests PRIVATE BITEXACT_VECTOR_DIR="${CMAKE_SOURCE_DIR}/test/vectors"
                                                      BITEXACT_MODEL_DIR="${CMAKE_SOURCE_DIR}/models")
gtest_discover_tests(bitexact_rtl_tests PROPERTIES LABELS rtl)

# NPU 裝置的測試（test/test_npu_device.cpp）再編一次，裡面換成 RTL（Step 26）：同一份規格，同一份測試。
add_executable(bitexact_rtl_device_tests ../test_npu_device.cpp test_rtl_engine.cpp)
target_link_libraries(bitexact_rtl_device_tests PRIVATE bitexact_rtl_engine bitexact_core GTest::gtest_main)
target_compile_definitions(bitexact_rtl_device_tests PRIVATE BITEXACT_TEST_RTL_DEVICE BITEXACT_MODEL_DIR="${CMAKE_SOURCE_DIR}/models")
gtest_discover_tests(bitexact_rtl_device_tests TEST_PREFIX "Rtl." PROPERTIES LABELS rtl)
