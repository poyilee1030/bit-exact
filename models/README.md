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
