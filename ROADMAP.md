# bit-exact Roadmap：RISC-V 指令集模擬器與 NPU C-Model

## 目的

用 C++ 寫兩個「和硬體逐位元相同」的軟體模型，最後接成一個小 SoC 的模型：

1. **RV32IM 指令集模擬器**（ISS）：以 RISC-V 官方的 `riscv-tests` 為驗收，並和官方參考模擬器 Spike 逐指令比對。
2. **NPU 的 C-Model**：先做逐位元正確的 int8 卷積與量化（功能模型），再做一個 MAC 陣列的週期近似模型（架構模型），兩者結果逐位元相同。
3. **系統整合**：RISC-V 核心經記憶體映射暫存器控制 NPU，一支用 C 寫、交叉編譯成 RV32 的韌體在模擬器上驅動 NPU 跑完一個小 CNN。

Step 1–19 已經完成上面三項。Phase 6–10（Step 20–42，已完成）從這裡往 C-Model 與晶片驗證的工作延伸：

4. **RTL**：用 SystemVerilog 寫一顆真的 NPU，拿現有的 C-Model 逐位元、逐週期驗證它。
5. **隨機測試與覆蓋率**：自動產生沒想到的情況，並量出還有什麼沒測到。
6. **CPU 五級管線的週期模型**：hazard、forwarding、分支預測各花多少週期。
7. **計時器中斷與 FreeRTOS**：韌體從一條執行緒變成多工。
8. **SystemC／TLM**：把平台改寫成業界交換模型用的標準介面。

Phase 11–12（Step 43–54，已完成）把模型交給寫軟體的人用：晶片還沒做好，驅動程式先寫好。

9. **QEMU 裡的 NPU**：同一個 NPU 模型裝進 QEMU，現有的韌體不改一行，答案逐位元相同。
10. **RISC-V Linux 與驅動程式**：在 QEMU 裡開 Linux，寫核心驅動，讓一般程式也能叫 NPU 推論。

Phase 13（Step 55–58，已完成）回頭看電路本身：週期數是對的，一個週期有多長還不知道。

11. **合成**：把 RTL 變成真的元件，量面積、最高時脈與最長的路徑；再把最長的幾條切成好幾個週期（先是除法與再量化，再來是池化、讀輸入、再量化）；最後把記憶體換成真的 SRAM 做得到的讀寫。

目標不是做出最快或最完整的模擬器，而是練出 C-Model 工作的方法。最終希望具備：

- 讀規格寫模型：指令編碼、例外與 CSR、量化公式，都從規格長出測試
- **逐位元正確**的判準與工具：官方測試套件、參考模型差分比對、第一個分歧點的定位
- C++ 的類別設計：匯流排、記憶體、裝置、核心、NPU 各自可替換、可單獨測試
- 功能模型與架構（週期）模型的分工，以及兩者互相驗證
- 一鍵回歸：單元測試、指令測試、差分比對、NPU 向量、端到端，全部由腳本跑完並指出出錯的位置
- 在模擬器上寫韌體：MMIO、輪詢、中斷
- 讀寫 SystemVerilog，用參考模型、斷言、隨機測試與覆蓋率驗證 RTL（Phase 6、7）
- 同一個設計在不同抽象層次（功能、LT、AT、週期、RTL）各回答什麼問題（Phase 4、6、8、10）
- 把模型放進虛擬平台，替還不存在的硬體寫 Linux 驅動，並從軟體的需要回頭改硬體規格（Phase 11、12）

這個 repo 的工作方式沿用 `bare-pixels`：一個 Step 一個 PR、測試先紅、驗收寫成腳本、數字與踩坑記在 `docs/baseline.md`。

---

## 文件結構

詳細實作拆成每個 Phase 一個檔案。`ROADMAP.md` 只保留總覽、共通規則與索引。

| Phase | 主題 | Steps | 文件 |
|---:|---|---|---|
| 00 | 環境與專案骨架 | 1, 2 | [phase00.md](phase00.md) |
| 01 | RV32I 指令集模擬器 | 3, 4, 5, 6 | [phase01.md](phase01.md) |
| 02 | 差分驗證、RV32M 與效能 | 7, 8, 9, 10 | [phase02.md](phase02.md) |
| 03 | NPU 功能模型（int8，逐位元） | 11, 12, 13 | [phase03.md](phase03.md) |
| 04 | NPU 架構模型（MAC 陣列，週期近似） | 14, 15, 16 | [phase04.md](phase04.md) |
| 05 | 系統整合：RISC-V 驅動 NPU | 17, 18, 19 | [phase05.md](phase05.md) |
| 06 | RTL 對照 C-Model（SystemVerilog、Verilator） | 20, 21, 22, 23, 24, 25, 26 | [phase06.md](phase06.md) |
| 07 | 隨機測試與覆蓋率 | 27, 28, 29, 30 | [phase07.md](phase07.md) |
| 08 | CPU 五級管線的週期模型 | 31, 32, 33, 34 | [phase08.md](phase08.md) |
| 09 | 計時器中斷與 FreeRTOS | 35, 36, 37, 38 | [phase09.md](phase09.md) |
| 10 | SystemC／TLM | 39, 40, 41, 42 | [phase10.md](phase10.md) |
| 11 | NPU 變成 QEMU 裡的一個裝置 | 43, 44, 45, 46 | [phase11.md](phase11.md) |
| 12 | RISC-V Linux 與 NPU 驅動 | 47, 48, 49, 50, 51, 52, 53, 54 | [phase12.md](phase12.md) |
| 13 | 合成：面積與時脈 | 55, 56, 57, 58 | [phase13.md](phase13.md) |

Step 編號跨 Phase 連續。

Phase 6 之後的先後是建議順序，實際的相依只有這些（箭頭是「要先做完」）：

```text
Phase 0–5（已完成）─┬─▶ Phase 6 RTL（已完成）──▶ Phase 7 的 Step 29、30（隨機層、RTL 覆蓋率；已完成）
                    ├─▶ Phase 7 的 Step 27、28（隨機指令、指令集覆蓋率；已完成）
                    ├─▶ Phase 8 管線模型
                    └─▶ Phase 9 計時器、FreeRTOS ─▶ Phase 10 的 Step 41（TLM 平台跑 FreeRTOS）
                        Phase 10 的 Step 39、40 只需要 Phase 5

Phase 5 ─▶ Phase 11 QEMU 裡的 NPU ─▶ Phase 12 Linux 與驅動
           （另外用到 Step 29 的隨機層、Step 41 的事件介面；FreeRTOS 的韌體要 Phase 9）
```

### 進度

完成一個 Step 就在這裡打勾，並附上 PR 與教學章。

- [x] Step 1 — 環境盤點與版本查證（[docs/step01.html](docs/step01.html)）
- [x] Step 2 — 專案骨架、建置、CI（[docs/step02.html](docs/step02.html)）
- [x] Step 3 — 指令解碼器（[docs/step03.html](docs/step03.html)）
- [x] Step 4 — 執行核心、匯流排與記憶體（[docs/step04.html](docs/step04.html)）
- [x] Step 5 — CSR、M-mode trap 與 tohost（[docs/step05.html](docs/step05.html)）
- [x] Step 6 — ELF 載入與官方一致性測試（[docs/step06.html](docs/step06.html)）
- [x] Step 7 — 與 Spike 逐指令比對（[docs/step07.html](docs/step07.html)）
- [x] Step 8 — RV32M（乘除法）（[docs/step08.html](docs/step08.html)）
- [x] Step 9 — 跑真正的 C 程式
- [x] Step 10 — 效能基線與優化
- [x] Step 11 — 張量與量化
- [x] Step 12 — 卷積與 depthwise 卷積
- [x] Step 13 — 其他層與一個小 CNN 端到端
- [x] Step 14 — NPU 規格
- [x] Step 15 — MAC 陣列的週期模型
- [x] Step 16 — 切塊、緩衝區與 DMA
- [x] Step 17 — NPU 接上匯流排
- [x] Step 18 — 韌體驅動與中斷
- [x] Step 19 — 一鍵回歸與問題定位
- [x] Step 20 — SystemVerilog 與 Verilator 起步
- [x] Step 21 — 再量化單元的 RTL
- [x] Step 22 — PE 與 MAC 陣列的 RTL
- [x] Step 23 — 矩陣乘法引擎：控制、累加器與再量化
- [x] Step 24 — 緩衝區與位址產生：conv2d、depthwise、全連接
- [x] Step 25 — PPU、DMA 與一整層
- [x] Step 26 — RTL 接上模擬器：同一支韌體驅動真的 NPU
- [x] Step 27 — 隨機指令產生器，和 Spike 比對
- [x] Step 28 — 指令集的覆蓋率
- [x] Step 29 — NPU 的隨機測試、斷言與 RTL 覆蓋率
- [x] Step 30 — 縮小失敗的案例、每晚隨機與覆蓋率門檻
- [x] Step 31 — CPU 的時序規格
- [x] Step 32 — 管線模型與資料 hazard（沒有 forwarding）
- [x] Step 33 — Forwarding、load-use 與多週期運算
- [x] Step 34 — 分支預測與 CPI 報告
- [x] Step 35 — CLINT：計時器、軟體中斷與真的會停的 wfi
- [x] Step 36 — 自己寫一個最小的工作切換
- [x] Step 37 — FreeRTOS 移植
- [x] Step 38 — FreeRTOS 上的 NPU 推論
- [x] Step 39 — SystemC 起步
- [x] Step 40 — TLM 匯流排：核心、RAM、console、tohost
- [x] Step 41 — NPU、CLINT 與中斷：LT 平台跑完整個韌體
- [x] Step 42 — AT 模型：兩個 master 搶匯流排
- [x] Step 43 — 從原始碼建 QEMU，寫一個最小的裝置
- [x] Step 44 — 在 QEMU 裡搭一塊和模擬器一樣的板子
- [x] Step 45 — NPU 的外殼：C 介面與暫存器
- [x] Step 46 — DMA、時間與中斷：同一支韌體跑完 100 張
- [x] Step 47 — 在 QEMU 裡開一個最小的 Linux
- [x] Step 48 — 第一個核心模組：讓驅動找到 NPU
- [x] Step 49 — 驅動的記憶體與中斷：在核心裡跑完一層
- [x] Step 50 — 硬體少了一道門：NPU 的 DMA 視窗（規格 1.4）
- [x] Step 51 — 給一般程式用的介面：`/dev/bitexact-npu`
- [x] Step 52 — 一般程式跑完小 CNN
- [x] Step 53 — 很多程式同時用，以及出事的時候
- [x] Step 54 — 把門做進電路：RTL 自己檢查 DMA 視窗
- [x] Step 55 — 量面積與時脈：這顆 NPU 有多大、能跑多快
- [x] Step 56 — 切開最長的兩條路：除法與再量化（規格 1.5）
- [x] Step 57 — 三條一起切：池化、讀輸入、再量化（規格 1.6）
- [x] Step 58 — 緩衝區與累加器換成 SRAM（規格 1.7）

另有兩份規劃文件（Step 1 建立）：
- `docs/planning-review.md` — 版本查證來源、決策記錄與後備方案
- `docs/baseline.md` — append-only 的驗收數字與踩坑紀錄

## 整體架構

```text
                 ┌──────────────────────── 模擬器（一個 x86 上的 C++ 程式）────────────────────────┐
                 │                                                                                │
 RV32 ELF ──載入──▶  RV32IM 核心 ──▶ 匯流排（位址解碼）──┬──▶ RAM                                  │
（韌體、測試）     │   （解碼、執行、CSR、trap）          ├──▶ tohost／console（結束碼、輸出）       │
                 │                                    └──▶ NPU 暫存器 ──▶ NPU 模型                 │
                 │                                                        ├─ 功能模型（Phase 3）   │
                 │                                                        └─ 架構模型（Phase 4）   │
                 └────────────────────────────────────────────────────────────────────────────────┘
   標準答案：riscv-tests、Spike 的逐指令紀錄（核心）；NumPy 的量化與卷積（NPU）；x86 上跑同一份 C（韌體）
```

Phase 6 之後不改這張圖的分工，而是替其中幾塊加上另一種寫法，原本的留著當標準答案：

| 這一塊 | 原本（標準答案） | 新增 |
|---|---|---|
| NPU 模型 | 功能模型、架構模型 | RTL（Phase 6），由隨機測試與覆蓋率驗（Phase 7） |
| RV32IM 核心 | 一步一條指令 | 旁邊加一個只看指令流的管線週期模型（Phase 8） |
| 中斷來源、韌體 | 只有 NPU 的外部中斷；單一執行緒 | CLINT 計時器；FreeRTOS（Phase 9） |
| 匯流排與主迴圈 | 自己定的 `Bus`、`Device` 介面 | SystemC／TLM-2.0 的插座與排程器（Phase 10） |
| 整台機器 | `bitexact run` | QEMU 的板子，NPU 用同一份模型（Phase 11） |
| 用 NPU 的軟體 | 獨佔機器的韌體 | Linux 的驅動程式、函式庫、一般程式（Phase 12） |

## 共通 Step 規則

每個 Step 必須是一個可以獨立 implement、build/run、verify、review 的單位。

```text
單一 Step 預估新增 code <= 800 lines
```

**計算方式**
- 計入：自己寫的 C++／C／組語（含 RV32 的韌體與啟動碼、QEMU 的裝置、核心模組、Linux 上的程式）、SystemVerilog 的設計（`rtl/`）、CMake 檔、對 QEMU 的 patch 新增的行，**不含空白行與註解行**。
- 不計入：測試程式（含 RTL 的斷言與 covergroup）、驗收與分析的 Python 腳本、第三方程式碼（GoogleTest、riscv-tests、Spike、FreeRTOS-Kernel、QEMU、Linux）、自動產生的檔案（含 Verilator 產生的 C++）。
- 範圍是「這個 Step 新增或修改的行數」，不是檔案總行數。
- 純資料（測試向量、CNN 權重）獨立成檔，另外標示大小，不與程式碼合併計算。

若合理預期超過 800 行，必須在實作前拆成 `Step N-a`、`Step N-b`…，不要先做完大型改動再事後切 commit。
預估超過 600 行時就先想怎麼切；切不開才允許超過，並在 Step 內寫明理由、標示為「例外」。
每個 Step 完成後，把實測行數填回，與預估差超過 50% 就回頭檢討切法。

每個 Step 應清楚描述：

1. 誰和誰互動（核心、匯流排、裝置、NPU、韌體、host 腳本）。
2. 誰是 master／initiator，誰是 slave／target。
3. 資料與控制如何流動（附圖）。
4. 要新增哪些類別、模組與工具。
5. 依據哪一份規格的哪一節（RISC-V 非特權／特權規格、量化規格、本 repo 的 NPU 規格）。
6. 實際驗收方法，以及**標準答案從哪裡來**。
7. 這一步明確不做什麼。

## 測試規則

先寫測試再實作。這個專案的測試分四層，Phase 6 起再加五層：

| 層 | 做法 | 標準答案 |
|---|---|---|
| 單元測試 | GoogleTest（`ctest`），每個類別單獨測 | 規格的表與例子（指令編碼、立即數、量化公式） |
| 一致性測試 | RISC-V 官方 `riscv-tests`（rv32ui、rv32mi、rv32um） | 測試自己判定，寫 `tohost` 回報 |
| 差分比對 | 同一個程式在本模擬器與參考模型上跑，逐步比對 | Spike 的逐指令紀錄；NumPy 的逐層輸出；x86 上跑同一份 C 的輸出 |
| 端到端 | RV32 韌體在模擬器上驅動 NPU 跑完一個 CNN | Phase 3 的功能模型與 NumPy |
| RTL 對照（Phase 6） | Verilator 把 RTL 編成 C++，和模型餵同樣的輸入，逐週期比訊號 | 架構模型的每週期事件；功能模型的輸出 |
| 隨機（Phase 7） | 受約束的隨機指令與隨機層；種子可重現 | Spike；功能模型 |
| 斷言（Phase 7） | 規格的一句話寫成一條 SVA，違規的那個週期就報 | `docs/npu-spec.md` |
| QEMU（Phase 11） | 同一個 ELF 在 QEMU 上跑；經 qtest 直接讀寫裝置 | 本模擬器的輸出；`NpuDevice`；NumPy |
| Linux（Phase 12） | 在 QEMU 的客體裡跑一般程式與驅動，再用除錯核心（KASAN、lockdep、DMA 除錯）跑一次 | NumPy；功能模型；除錯核心沒有警告 |

**模型對模型的比對要兩邊獨立寫。** NumPy 的標準答案不能從 C++ 的實作翻譯過去，要從規格自己寫；否則兩邊會抄到同一個錯。
**比對失敗時要指出第一個分歧點**（第幾條指令、哪個暫存器；第幾層、哪個座標；第幾個週期、哪個 PE），不是只印「不一致」。
**覆蓋率只回答「測到了沒有」，不回答「對不對」。** 每一種新的檢查（斷言、覆蓋率門檻、隨機比對）都要配一個突變實驗，證明它真的會紅。

## 工作流程規則（每個 Step 都適用）

後續的 Step 執行者只讀這份 ROADMAP（配 `step-execution` skill），所以執行期規則寫在這裡。

1. **版本與相容性宣稱要有當日查證來源。** 寫進規劃或文件的版本號，要標「(YYYY-MM 時點)」並附來源；訓練資料裡的版本知識一律當過期處理。查證結果集中記在 `docs/planning-review.md`，每個 Step 開工當天重新查，並更新該文件。
2. **測試先於實作，而且要真的紅過一次。** 沒看過它紅的測試不算數。事後補的測試會照著實作長，抄到同一個漏洞；跨模組的契約要從**對方的規格或原始碼**去長測試。
3. **修正前行為沒有量化基準時，先補量基線再動手。** 驗收數字（通過的測試數、指令每秒、週期數、誤差）與對照方法（含容差）追加到 `docs/baseline.md`，**不回頭改舊數字**；踩坑寫成「原本以為什麼」。
4. **驗收要量「下游」。** 模型的下游是用它的人與對照它的人：指令的正確性由 `riscv-tests` 與 Spike 判定，不是由自己寫的單元測試判定；NPU 的正確性由 NumPy 的標準答案與 CNN 的推論結果判定；系統的正確性由韌體在模擬器上跑出的結果判定。下游還不存在時，退而驗自己，但必須有後面的 Step 在真下游收口。
5. **腳本入庫、冪等、fail loud、自我終結。**
   - 驗收、回歸與環境腳本放 `scripts/`，不寫拋棄式；踩到的坑若屬腳本缺陷，修進腳本本體。
   - shell 用 `set -euo pipefail`；禁止 `A && B || echo 跳過` 這類把真失敗吞成跳過的寫法。「已完成」要用明確條件判斷後才准跳過。
   - 結束碼：0 = 全過、1 = 有項目沒過、2 = 無法量測（工具不在、檔案不在）。量不出來就是 2，不留 `--skip`。
   - 會開背景程序的腳本（Spike、QEMU、長時間的回歸）要有 timeout 與 `trap` 清理，退出前確認沒有殘留程序才准結束碼 0。
6. **範圍紀律。** 實作中發現的本 Step 範圍外缺陷，記成清單、排進後續 Step，不順手修。基線 Step 與行為修改 Step 分開，出問題才能二分。
7. **合併前 review 的發現項要分流。** PR 開出後由使用者在乾淨的 session 跑 `/code-review`；範圍內的當場修並重驗，行為級的排進後續 Step。修完後基線紀錄、坑單、程式註解與實測結果不留矛盾。
8. **文件隨 PR 同步。** ROADMAP 打勾、`baseline.md` 追加、README 照實寫（哪段驗證過、哪段還沒）、教學章（`docs/stepNN.html`，做法同 `bare-pixels`）一併交付。教學章以圖為主、文字為輔：流程、時序、結構先畫圖，文字只補圖上放不下的。
9. **可重建性。** 標準：「這台電腦今晚壞掉，新機器照 repo 能重建開發環境」。第三方程式碼釘死版本（`riscv-tests` 與 Spike 用 git submodule 或腳本抓固定的 commit；apt 套件記下版本）；環境步驟寫在 `docs/setup.md`，由 `scripts/check_host_env.sh` 驗證。
10. **CI 與本機同一個環境。** GitHub Actions 用和本機相同的 Ubuntu 版本；CI 跑的回歸就是 `scripts/` 裡的同一支腳本，不另寫一套。

## 版本查證（Step 1 已查證，結果在 `docs/planning-review.md`）

以下是預計使用的工具。**實際版本、來源與決策記在** `docs/planning-review.md`（2026-12-19 查證），這裡不寫版本號。

| 項目 | 預計 | 要查的事 |
|---|---|---|
| 作業系統 | Ubuntu 24.04 LTS（本機用 WSL2 或實體機；CI 用 `ubuntu-24.04` runner） | WSL2 與 runner 的實際版本 |
| C++ 編譯器 | apt 的 GCC（C++20） | 版本、C++20 支援度；clang 當第二個編譯器 |
| 建置 | CMake + Ninja | 版本 |
| 單元測試 | GoogleTest（apt 的 `libgtest-dev` 或 CMake `FetchContent` 釘版本） | 兩種取得方式擇一，記下理由 |
| RISC-V 交叉編譯器 | apt 的 `gcc-riscv64-unknown-elf`（用 `-march=rv32im -mabi=ilp32`） | 能否編出 RV32 的裸機程式、有沒有 RV32 的 C 函式庫 |
| 一致性測試 | `riscv-tests`（GitHub） | 釘一個 commit；授權 |
| 參考模擬器 | Spike（`riscv-isa-sim`，從原始碼建置） | 釘一個 commit；`--log-commits` 的輸出格式 |
| 第二參考 | QEMU（`qemu-system-riscv32`） | 版本；裸機程式怎麼跑 |
| Python | Ubuntu 附的 Python 3 + NumPy | 版本；NumPy 用 apt 或 venv |
| CNN 權重 | PyTorch（只在電腦端訓練與量化一次，結果存成資料檔） | 是否值得裝；替代：純 NumPy 訓練一個很小的網路 |

Phase 6–10 新增的工具（2026-12-22 查證，版本與實測在 `docs/planning-review.md`；每個 Step 開工當天重查）：

| 項目 | 預計 | 開工當天要查的事 |
|---|---|---|
| RTL 模擬器（Phase 6、7） | Verilator，從原始碼建置釘住的版本 | 在 Ubuntu 24.04 建不建得出來、要多久；covergroup 實際支援到哪裡 |
| 波形 | GTKWave（apt） | — |
| 程式碼覆蓋率（Phase 7） | gcovr（apt）；RTL 用 `verilator_coverage` | 和 GCC 13 的 gcov 相容 |
| 隨機指令（Phase 7） | 自己寫的 Python 產生器 | riscv-dv 能不能在 Verilator 上跑（選修） |
| 管線對照（Phase 8，選用） | Ripes 的命令列模式 | 規則和 `docs/cpu-timing-spec.md` 的差別 |
| RTOS（Phase 9） | FreeRTOS-Kernel，submodule 釘版本 | 移植層要的設定；授權 |
| SystemC（Phase 10） | apt 的 `libsystemc-dev` | C++ 標準版本要和函式庫一致；sanitizer |

Phase 11–12 新增的工具（2026-12-30 查證並用原型實跑，版本在 `docs/planning-review.md`；每個 Step 開工當天重查）：

| 項目 | 預計 | 開工當天要查的事 |
|---|---|---|
| QEMU（Phase 11） | 從原始碼建置釘住的版本，加上 `qemu/` 的裝置 | 有沒有新的穩定版；裝置介面、`virt` 的位址與中斷號碼有沒有變 |
| Linux 核心（Phase 12） | 長期版（LTS），從原始碼用小設定建置 | 該長期版的最新修正版與結束維護的日期 |
| RISC-V Linux 的編譯器 | apt 的 `gcc-riscv64-linux-gnu`、`g++-riscv64-linux-gnu` | 能不能編目標的核心；靜態連結 |

## 規格來源

| 規格 | 用在 | 備註 |
|---|---|---|
| RISC-V 非特權規格（Unprivileged ISA） | RV32I、RV32M、Zicsr | 公開，記下版本日期 |
| RISC-V 特權規格（Privileged ISA） | M-mode CSR、trap、`mret` | 只做 M-mode |
| `riscv-tests` 的環境（`env/p`） | `tohost` 協定、測試怎麼回報 | 讀它的原始碼當規格 |
| int8 量化規格 | Phase 3 的量化與再量化 | 選一份公開的整數量化規格（例如 TensorFlow Lite 的 int8 量化規格）當「硬體規格」，Step 11 決定並寫下 |
| `docs/npu-spec.md`（本 repo 自己寫） | Phase 4、5 的 NPU 架構、暫存器表 | Step 14 寫成，之後的模型與韌體都照它；Phase 6 的 RTL 也照它，寫 RTL 才發現的缺漏補成 1.3 版 |
| IEEE 1800（SystemVerilog） | Phase 6、7 的 RTL 與斷言 | 只用可合成的部分加上 SVA、covergroup |
| `docs/cpu-timing-spec.md`（本 repo 自己寫） | Phase 8 的管線規則 | 1.1（Step 34，2026-12-24） |
| RISC-V 特權規格的計時器與 `wfi` | Phase 9 | CLINT 的位址照 Spike |
| IEEE 1666（SystemC、TLM-2.0） | Phase 10 | — |
| `docs/bus-spec.md`（本 repo 自己寫） | Phase 10 的仲裁與時間 | 已寫成（Step 42） |
| QEMU 的原始碼與 `docs/devel/` | Phase 11 的裝置、板子、qtest | 讀釘住的那一版 |
| Linux 核心的 `Documentation/` | Phase 12 的驅動 | 讀釘住的那一版 |
| `docs/npu-uapi.md`（本 repo 自己寫） | Phase 12 的驅動與程式之間的介面 | 尚未寫（Step 51） |

**不複製第三方實作的程式碼**（Spike、QEMU、Linux、TFLite 的 kernel）：可以讀、可以拿來對答案，模型要自己寫。

Phase 11、12 的程式會和 QEMU、Linux 編在一起，規則因此說清楚：

- 裝置、板子、驅動程式都自己寫，放在 `qemu/`、`linux/`；呼叫它們公開的函式可以，把它們的範例改一改拿來用不行。
- 一定要改到它們既有的檔案時（例如 `virt` 板子），改動寫成 `qemu/patches/` 裡的 patch，只做接線；patch 裡會帶到幾行原本的程式，照原本的授權。
- 兩者都是 GPL：`qemu/` 標 `GPL-2.0-or-later`，核心模組標 `GPL-2.0-only`，程式與核心共用的標頭加上 `Linux-syscall-note`。建出來的 QEMU 與核心只在本機與 CI 用，不發佈（決策 D217）。

## 風險與限制

- **RV32 的 C 函式庫**：Ubuntu 的 RISC-V 裸機工具鏈可能沒有 RV32 的 newlib。`riscv-tests` 不需要 C 函式庫；Step 9 的 C 程式若需要，改用自寫的最小啟動碼與 `printf` 替代品，或另裝工具鏈（xPack）。Step 1 查證。
- **Spike 在 RV32 下的設定**：要用 `--isa=rv32im` 之類的參數，記憶體配置要和本模擬器一致才比得了。Step 7 查證。
- **週期模型不是真的硬體**：Phase 4 的 NPU 是本 repo 自己定義的玩具架構，週期數只和「自己的規格與解析公式」比，不代表任何真實晶片。
- **RTL 的面積與時脈只是估計**：Step 55 合成過（SkyWater 130 奈米，沒有擺放與拉線），量出一個週期做完除法與再量化、緩衝區開 N 個讀取埠的代價。前兩個在 Step 56 改掉了；讀取埠的假設還留在 RTL 裡，要不要改見 `phase13.md` 的建議。
- **CPU 的管線模型不代表真的核心**：週期數只和自己的時序規格比，沒有快取，記憶體固定 1 個週期。
- **計時器中斷不能和 Spike 逐指令比**：兩邊時間前進的方式不同，只比程式的輸出（Phase 9）。
- **回歸的時間**：Phase 6、7、10 會讓完整回歸變久。`--quick` 維持 5 分鐘以內，超過就把新項目移到每晚版。每晚版在 CI 上已經要 39–55 分鐘，上限是 60 分鐘，所以 Phase 11、12 的項目放在另一個同時跑的 job（決策 D218）。
- **QEMU 不算週期**：Phase 11、12 只驗答案、順序與介面。NPU 的 `CYCLES` 由模型算，仍然正確；其他時間都不能當成效能。
- **QEMU 沒有模擬快取**：驅動忘了同步快取也會得到對的答案。只能靠核心的 DMA 除錯檢查有沒有照規矩呼叫，真的一致性問題要在真晶片上才看得到。
- **QEMU 與核心的內部介面會變**：兩者都不保證模組與裝置的原始碼相容。版本釘死，升級當成一個獨立的 Step。
- **這台 Windows 電腦**：主要開發在 Ubuntu（WSL2）；`bare-pixels` 的工具（PlatformIO 等）在 Windows 那一側，兩個 repo 互不相依。

## 選修主題

| 主題 | 前置 | 備註 |
|---|---|---|
| 和 `bare-pixels` 對照：STM32 上用 CMSIS-NN 跑同一層卷積，與本 repo 的功能模型逐位元比對 | Phase 3；`bare-pixels` 要另加一個 Step | 兩個 repo 只交換資料檔（輸入、權重、預期輸出） |
| C 擴充（壓縮指令） | Phase 2 | 編譯器預設會產生，關掉要 `-march` 不含 `c` |
| 真晶片三方對照（ESP32-C3、WCH CH32V 等） | Phase 2 | 要買板子；模擬器、Spike、真晶片同一份程式結果相同 |
| UVM：用 Verilator 跑一個小的 UVM 測試平台，或試跑 riscv-dv | Phase 7 | 新版 Verilator 宣稱支援 UVM、仍有限制（來源在 `docs/planning-review.md`） |
| NPU 的暫存器與層紀錄解析也寫成 RTL | Phase 6 | 暫存器方塊可以從 `spec/npu_regs.toml` 產生 |
| 把 RTL 的 NPU 接進 TLM 平台（`verilator --sc`） | Phase 6、10 | 需要一個把 TLM 封包換成訊號的轉接器（transactor） |
| 在 QEMU 裡改用 RTL 的 NPU | Phase 6、11 | 外殼不用改，換掉函式庫裡的引擎；速度要先量 |
| 把驅動改寫成 `drivers/accel` 子系統的一員 | Phase 12 | 主線核心裡 NPU 驅動的正式位置；要先懂 DRM 的緩衝區管理 |
| 把管線的週期接回 `mcycle` 與 NPU 的時間 | Phase 8 | 會改動 `docs/npu-spec.md` 第 10 節與既有的基線 |

## 建議執行方式

一次只執行一個 Step。完成、驗證、review 並修正後，再進入下一個 Step。
一個 Step 對應一個 branch（`step-N`，拆分的用 `step-12a`）與一個 PR，PR 標題用 `step-N: <一句話目標>`。
驗收數字與踩到的坑記在 `docs/baseline.md`，下一個 Step 開工前先讀它。
