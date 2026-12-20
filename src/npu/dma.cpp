#include "bitexact/npu/dma.h"

namespace bitexact::npu {

uint64_t Dma::move(DmaKind kind, uint64_t n) {
    const uint64_t beats = (n + 7) / 8;  // 每週期 8 位元組
    ++stats_.transfers;
    stats_.beats += beats;
    stats_.bytes[static_cast<int>(kind)] += n;
    return 16 + beats;  // 規格第 9 節：dma(n) = 16 + ceil(n / 8)
}

}  // namespace bitexact::npu
