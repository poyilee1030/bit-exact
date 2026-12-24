// 一個輸出元素是怎麼算出來的（Step 19）：給 bitexact npu-run --explain 與失敗時的自動定位。
//
// 照 docs/quant-spec.md 的定義從這一層的輸入重新算一次，每一步印一行：卷積與全連接的每一項乘積與
// 累加、bias、再量化（× m、>> s）、加輸出的 zero point、夾住；池化列出窗內的值；ReLU 印 zero point。
// 旁邊附上模型實際算出的累加器與輸出，兩者不同時就是模型（例如架構模型）在這一步之前出了錯。
#pragma once

#include <string>

#include "bitexact/npu/model.h"

namespace bitexact::npu {

// 座標 (y, x, c) 不在輸出形狀裡時丟 std::out_of_range。跑模型之前就能先查（--wave 不會白錄一次、蓋掉舊的檔案）。
void check_element(const Shape& output, int y, int x, int c);

// input：這一層的輸入（N = 1）；got：模型算出的這一層。座標超出輸出時丟 std::out_of_range。
std::string explain_element(const Layer& layer, int index, const Tensor<int8_t>& input, const LayerOutput& got, int y,
                            int x, int c);

}  // namespace bitexact::npu
