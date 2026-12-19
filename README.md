# bit-exact

用 C++ 寫兩個「和硬體逐位元相同」的軟體模型，最後接成一個小 SoC 的模型：

1. **RV32IM 指令集模擬器**：以 RISC-V 官方 `riscv-tests` 驗收，並和參考模擬器 Spike 逐指令比對。
2. **NPU 的 C-Model**：逐位元正確的 int8 卷積與量化（功能模型），以及 MAC 陣列的週期近似模型（架構模型）。
3. **系統整合**：RISC-V 韌體經記憶體映射暫存器驅動 NPU，跑完一個小 CNN。

完整計畫見 [ROADMAP.md](ROADMAP.md)，每一步的教學章在 [docs/](docs/)。

## 目前進度（照實寫）

| 部分 | 狀態 |
|---|---|
| 開發環境檢查（`scripts/check_host_env.sh`） | 完成，本機全過（Step 1） |
| 專案骨架、建置、回歸腳本、CI | 完成（Step 2）；本機與 GitHub Actions 回歸全過（目前 9 項） |
| RV32I 模擬器 | 進行中：解碼器（Step 3）、執行核心與記憶體（Step 4）、CSR／M-mode trap／tohost（Step 5）完成：每條 RV32I 與 Zicsr 指令有單元測試，手寫的 trap 範例經 tohost 回報正確的 mcause；ELF 載入與官方測試尚未開始 |
| Spike 差分、RV32M、C 程式 | 尚未開始（Phase 2） |
| NPU 功能模型、架構模型 | 尚未開始（Phase 3、4） |
| 系統整合 | 尚未開始（Phase 5） |

目前 `bitexact` 執行檔只有 `--version`。

## 建置與測試

新機器先照 [docs/setup.md](docs/setup.md) 裝好工具，然後在 repo 根目錄：

```bash
scripts/check_host_env.sh        # 環境檢查：每一項 PASS / FAIL / WARN
scripts/regress.sh               # 一鍵回歸：環境檢查的測試、換行、教學書、GCC 與 clang 各建一次（Debug + ASan/UBSan）跑單元測試
```

`regress.sh` 的結束碼：0 = 全過、1 = 有項目沒過、2 = 無法量測（工具不在）。
每一項的完整輸出在 `build/regress-logs/`。CI（`.github/workflows/ci.yml`）跑的是同一支腳本。

只想手動建置：

```bash
cmake -S . -B build/dev -G Ninja
cmake --build build/dev
ctest --test-dir build/dev
```

## 目錄

```text
src/         模擬器與 NPU 模型（C++）
include/     公開的標頭（include/bitexact/）
test/        GoogleTest 單元測試
fw/          RV32 韌體與啟動碼（Phase 2、5）
scripts/     環境、回歸、差分比對、向量產生
tests/       scripts/ 自己的測試
third_party/ riscv-tests（submodule，Step 6）
docs/        setup、planning-review、baseline、教學章
```

## 驗收紀錄

每一步的驗收數字與踩坑記在 [docs/baseline.md](docs/baseline.md)（append-only），
版本查證與決策記在 [docs/planning-review.md](docs/planning-review.md)。
