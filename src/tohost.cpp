#include "bitexact/tohost.h"

namespace bitexact {

MemResult ToHost::read(uint32_t offset, unsigned size, uint32_t& value) {
    if (size != 4 || offset % 4 != 0) return MemResult::AccessFault;
    value = (offset == 0) ? value_ : high_;
    return MemResult::Ok;
}

MemResult ToHost::write(uint32_t offset, unsigned size, uint32_t value) {
    // 協定只用對齊的 32 位元寫入；其他大小不猜意思，回報存取錯誤。
    if (size != 4 || offset % 4 != 0) return MemResult::AccessFault;
    if (offset == 4) {
        high_ = value;  // 高 32 位元只存起來，不觸發任何事
        return MemResult::Ok;
    }
    if (state_ != State::Running) return MemResult::Ok;  // 第一次的結果為準
    value_ = value;
    if (value == 0) return MemResult::Ok;
    if ((value & 1) == 0) {
        state_ = State::Unsupported;  // Spike 會當成系統呼叫；這裡不支援
    } else {
        state_ = (value == 1) ? State::Passed : State::Failed;
    }
    return MemResult::Ok;
}

}  // namespace bitexact
