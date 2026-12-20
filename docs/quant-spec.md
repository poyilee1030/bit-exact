# 量化規格（Step 11 定案）

這份文件是 NPU 功能模型（`src/npu/`）與 NumPy 參考實作（`scripts/golden/`）共同的依據。
兩邊都照這份文件**各自**寫；有出入時，以這份文件與它引用的上游原始碼為準，不以任何一邊的實作為準。

## 1. 採用的公開規格

| 項目 | 採用 | 查證（2026-12-20） |
|---|---|---|
| 量化的定義（int8、零點、對稱與否） | TensorFlow Lite 的 8-bit quantization specification | <https://www.tensorflow.org/lite/performance/quantization_spec> |
| 再量化的整數運算（逐位元） | TensorFlow Lite **v2.16.1** 的參考實作，**雙次捨入**版本（沒有定義 `TFLITE_SINGLE_ROUNDING`，這是預設） | `tensorflow/lite/kernels/internal/common.cc` 的 `MultiplyByQuantizedMultiplier(int32_t, int32_t, int)` |
| 定點乘法與 2 的次方除法 | gemmlowp 的 `SaturatingRoundingDoublingHighMul`、`RoundingDivideByPOT`（TFLite 呼叫的就是這兩個） | `gemmlowp/fixedpoint/fixedpoint.h`（master） |
| 浮點比例 → 定點乘數 | TFLite v2.16.1 的 `QuantizeMultiplier(double, int32_t*, int*)` | `tensorflow/lite/kernels/internal/quantization_util.cc` |

為什麼選 TFLite：它是嵌入式 int8 推論的事實標準，Arm 的 CMSIS-NN 預設也是同一套雙次捨入（`CMSIS_NN_USE_SINGLE_ROUNDING` 沒開時），
之後選修主題要和 STM32 上的 CMSIS-NN 逐位元比對時，可以直接對得上。

## 2. 數值的意思

- 實數 `r` 與 int8 `q` 的關係：`r = scale × (q − zero_point)`。
- **活化值（輸入、輸出）**：int8，非對稱；`zero_point` ∈ [−128, 127]，整個張量一組（per-tensor）。
- **權重**：int8，**對稱**：`zero_point` = 0；卷積的權重每個輸出通道一個 `scale`（per-channel）。
  權重的值限制在 [−127, 127]（TFLite 規格的要求：去掉 −128，讓正負對稱）。
- **偏差（bias）**：int32，`zero_point` = 0，`scale` = 輸入的 scale × 權重的 scale（每個通道各一個）。
- **累加器**：int32。int8 × int8 的乘積累加成 int32，再加 bias。

本 repo 的取捨：只做 int8 活化值與 int8 權重；不做 int16、int4、浮點推論；權重一律對稱。

## 3. 再量化：int32 累加器 → int8

硬體不用浮點。浮點的比例 `M = 輸入 scale × 權重 scale ÷ 輸出 scale` 事先換成「定點乘數 `m`（int32）與位移 `s`（int）」，
推論時只做整數運算：

```text
out = clamp( MBQM(acc, m, s) + output_zero_point, act_min, act_max )
MBQM(x, m, s) = RDBPOT( SRDHM( x × 2^left, m ), right )      left = max(s, 0)，right = max(−s, 0)
```

### 3.1 SRDHM：Saturating Rounding Doubling High Multiply

```text
SRDHM(a, b):
  若 a == b == −2^31：回傳 2^31 − 1                       （唯一會溢位的情形，飽和）
  ab    = (int64) a × b
  nudge = ab ≥ 0 ? 2^30 : 1 − 2^30
  回傳 (int32) ((ab + nudge) ÷ 2^31)                      ÷ 是 C 的整數除法：向 0 截斷
```

意思是 `a × b ÷ 2^31` 四捨五入到整數。**剛好在 .5 時一律往 +∞**：
`SRDHM(3, 2^30)` = 1.5 → **2**，`SRDHM(−3, 2^30)` = −1.5 → **−1**，`SRDHM(−1, 2^30)` = −0.5 → **0**。

### 3.2 RDBPOT：Rounding Divide By Power Of Two

```text
RDBPOT(x, e):                                             e ∈ [0, 31]
  mask      = 2^e − 1
  remainder = x AND mask                                  二補數的位元 AND
  threshold = (mask >> 1) + (x < 0 ? 1 : 0)
  回傳 (x >> e) + (remainder > threshold ? 1 : 0)         >> 是算術右移（保留符號）
```

意思是 `x ÷ 2^e` 四捨五入。**剛好在 .5 時遠離 0**：
`RDBPOT(5, 1)` = 2.5 → **3**，`RDBPOT(−5, 1)` = −2.5 → **−3**。

兩個步驟各捨入一次（「雙次捨入」），而且兩次的 .5 規則不同。這是規格，不是 bug：
結果和「用無限精度算 `acc × M` 再四捨五入一次」可能差 1。

### 3.3 左移（s > 0）

TFLite 的 `x × (1 << left)` 在結果超出 int32 時是 C++ 的未定義行為（TFLite 假設不會發生）。
**本 repo 的定義**：先用 64 位元算 `x × 2^left`，超出 int32 時夾到 [−2^31, 2^31 − 1]，再交給 SRDHM。
沒有溢位時和 TFLite 相同；溢位時 TFLite 沒有定義，兩邊（C++ 與 NumPy）都照這條。
`s` 的範圍是 [−31, 30]；超出範圍、`act_min` > `act_max`、或範圍超出 [−128, 127] 都是錯誤（C++ 丟 `std::invalid_argument`，NumPy 丟 `ValueError`）。

### 3.4 加零點與飽和

`MBQM` 的結果（int32）加上 `output_zero_point`（用 64 位元加，不會溢位），夾到 [`act_min`, `act_max`]；
沒有活化函式時是 [−128, 127]，ReLU 時是 [`output_zero_point`, 127]（Step 13）。

## 4. 浮點比例 → 定點乘數（QuantizeMultiplier）

```text
QuantizeMultiplier(M)：                                   M 是有限的 double，M ≥ 0（否則是錯誤）
  若 M == 0：m = 0，s = 0
  (q, s) = frexp(M)                                       M = q × 2^s，q ∈ [0.5, 1)
  q_fixed = round(q × 2^31)                               round：.5 遠離 0（C 的 std::round）
  若 q_fixed == 2^31：q_fixed = 2^30，s = s + 1
  若 s < −31：m = 0，s = 0                                 太小：當成 0
  若 s > 30：m = 2^31 − 1，s = 30                          太大：夾住（M ≥ 2^30）
  m = q_fixed
```

「太大」那一行是本 repo 補的：TFLite 的雙次捨入版本沒有它（單次捨入版本有同樣的一行），M ≥ 2^30 時位移會超過 MBQM 能處理的 30。
實際的模型裡 M 遠小於 1，碰不到。

注意：Python 內建的 `round()` 是**銀行家捨入**（.5 往偶數），和 `std::round` 不同；NumPy 參考實作要自己寫 .5 遠離 0。
`q × 2^31` 只是調整指數，沒有誤差，所以「剛好 .5」的判斷是精確的。

## 5. 張量

- 形狀 `[N, H, W, C]`；記憶體排列支援 NHWC（TFLite 預設，本 repo 的主要排列）與 NCHW。
- 元素的位移：NHWC = `((n × H + h) × W + w) × C + c`；NCHW = `((n × C + c) × H + h) × W + w`。

## 6. 測試向量

`scripts/gen_quant_vectors.py` 用 NumPy 參考實作產生，固定亂數種子，結果入庫：

| 檔案 | 內容 | 大小 |
|---|---|---|
| `test/vectors/requant.bin` | 100000 組 (acc, m, s, output_zero_point) 與 MBQM、最後的 int8 | 1500016 位元組 |
| `test/vectors/qmult.bin` | 10000 個浮點比例與它的 (m, s) | 160016 位元組 |
| `test/vectors/conv.bin` | 1000 組卷積：形狀、參數、輸入、濾波器、累加器、輸出（Step 12，`scripts/gen_conv_vectors.py`） | 428205 位元組 |
| `test/vectors/dwconv.bin` | 1000 組 depthwise 卷積，同上 | 610643 位元組 |

格式見 `scripts/gen_quant_vectors.py` 開頭。回歸會重新產生一次，和入庫的檔案逐位元組比較。

## 7. 卷積與 depthwise 卷積（Step 12）

依據：TFLite v2.16.1 的 `reference_integer_ops::ConvPerChannel`、`DepthwiseConvPerChannel`（`tensorflow/lite/kernels/internal/reference/integer_ops/`）
與 `tensorflow/lite/kernels/padding.h`。本 repo 不做 dilation（= 1）、不做 group convolution（depthwise 以外）。

### 7.1 形狀

| 張量 | 形狀 | 型別 |
|---|---|---|
| 輸入 | `[N, H, W, C_in]`（NHWC） | int8 |
| 卷積的濾波器 | `[C_out, FH, FW, C_in]`（OHWI） | int8，對稱 |
| depthwise 的濾波器 | `[1, FH, FW, C_in × M]`（M = depth multiplier） | int8，對稱 |
| bias | `C_out` 個（可以沒有） | int32 |
| 輸出 | `[N, OH, OW, C_out]` | int8 |

每個輸出通道各有一組 (m, s)（per-channel）。depthwise 的輸出通道 `oc = ic × M + j`（j ∈ [0, M)）只看輸入通道 `ic`。

### 7.2 輸出大小與 padding

```text
VALID：OH = (H + stride − FH) ÷ stride（整數除法），pad = 0；H < FH 時沒有輸出，是錯誤
SAME： OH = (H + stride − 1) ÷ stride
       total = max((OH − 1) × stride + FH − H, 0)
       pad_top = total ÷ 2（向下），多出來的那一格放在底下
```

寬度同理。輸出座標 (oy, ox) 的感受野左上角是 `(oy × stride − pad_top, ox × stride − pad_left)`。

### 7.3 累加

```text
acc[n, oy, ox, oc] = Σ  w[oc, fy, fx, ic] × (x[n, iy, ix, ic] − input_zero_point)  +  bias[oc]
                   fy, fx, ic，且 (iy, ix) 在輸入裡
```

**padding 的位置不加任何東西**。等價的說法：padding 填的是輸入的 zero point（實數的 0），它減掉 zero point 之後是 0。
填 0 是錯的：量化後的 0 代表的實數是 `scale × (0 − zero_point)`，zero point 不是 0 時就不是實數的 0。

### 7.4 累加器不會溢位的條件

每一項 `|w × (x − zp)|` ≤ 127 × 255 = 32385（w ∈ [−127, 127]，x − zp ∈ [−255, 255]）。
一個輸出加總 K = FH × FW × C_in 項（depthwise 是 FH × FW 項），所以

```text
K × 32385 + |bias| ≤ 2^31 − 1   就不會溢位
bias = 0 時 K ≤ 66311；|bias| ≤ 2^30 時 K ≤ 33155
```

TFLite 用 int32 累加、不檢查（註解說「模型都沒超過 2^16」）。本 repo 的功能模型用 int64 累加，最後的值超出 int32 時是錯誤
（C++ 丟 `std::overflow_error`，NumPy 丟 `OverflowError`），不讓溢位悄悄發生。

### 7.5 再量化

`out[n, oy, ox, oc] = requantize(acc, m[oc], s[oc], output_zero_point, act_min, act_max)`（第 3 節）。

## 8. 池化、ReLU、全連接（Step 13）

依據：TFLite v2.16.1 的 `reference_integer_ops/pooling.h`（`AveragePool`、`MaxPool`）與 `fully_connected.h`（`FullyConnectedPerChannel`）。

### 8.1 池化

輸入輸出的 scale 與 zero point **相同**（TFLite 的要求），所以池化直接在 int8 的 q 上做，不做再量化。
輸出大小與 padding 照第 7.2 節；**padding 的位置不算在窗口裡**（不是填任何值）。

```text
max_pool：out = clamp( max{ q[窗口裡、圖裡的點] }, act_min, act_max )
avg_pool：sum = Σ q[窗口裡、圖裡的點]（int32，原始的 q，不減 zero point）
          count = 圖裡的點數（邊緣的窗口 count 比較小）
          avg = sum > 0 ? (sum + count ÷ 2) ÷ count : (sum − count ÷ 2) ÷ count     ÷ 是向 0 截斷的整數除法
          out = clamp(avg, act_min, act_max)
```

avg_pool 的捨入是 .5 遠離 0（例：sum = 2、count = 4 → 1；sum = −2 → −1）。
注意捨入發生在 **q** 上，不是在實數上：zero point 不是 0 時，「先減 zero point 再平均再加回來」可能差 1，規格是前者以外的這一種。
窗口裡沒有任何圖裡的點（count = 0）是錯誤。

### 8.2 ReLU

輸入輸出的 scale 與 zero point 相同時，實數的 max(r, 0) 就是 q 的 `max(q, zero_point)`，再夾到 [−128, 127]。
卷積、全連接後面的 ReLU 通常**合併**進那一層的 `act_min = output_zero_point`（第 3.4 節），結果相同。

### 8.3 全連接

輸入 `[N, H, W, C]` 照 NHWC 的順序攤平成每筆 K = H × W × C 個值；權重 `[C_out, K]`（對稱、per-channel）；bias C_out 個。

```text
acc[n, oc] = Σ_k w[oc, k] × (x[n, k] − input_zero_point) + bias[oc]
out[n, oc] = requantize(acc, m[oc], s[oc], output_zero_point, act_min, act_max)
```

輸出形狀 `[N, 1, 1, C_out]`。累加器的上限同第 7.4 節（K 項）。
