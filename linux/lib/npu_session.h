// linux/lib/npu_session.h — 把 /dev/bitexact-npu 包成一個 C++ 物件（Step 52）。約定在 docs/npu-uapi.md。
//
// 開檔、對應、歸還都跟著物件的生命期走；出錯丟例外。它不認識 CNN，只認識「一層」。
//   NpuSession npu;
//   std::ranges::copy(record, npu.buffer().begin());
//   auto r = npu.run({.layer = 0, .input = 256, .output = 4096, .in = {1, 8, 8, 1}, .in_zero_point = -128});
#pragma once

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

#include "bitexact/npu/tensor.h"  // Shape

namespace bitexact::npu {

// NPU 收下了、但是說不行（docs/npu-spec.md 7.3）。送不進去的是 std::system_error，看 code()。
class NpuLayerError : public std::runtime_error {
  public:
    explicit NpuLayerError(uint32_t code);
    uint32_t code() const { return code_; }

  private:
    uint32_t code_;
};

// 一層。三個位置都是「從緩衝區開頭算起第幾個位元組」。
struct NpuJob {
    uint32_t layer = 0, input = 0, output = 0;
    Shape in;  // n 一定是 1
    int32_t in_zero_point = 0;
};

struct NpuResult {
    Shape out;
    uint32_t cycles = 0;
};

class NpuSession {
  public:
    explicit NpuSession(const std::string& path = "/dev/bitexact-npu");
    ~NpuSession();
    // 一個物件擁有一塊緩衝區：可以搬走，不能複製。
    NpuSession(NpuSession&& other) noexcept;
    NpuSession& operator=(NpuSession&& other) noexcept;
    NpuSession(const NpuSession&) = delete;
    NpuSession& operator=(const NpuSession&) = delete;

    // 和 NPU 共用的記憶體，剛開始全部是 0。物件還在的時候才能用。
    std::span<uint8_t> buffer() const { return buffer_; }
    uint32_t npu_version() const { return npu_version_; }

    // 做一層，睡到做完。
    NpuResult run(const NpuJob& job);

  private:
    int fd_ = -1;
    std::span<uint8_t> buffer_;
    uint32_t npu_version_ = 0;
};

}  // namespace bitexact::npu
