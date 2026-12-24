# SystemC／TLM 平台（Phase 10）。SystemC 用 apt 的 libsystemc-dev（2.3.4，決策 D84）。
# 沒有裝就只略過這一塊（上層的 CMakeLists.txt 決定），原本的模擬器照樣建得出來。
add_library(systemc_apt INTERFACE)
target_include_directories(systemc_apt SYSTEM INTERFACE ${SYSTEMC_INCLUDE_DIR})
target_link_libraries(systemc_apt INTERFACE ${SYSTEMC_LIBRARY})
# 函式庫用 C++17 編，本 repo 用 C++20：標頭會檢查兩邊的版本，連結時對不上。告訴標頭「當成 C++17」。
# SC_INCLUDE_DYNAMIC_PROCESSES：sc_spawn（延遲線每一格一個程序）。
target_compile_definitions(systemc_apt INTERFACE SC_CPLUSPLUS=201703L SC_INCLUDE_DYNAMIC_PROCESSES)

# 平台本身是一個函式庫：執行檔與單元測試用同一份。
add_library(bitexact_tlm STATIC arbiter_tlm.cpp bus_port.cpp bus_tlm.cpp clint_tlm.cpp cpu_tlm.cpp device_tlm.cpp npu_tlm.cpp platform.cpp
            target_access.cpp)
target_include_directories(bitexact_tlm PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitexact_tlm PUBLIC systemc_apt bitexact_core)

add_executable(bitexact-tlm main.cpp demo.cpp)
target_link_libraries(bitexact-tlm PRIVATE bitexact_tlm)
if(BITEXACT_RTL)  # --npu-model=rtl
    target_link_libraries(bitexact-tlm PRIVATE bitexact_rtl_engine)
    target_compile_definitions(bitexact-tlm PRIVATE BITEXACT_HAVE_RTL)
endif()
set_target_properties(bitexact-tlm PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
