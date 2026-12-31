# Phase 6 — RTL 對照 C-Model：用 SystemVerilog 寫一顆真的 NPU

> Parent roadmap: `ROADMAP.md`
> 規格：`docs/npu-spec.md`、`docs/quant-spec.md`；標準答案：Phase 3 的功能模型（數值）、Phase 4 的架構模型（每個週期的事件與週期數）
> 前置：Phase 0–5 完成。不需要會任何硬體描述語言，Step 20 從零開始

## 目的

前 19 步的 NPU 都是「照硬體的樣子寫的 C++」。這個 Phase 把同一份規格寫成**真的硬體描述**（RTL），再拿現有的 C-Model 當標準答案。這就是 C-Model 在晶片團隊裡的位置：先有模型，RTL 寫好之後逐位元、逐週期和模型比。

```text
                 docs/npu-spec.md、docs/quant-spec.md（同一份規格）
                    ╱                                  ╲
   C++ 架構模型（Phase 4，已完成）            SystemVerilog 的 RTL（本 Phase）
                    │                                  │ Verilator：把 RTL 翻成 C++ 類別
                    ▼                                  ▼
          每個週期的事件、每個輸出 ──────比對────── 每個時脈的訊號、每個輸出
                                      │
                    第一個分歧：第幾個週期、哪一個 PE、哪個位元
```

RTL 與 C++ 的分界（這個 Phase 只把**資料通路與它的控制**寫成 RTL）：

```text
┌────────── C++（Phase 5 已有，已驗過）──────────┐   ┌──────────── RTL（本 Phase）────────────┐
│ 暫存器、START 的檢查、層紀錄標頭的解析、中斷線   │──▶│ 控制狀態機 → 位址產生 → MAC 陣列 → 累加器  │
│ 記憶體（RAM、固定頻寬、每次搬運 16 週期的延遲）   │◀─▶│ → 再量化；PPU；DMA 的讀寫請求            │
└──────────────────────────────────────────────┘   └────────────────────────────────────────┘
```

## 必須理解

- **硬體描述不是程式**：每一行同時存在、同時動作；組合邏輯（`always_comb`）沒有記憶，正反器（`always_ff`）只在時脈邊緣換值
- `<=`（非阻塞指定）為什麼就是 Step 15 的「先從所有舊值算出新值，再一起換上」（決策 D47）
- 位元寬度與有號數：SystemVerilog 不會像 C++ 一樣自動升成 `int`，寬度要自己算、自己寫
- Verilator 做的事：把 RTL 編成一個 C++ 類別，測試程式撥時脈、餵輸入、讀輸出

給寫過 C++ 的人的第一張對照表（Step 20 的教學章會展開）：

| C++（這個 repo 的寫法） | SystemVerilog |
|---|---|
| 類別、建構子參數 `NpuConfig::n` | `module`、`parameter N` |
| 成員變數（上一個週期的值） | 正反器：`always_ff @(posedge clk) q <= d;` |
| 純函式 | `always_comb` 或 `assign` |
| 兩段式更新（先算 `next`、再換上） | 所有 `<=` 在時脈邊緣同時生效 |
| `std::vector` 的緩衝區 | 記憶體陣列，**要說清楚每個週期能讀寫幾個位址** |
| `int32_t`、隱含轉型 | `logic signed [31:0]`、寬度不合時 Verilator 的 `-Wall` 會報錯 |

## 完成標準

- RTL 的再量化、MAC 陣列、每一種層，輸出都和功能模型逐位元相同；計算週期等於規格的公式
- 小 CNN 300 張在 RTL 上逐層逐位元相同，一張 2453 週期
- 同一支韌體不改一行，驅動 RTL 的 NPU 跑完 100 張，檢查碼與功能模型相同
- 故意改壞 RTL，回歸會紅，而且指出第一個分歧的週期或座標

---

<!-- STEP_PLAN_START -->
## Step 規劃

### Step 20 — SystemVerilog 與 Verilator 起步

**目標**

裝好 Verilator，用兩個之後真的會用到的小模組學會組合邏輯、正反器、寬度與波形：`sat_clamp`（夾值）與 `skew_delay`（每一列晚一個週期的延遲線）。

**規模目標**

```text
預估新增 code：約 150 lines（兩個模組、CMake 的 RTL 建置）
```

**實作範圍**

- `scripts/build_verilator.sh`：和 Spike 一樣，從原始碼建置釘住的版本（理由見 `docs/planning-review.md` 的 D80）
- `rtl/`：`npu_pkg.sv`（共用的寬度與常數）、`sat_clamp.sv`、`skew_delay.sv`
- CMake：RTL 編成獨立的函式庫；Verilator 產生的 C++ 不套本 repo 的 `-Werror -Wconversion`
- 波形：測試可以選擇輸出 FST 檔，用 GTKWave 看
- 環境檢查、`docs/setup.md`、CI 加上 Verilator；回歸加 `rtl-lint`、`rtl-unit`

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

誰和誰互動：

```text
GoogleTest（C++，initiator）──撥 clk、給輸入、eval()──▶ Vskew_delay（Verilator 產生的類別，target）
                            ◀──讀輸出────────────────┘
```

要實際弄懂：

- 一個時脈週期在測試程式裡是哪幾行：`clk = 0; eval(); clk = 1; eval();`，輸入在哪一刻換、輸出在哪一刻讀
- 同一段延遲線用 `=` 寫會少延遲幾拍，用 `<=` 才對：先親手寫錯一次、看波形
- 重置（reset）：正反器開機時是什麼值；同步重置怎麼寫
- 把 9 位元有號數接到 8 位元會怎樣，Verilator 怎麼提醒

先寫測試：

```text
test/rtl/test_sat_clamp.cpp:
  - 界線上下各一個值、最大與最小的輸入；和 C++ 的 std::clamp 比
test/rtl/test_skew_delay.cpp:
  - 第 r 列剛好晚 r 個週期；連續餵入不同的值，一個都不少、不重複
  - 重置之後輸出是規定的值
tests/test_check_host_env.sh：Verilator 不在、版本太舊時的訊息
```

### 預期檔案

```text
rtl/{npu_pkg,sat_clamp,skew_delay}.sv
test/rtl/{test_sat_clamp,test_skew_delay}.cpp
scripts/build_verilator.sh  CMakeLists.txt  scripts/regress.sh  .github/workflows/ci.yml
```

### 驗證

- 兩個模組的測試全過、紅過；`verilator --lint-only -Wall` 沒有警告
- 突變：延遲線的 `<=` 改成 `=`，`-Wall` 先警告；關掉那條警告再跑，測試指出第幾列早了幾個週期
- CI 上從零建置 Verilator 成功，第二次起用快取

### 這一步不做

- 不寫 NPU 的任何運算（Step 21 起）
- 不用 SystemVerilog 寫測試平台：這個 Phase 的測試平台都是 C++，斷言與 covergroup 在 Step 29
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
Verilator 在本機與 CI 都能建出 RTL 的 C++ 類別
  ↓
延遲線逐週期正確；寫錯指定方式會被抓到
```

### Step 21 — 再量化單元的 RTL

**目標**

把 `docs/quant-spec.md` 第 3 節（雙次捨入）寫成 RTL，和 C++ 的 `requantize` 逐位元相同。

**規模目標**

```text
預估新增 code：約 100 lines
```

**實作範圍**

- `requant.sv`：左移夾值、SRDHM、RDBPOT、加 zero point、夾到活化範圍；純組合邏輯
- 每一段的中間值拉出來當輸出，分歧時看得到錯在哪一段

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- 64 位元乘積取高半部、`÷ 2^31` 向 0 截斷，和算術右移（向下取整）差在哪一種數；硬體裡沒有現成的「除」，要自己補 1
- 右移量是變數時，遮罩與門檻怎麼算
- 規格第 4.2 節把再量化定義成一個週期一個輸出位置。這裡照規格做成一個週期的組合邏輯；真的晶片會切成好幾級管線，延遲就會不同

先寫測試：

```text
test/rtl/test_requant.cpp:
  - quant-spec 的手算例子，逐段比中間值
  - test/vectors/requant.bin 的 100,000 組：MBQM 與最後的 int8 都相同
  - 隨機 1,000,000 組（含隨機的活化範圍）和 C++ 的 requantize 比
```

### 預期檔案

```text
rtl/requant.sv  test/rtl/test_requant.cpp
```

### 驗證

- 兩批輸入全部相同；失敗時印出第一組不同的輸入與每一段的中間值
- 突變：向 0 截斷改成直接右移、.5 的規則改掉，各紅一次，並記下多少組會不同

### 這一步不做

- 不切管線、不量時脈頻率（要合成工具與元件庫；Step 55 才量，見 `phase13.md`）
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
10 萬組入庫向量 ＋ 100 萬組隨機，逐位元相同
  ↓
兩種捨入突變都被抓到
```

### Step 22 — PE 與 MAC 陣列的 RTL

**目標**

寫 N×N 的 weight-stationary 陣列，每個週期、每個 PE 的部分和都和架構模型相同。

**規模目標**

```text
預估新增 code：約 200 lines
```

**實作範圍**

- `pe.sv`：權重暫存器、輸入往右傳、部分和往下傳
- `mac_array.sv`：N×N 個 PE（用 `generate`）、輸入側的 `skew_delay`、輸出側的有效訊號
- 架構模型的 `ArrayEvent` 加上「部分和的值」欄位（只加欄位，時序不變），給逐週期比對用

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- 規格 4.1 的每一句話對應到哪一條線、哪一個正反器
- 部分和要幾個位元：N = 8 時一行最多累加 8 個 `w × x'`，每個的絕對值不超過 128 × 255，所以 19 位元有號數就夠
- 逐週期比對的對齊：C++ 的「週期 t」是哪一次時脈邊緣之前的訊號

先寫測試：

```text
test/rtl/test_mac_array.cpp:
  - 規格 4.3 的手算例子 A（N = 2）：7 個週期，每一格和表上相同
  - N = 2、4、8 各 1,000 組隨機矩陣：把 RTL 每個週期的部分和，和架構模型的事件逐一比對
  - 連續兩塊權重，第二塊不受第一塊殘留的值影響
```

### 預期檔案

```text
rtl/{pe,mac_array}.sv  test/rtl/test_mac_array.cpp
include/bitexact/npu/mac_array.h  src/npu/mac_array.cpp（事件加一個欄位）
```

### 驗證

- 每個週期、每個 PE 都相同；失敗訊息是「第 t 個週期、PE(r, c)、RTL 的值、模型的值」
- 突變：skew 少一個週期。和 Step 15 對 C++ 做的突變是同一種錯，比較兩邊指到的位置

### 這一步不做

- 不含累加器、不切塊（Step 23）
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
手算例子 A 的 7 個週期逐格相同
  ↓
三種 N 的隨機矩陣，每個週期的部分和相同
```

### Step 23 — 矩陣乘法引擎：控制、累加器與再量化

**目標**

加上控制狀態機與累加器，做完規格 4.2 的一整次矩陣乘法（多塊 K、多塊 M），週期數等於 G(P, K, M)。

**規模目標**

```text
預估新增 code：約 300 lines
```

**實作範圍**

- `gemm_ctrl.sv`：載入、流過、排空、再量化四個狀態；塊的順序照規格 4.2
- `acc_bank.sv`：每一行一個累加器記憶體，第一塊以 bias 為初值；超出 int32 時設旗標
- `gemm.sv`：把 Step 21、22 接起來；輸入、權重、bias 先由測試程式放進簡單的記憶體

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- 狀態機怎麼寫：目前狀態是正反器，下一個狀態是組合邏輯；計數器什麼時候歸零（最常見的差一個週期）
- 溢位的判斷：WBUF 是 8 KiB 時 K 最多 8180，累加值加上 bias 不會超過 33 位元有號數，所以累加器多留 1 個位元、最後再看有沒有超出 int32。這和功能模型「只看最後的值」的規則（決策 D27）相同
- 讀改寫：累加器同一個位址在相鄰週期被讀又被寫時會不會拿到舊值

先寫測試：

```text
test/rtl/test_gemm.cpp:
  - 規格 4.4 的手算例子 B：28 個週期、補 0 的列與行不寫進輸出
  - 隨機 1,000 組 (P, K, M)：輸出、累加器、每一塊開始的週期，都和架構模型相同
  - 剛好等於 int32 界線、超出 1、中途超出但最後回到範圍內
  - 週期數 == G(P, K, M)，容差 0
```

### 預期檔案

```text
rtl/{gemm_ctrl,acc_bank,gemm}.sv  test/rtl/test_gemm.cpp
```

### 驗證

- 數值與週期數全部相同
- 突變：排空少等一個週期、bias 每一塊都加一次，各紅一次

### 這一步不做

- 不管輸入從哪裡來（Step 24 的位址產生）
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
例子 B 的 28 個週期
  ↓
1,000 組隨機：數值、累加器、週期數都和架構模型相同
```

### Step 24 — 緩衝區與位址產生：conv2d、depthwise、全連接

**目標**

加上 IBUF、WBUF、OBUF 與位址產生器，讓硬體自己算出「第 p 個位置的第 k 個輸入在哪裡、是不是圖外」，算完放得進緩衝區的一層。

**規模目標**

```text
預估新增 code：約 350 lines
```

**實作範圍**

- `addr_gen.sv`：規格第 3 節的 (p, k) → 輸入座標；圖外送 0；減輸入 zero point
- 三塊緩衝區；conv2d、depthwise（每個輸入通道一次）、全連接三種走法
- 規格補上「每個緩衝區每個週期有幾個讀寫埠」（規格 1.3）

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- **規格沒寫清楚的地方，寫 RTL 時會自己冒出來。** 架構模型一次把輸入排成矩陣（決策 D48），看不出一個週期要從 IBUF 讀 N 個不相鄰的位元組；RTL 得回答「這塊記憶體有幾個讀埠」。先照玩具架構定成 N 個讀埠、寫進規格，並說明真的晶片會用分塊記憶體或行緩衝
- 用計數器一步一步加出位址，不用乘法與除法
- 權重在檔案裡是 OHWI，陣列一次要一整列（同一個 k、N 個輸出通道）

先寫測試：

```text
test/rtl/test_addr_gen.cpp:
  - 3×3 same、stride 2、不對稱 padding：每個 (p, k) 的座標與圖外旗標，和 C++ 重算的相同
test/rtl/test_layer_compute.cpp:
  - Phase 3 的卷積與 depthwise 向量裡放得進緩衝區的每一組：輸出與累加器和功能模型相同
  - 計算週期 == 規格 4.2 的公式
```

### 預期檔案

```text
rtl/{addr_gen,byte_buffer,npu_compute,npu_core}.sv（npu_core 先只裝緩衝區與計算；決策 D106）
test/rtl/{test_addr_gen,test_layer_compute}.cpp
docs/npu-spec.md（1.3：緩衝區的埠數）
```

### 驗證

- 入庫的向量跑幾組、略過幾組（放不進緩衝區的）都印出來，不默默略過
- 突變：圖外送輸入 zero point 而不是 0，指出第一個錯的座標

### 這一步不做

- 不切塊：放不進緩衝區的層由外面（C++）擋下
- 不做池化與 ReLU（Step 25）
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
位址產生器逐個 (p, k) 正確
  ↓
三種層的輸出、累加器、計算週期都和模型相同
```

### Step 25 — PPU、DMA 與一整層

**目標**

加上池化、ReLU 與 DMA 的讀寫請求，一層從外部記憶體讀到寫回，總週期等於規格第 9 節的公式。

**規模目標**

```text
預估新增 code：約 350 lines
```

**實作範圍**

- `ppu.sv`：N 條通道的最大、平均、ReLU；平均的捨入照 `docs/quant-spec.md` 第 8 節
- `dma.sv`：讀寫請求與計數；每週期 8 位元組，每次搬運的 16 個等待週期由外面的記憶體模型給
- `npu_core.sv`：最上層；輸入是解析好的層設定，輸出是記憶體請求、完成與溢位

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- 請求與回應的交握：誰先舉手、資料在哪個週期有效、最後一筆怎麼判斷
- 規格的時間是「每次搬運 16 ＋ ceil(n ÷ 8)」：起點沒有對齊 8 位元組時，真的匯流排會多一筆。規格要寫明這個玩具記憶體可以從任何位址起算
- 平均池化在規格裡一個週期做完除法：照做，並寫明真的晶片會用查表或多個週期

先寫測試：

```text
test/rtl/test_ppu.cpp:
  - 規格的捨入例子（正負的 .5）、窗口有一部分在圖外；和功能模型比
test/rtl/test_npu_core.cpp:
  - 小 CNN 的 7 層各跑一次：輸出相同，每層總週期等於規格 9.1 的表
  - 外部記憶體的每一次請求：次數、位址、位元組數，和架構模型的統計相同
```

### 預期檔案

```text
rtl/{ppu,dma}.sv  rtl/npu_core.sv（換成 DMA、加上 PPU）  test/rtl/{test_ppu,test_npu_core}.cpp
```

### 驗證

- 7 層的總週期加起來是 2453，流量 4190 位元組
- 突變：DMA 少搬最後一筆不滿 8 位元組的資料，指出是哪一層

### 這一步不做

- 不做計算與搬運的重疊（規格的基線就是不重疊）
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
六種層都能從外部記憶體跑到外部記憶體
  ↓
規格 9.1 的表逐列相同：合計 2453 週期、4190 位元組
```

### Step 26 — RTL 接上模擬器：同一支韌體驅動真的 NPU

**目標**

加上 `--npu-model=rtl`：`npu-run` 與 `run` 都能換成 RTL，韌體一個位元組不改就能驅動它；整套回歸拿來當 RTL 的驗收。

**規模目標**

```text
預估新增 code：約 350 lines
```

**實作範圍**

- `RtlEngine`：把 Verilator 產生的類別包成和架構模型一樣的介面（給一層、拿輸出與統計）
- `NpuDevice` 多一種模式：核心走一步，RTL 真的走一個時脈；DMA 在搬運的那個週期讀寫 RAM
- 回歸加 `rtl-e2e`（300 張）與 `rtl-fw`（100 張）；`locate_failure.py` 認得 RTL 的失敗
- `--wave FILE`：把指定的那一層錄成 FST 波形，給除錯用

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
npu_demo_irq.elf ──▶ RV32IM 核心（C++）──MMIO──▶ NpuDevice（C++）──層設定──▶ npu_core（RTL）
                          ▲                          │                       │ DMA
                          └────────中斷──────────────┘        RAM ◀──────────┘
```

要實際弄懂：

- 決策 D58 說 DMA「啟動時一次讀完、完成時一次寫完」；RTL 是邊走邊讀寫。韌體不在 BUSY 期間動那些記憶體時，兩者看不出差別：把這個前提寫進規格，並用測試守住
- 規格 7.2 要求啟動錯誤在 4 個週期之後回報，但讀層紀錄本身就要 DMA。這個 Phase 把檢查留在 C++，不假裝硬體做得到；規格要寫明
- 放不進緩衝區的層回報 `ERR_TOO_LARGE`：架構模型會切塊，RTL 不會，這是兩邊唯一允許的行為差別

先寫測試：

```text
tests/test_rtl_e2e.sh:
  - 小 CNN 300 張：RTL 和功能模型逐層逐位元相同；每張 2453 週期
  - 縮小的緩衝區：RTL 明確拒絕，不算錯的答案
tests/test_npu_fw.sh（加一種模式）:
  - 輪詢與中斷版在 RTL 上：100 張的檢查碼、分類、NPU 總週期 245300 都相同
tests/test_regress_locate.sh（加一種突變）:
  - 改壞 pe.sv 的有號乘法 → 指出第一個不同的影像、層、座標，並說明錯在乘加
```

### 預期檔案

```text
include/bitexact/npu/rtl_engine.h  src/npu/rtl_engine.cpp
src/npu/device.cpp  src/main.cpp  tests/test_rtl_e2e.sh
scripts/{regress.sh,locate_failure.py}
```

### 驗證

- 上面三支測試全過；沒有裝 Verilator 時回歸以 2 結束並說明
- RTL 與架構模型跑同一批影像各花多少時間，記進 baseline

### 這一步不做

- 暫存器與層紀錄的解析不寫成 RTL（記在選修清單）
- 不合成（Step 55 才做，見 `phase13.md`）、不上 FPGA
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
300 張 × 7 層：RTL == 功能模型，每張 2453 週期
  ↓
同一支韌體驅動 RTL，100 張檢查碼相同
  ↓
RTL 的突變被回歸抓到，而且指對座標
```
