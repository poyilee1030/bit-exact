# 模型檔格式（Step 13）

NPU 功能模型讀的是本 repo 自己定義的簡單二進位格式，由 `scripts/export_model.py` 產生；
不讀 TFLite、ONNX 這些現成格式（格式解析不是這個專案的重點）。數值的意思照 `docs/quant-spec.md`。

所有整數都是**小端序**；`f32` 是 IEEE 754 單精度。

## 模型檔（`models/tiny_cnn.bin`）

```text
標頭
  4 位元組  魔術字 "BXNN"
  u32       版本 = 1
  u32       層數 L（1–64）
  i32 × 3   輸入形狀 H、W、C（每一維 1–1024）
  f32       輸入 scale（> 0）
  i32       輸入 zero point（−128–127）
L 個層，每層
  u32       種類（下表）
  u32       內容的位元組數 B
  B 位元組  內容（依種類）
```

每一層的輸入 zero point = 上一層的輸出 zero point（第一層是模型輸入的 zero point）。
池化與 ReLU 的輸出 scale、zero point 和輸入相同（`docs/quant-spec.md` 第 8 節）。

| 種類 | 名字 | 內容 |
|---|---|---|
| 1 | conv2d | i32 × 10：FH FW C_in C_out stride_h stride_w padding act_min act_max out_zp；f32 out_scale；C_out 組 (i32 m, i32 s, i32 bias)；權重 int8 × C_out·FH·FW·C_in（OHWI） |
| 2 | depthwise_conv2d | i32 × 10：FH FW C_in M stride_h stride_w padding act_min act_max out_zp；f32 out_scale；C_in·M 組 (m, s, bias)；權重 int8 × FH·FW·C_in·M |
| 3 | max_pool | i32 × 7：FH FW stride_h stride_w padding act_min act_max |
| 4 | avg_pool | 同 max_pool |
| 5 | relu | 沒有內容（B = 0）；夾在目前的 zero point |
| 6 | fully_connected | i32 × 5：K C_out act_min act_max out_zp；f32 out_scale；C_out 組 (m, s, bias)；權重 int8 × C_out·K |

`padding`：0 = VALID、1 = SAME。

讀檔時一律檢查，不合就拒收並說明原因：魔術字、版本、層數、`B` 和依內容算出的大小相同、
種類認得、形狀一層一層接得上（C_in 等於上一層的通道數；全連接的 K 等於上一層的 H × W × C；VALID 時輸出不是空的）、
參數在規格的範圍內（zero point、act、shift、stride、沒有 −128 的權重）、檔案沒有多餘的位元組。

## 測試影像（`models/test_inputs.bin`）

```text
4 位元組  魔術字 "BXIN"
u32       版本 = 1
u32       張數 N
i32 × 3   形狀 H、W、C
N 張，每張
  u8      正確答案（0–9）
  int8 × H·W·C   已量化的輸入（NHWC）
```

## 逐層傾印（`bitexact npu-run --dump`）

```text
4 位元組  魔術字 "BXDP"
u32       版本 = 1
u32       張數 N
u32       層數 L
N × L 筆，每筆
  i32 × 4   輸出形狀 N H W C
  u8        有沒有累加器（conv2d、depthwise、fully_connected 有）
  int8 × 元素數      輸出
  i32 × 元素數       累加器（有的話）
```

`scripts/e2e_compare.py` 讀這個檔案，和 NumPy 參考實作逐張、逐層比對。
