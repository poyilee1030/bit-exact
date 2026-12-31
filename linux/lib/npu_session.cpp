#include "npu_session.h"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <system_error>
#include <utility>

#include "bitexact/npu/regs.h"
#include "bitexact_npu.h"

namespace bitexact::npu {

namespace {

const char* reason(uint32_t code) {
    switch (code) {
        case NPU_ERR_BUSY: return "NPU 還在忙的時候又被啟動（驅動的錯）";
        case NPU_ERR_LAYER_TYPE: return "層的種類不認得";
        case NPU_ERR_LAYER_SIZE: return "層紀錄的長度和內容對不上";
        case NPU_ERR_SHAPE: return "形狀或參數不合規格";
        case NPU_ERR_ADDR: return "超出緩衝區，或層紀錄沒有對齊 4 個位元組";
        case NPU_ERR_OVERFLOW: return "累加器溢位";
        case NPU_ERR_TOO_LARGE: return "這一層太大";
        default: return "不認得的錯誤碼";
    }
}

[[noreturn]] void fail(const std::string& what) { throw std::system_error(errno, std::generic_category(), what); }

}  // namespace

NpuLayerError::NpuLayerError(uint32_t code)
    : std::runtime_error("NPU 錯誤碼 " + std::to_string(code) + "：" + reason(code)), code_(code) {}

NpuSession::NpuSession(const std::string& path) : fd_(open(path.c_str(), O_RDWR | O_CLOEXEC)) {
    if (fd_ < 0) fail(path);
    // 建構子丟例外時，解構子不會跑：已經拿到的要自己還。
    try {
        bitexact_npu_info info{};
        if (ioctl(fd_, BITEXACT_NPU_IOC_INFO, &info) != 0) fail(path + "：INFO");
        void* p = mmap(nullptr, info.buffer_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
        if (p == MAP_FAILED) fail(path + "：mmap");
        buffer_ = {static_cast<uint8_t*>(p), info.buffer_size};
        npu_version_ = info.npu_version;
    } catch (...) {
        close(fd_);
        throw;
    }
}

NpuSession::~NpuSession() {
    if (!buffer_.empty()) munmap(buffer_.data(), buffer_.size());
    if (fd_ >= 0) close(fd_);
}

NpuSession::NpuSession(NpuSession&& other) noexcept
    : fd_(std::exchange(other.fd_, -1)), buffer_(std::exchange(other.buffer_, {})), npu_version_(other.npu_version_) {}

NpuSession& NpuSession::operator=(NpuSession&& other) noexcept {
    std::swap(fd_, other.fd_);  // 原本的那一份跟著 other 一起還
    std::swap(buffer_, other.buffer_);
    std::swap(npu_version_, other.npu_version_);
    return *this;
}

NpuResult NpuSession::run(const NpuJob& job) {
    bitexact_npu_run r{};
    r.layer = job.layer;
    r.input = job.input;
    r.output = job.output;
    r.in_h = static_cast<uint32_t>(job.in.h);
    r.in_w = static_cast<uint32_t>(job.in.w);
    r.in_c = static_cast<uint32_t>(job.in.c);
    r.in_zero_point = job.in_zero_point;
    if (ioctl(fd_, BITEXACT_NPU_IOC_RUN, &r) != 0) fail("送出一層");
    if (r.error != NPU_ERR_NONE) throw NpuLayerError(r.error);
    return {{1, static_cast<int>(r.out_h), static_cast<int>(r.out_w), static_cast<int>(r.out_c)}, r.cycles};
}

}  // namespace bitexact::npu
