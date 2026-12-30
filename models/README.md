# models/：入庫的小 CNN（Step 13）

| 檔案 | 大小 | 內容 | 怎麼產生 |
|---|---|---|---|
| `tiny_cnn_float.npz` | 9542 位元組 | 浮點權重（NumPy 訓練的結果） | `scripts/train_tiny_cnn.py` |
| `tiny_cnn.bin` | 1716 位元組 | int8 量化模型，格式見 `docs/model-format.md` | `scripts/export_model.py` |
| `test_inputs.bin` | 19524 位元組 | 300 張測試影像（8×8，int8）與答案 | `scripts/export_model.py` |

資料：scikit-learn 內附的手寫數字（8×8、1797 張），用 splitmix64 固定切成 1497 張訓練、300 張測試
（`scripts/digits.py`）。網路：conv 3×3 → maxpool → depthwise 3×3 → ReLU → conv 1×1 → avgpool → 全連接，
共 7 層，六種層都用到。

浮點權重入庫，量化從它出發：浮點運算在不同機器上可能差最後幾位，重新訓練不保證得到同一組權重；
但從同一組浮點權重量化，任何機器都得到同一個 `tiny_cnn.bin`。回歸的 `model-reproducible` 項目
（`scripts/export_model.py --check`）每次都重新產生、逐位元組比較。

測試集 300 張：浮點模型答對 288 張，int8 模型答對 287 張（C++ 與 NumPy 相同）。

## 影像的出處與授權

`test_inputs.bin` 裡的 300 張影像、訓練用的 1497 張，都來自 UCI Machine Learning Repository 的
Optical Recognition of Handwritten Digits（經由 scikit-learn 的 `load_digits`），授權是
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)。這裡做的修改：只取其中 300 張、像素值量化成 int8。

> Alpaydin, E. & Kaynak, C. (1998). Optical Recognition of Handwritten Digits [Dataset].
> UCI Machine Learning Repository. https://doi.org/10.24432/C50P49

其他檔案（權重、量化模型）是這個 repo 自己訓練與匯出的，和其他程式一樣是 MIT。
