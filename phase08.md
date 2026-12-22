# Phase 8 — CPU 五級管線的週期模型

> Parent roadmap: `ROADMAP.md`
> 規格：本 repo 自己寫的 `docs/cpu-timing-spec.md`（Step 31）；標準答案：現有的指令集模擬器（結果）、照規格另外寫的 Python 公式（週期數）
> 前置：Phase 2。和 Phase 6、7 互相獨立，可以先做

## 目的

現在的模擬器一步一條指令，每條都當成 1 個週期。真的五級管線會因為 hazard 而停頓、因為跳躍而作廢已經抓進來的指令。這個 Phase 對 CPU 做 Phase 4 對 NPU 做過的事：**功能模型說結果，週期模型說時間**。

```text
          功能（已完成，已和 Spike 對過）              時間（本 Phase）
ELF ──▶ Hart::step() ──每條指令的 Commit──▶ PipelineModel：IF ▏ID ▏EX ▏MEM ▏WB
             │                                          │
      結果永遠由它決定                          週期數、停頓的原因、CPI
```

週期模型只**看**指令流，不改變任何結果：暫存器、記憶體、與 Spike 的比對都不受影響。這叫「功能與時間分離」，業界的效能模型常這樣做。

順便複習計算機結構。課本上的名詞，在這裡都要變成一個數得出來的數字：

| 課本的名詞 | 在這個 Phase 變成 |
|---|---|
| data hazard、stall | 哪一條指令在 ID 等了幾個週期、在等誰 |
| forwarding（bypass） | 開與關各跑一次，少了幾個週期 |
| load-use hazard | 有 forwarding 也省不掉的那 1 個週期 |
| control hazard、flush | 每次跳躍作廢幾條指令 |
| 分支預測 | 猜對率，以及換算成 CPI 差多少 |

## 必須理解

- 理想的五級管線：N 條指令要 N + 4 個週期，多出來的都是停頓或作廢
- 暫存器檔「前半週期寫、後半週期讀」的約定，會讓相依距離 3 的指令剛好不用等
- CPI（每條指令平均幾個週期）怎麼拆成「1 ＋ 資料停頓 ＋ 控制作廢 ＋ 多週期運算」

## 完成標準

- 手畫的管線圖，每一格都和模型相同；C 程式的總週期等於另外寫的 Python 公式
- 三支 C 程式各有一張 CPI 拆解表：沒有 forwarding、有 forwarding、加上三種分支預測
- 加上週期模型之後，與 Spike 的逐指令比對仍然全部相同

---

<!-- STEP_PLAN_START -->
## Step 規劃

### Step 31 — CPU 的時序規格

**目標**

先寫規格：五級各做什麼、什麼時候停、什麼時候作廢，附上手畫的管線圖與手算的週期數。

**規模目標**

```text
預估新增 code：約 0 lines（只有規格）
```

**實作範圍**

- `docs/cpu-timing-spec.md`：
  - 五級的分工；暫存器檔的讀寫約定；指令與資料記憶體都固定 1 個週期
  - 沒有 forwarding 時的停頓規則；有 forwarding 時哪幾條路徑存在
  - 分支與 `jal`、`jalr` 在哪一級決定（先定在 EX，猜錯作廢 2 條）
  - 乘法、除法在 EX 佔幾個週期（寫成參數）
  - CSR 指令、trap、`mret`、`fence.i` 的處理（先定成清空管線）
  - 總週期的公式，以及至少 6 個手畫的例子

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

每個例子都畫成這種圖，並寫出總週期（這是 load-use，有 forwarding）：

```text
cycle            1    2    3    4    5    6    7
lw   x1,0(x2)    IF   ID   EX   MEM  WB
add  x3,x1,x4         IF   ID   ID   EX   MEM  WB       2 + 4 + 1 = 7
```

要實際弄懂：

- 規格要具體到「兩個人各寫一個模型，每條指令在每個週期的位置都一樣」，和 Step 14 同一個標準
- 兩個原因同時要求停頓時怎麼算，不能加兩次
- 分支要等的暫存器還沒算出來時，停頓與作廢怎麼接在一起

先寫測試：規格沒有程式，但 6 個例子要寫成機器讀得懂的檔案（`test/vectors/pipeline_cases.txt`：指令、每條的各級週期、總數），Step 32–34 直接拿來測。

### 預期檔案

```text
docs/cpu-timing-spec.md  test/vectors/pipeline_cases.txt
```

### 驗證

- 每個例子用規格的公式另外算一次總週期，和圖上數出來的相同
- 使用者讀過、同意（設計審查，同 Step 14）

### 這一步不做

- 不寫模型；不做快取、不做多發（superscalar）、不做亂序
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
每條規則至少有一個手畫的例子用到
  ↓
圖上數的週期 == 公式算的週期
```

### Step 32 — 管線模型與資料 hazard（沒有 forwarding）

**目標**

一個週期一個週期地走五級管線，遇到資料相依就停在 ID，直到要的值寫回。

**規模目標**

```text
預估新增 code：約 250 lines
```

**實作範圍**

- `PipelineModel`：吃一串 `Commit`（Step 7 就有的逐指令紀錄），五個管線暫存器用兩段式更新
- 每條指令讀哪些暫存器、寫哪個：從解碼結果來，`x0` 不算相依
- `bitexact run --cpu-model=pipeline`：跑完印週期數、CPI、各種停頓的次數；`--pipeline-view A:B` 印出第 A 到 B 條的管線圖
- `scripts/golden/pipeline.py`：不走週期，只用「這條最早能在哪個週期進 EX」的遞迴公式算，從 `--trace` 的紀錄讀指令

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- 停頓時，後面的 IF 也要一起停，前面的照走，中間插入一個空格（bubble）
- 相依距離 1 要停 2 個週期、距離 2 停 1 個、距離 3 不用停
- 為什麼 Python 那一份不能也寫成逐週期：做法不同、結果相同，才證明兩份都照規格（決策 D28、D55 的老規則）

先寫測試：

```text
test/test_pipeline.cpp:
  - pipeline_cases.txt 裡沒有 forwarding 的例子：每條指令在每個週期的位置都相同
  - 連續 N 條沒有相依的指令：N + 4
  - rd 是 x0、lui 沒有來源暫存器：不停頓
tests/test_golden_pipeline.py:
  - 同一批例子，公式算的總週期相同
```

### 預期檔案

```text
include/bitexact/pipeline.h  src/pipeline.cpp  src/main.cpp
scripts/golden/pipeline.py  test/test_pipeline.cpp  tests/test_golden_pipeline.py
```

### 驗證

- 三支 C 程式與一批隨機程式（Phase 7 已完成的話）：C++ 與 Python 的總週期相同
- 開與關週期模型，逐指令紀錄逐位元組相同

### 這一步不做

- 跳躍先一律作廢 2 條（不預測），數字留給 Step 34 比
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
手畫的例子逐格相同
  ↓
C 程式：C++ 逐週期 == Python 公式
```

### Step 33 — Forwarding、load-use 與多週期運算

**目標**

加上 forwarding，量出它省下多少週期，以及哪些停頓仍然省不掉。

**規模目標**

```text
預估新增 code：約 200 lines
```

**實作範圍**

- EX/MEM、MEM/WB 兩條往 EX 的路徑；兩邊都有時拿比較新的
- load-use 停 1 個週期；乘除法佔住 EX 的多個週期
- `--no-forwarding` 保留 Step 32 的行為；停頓依原因分開數

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- `lw` 的值在 MEM 結束才有，緊接著的指令在 EX 開始就要：時間倒流不了，只能停 1 個週期
- 連續三條寫同一個暫存器時，forwarding 要拿最近的那一條
- 儲存指令要的資料在 MEM 才用得到。規格如果沒有給 MEM 的 forwarding，`lw` 後面接 `sw` 也會停；把選擇寫清楚

先寫測試：

```text
test/test_pipeline.cpp（新增）:
  - 有 forwarding 的例子逐格相同；load-use 剛好停 1 個週期
  - 兩條路徑都有值時拿新的
  - 除法期間，後面不相依的指令也過不去
```

### 預期檔案

```text
src/pipeline.cpp  scripts/golden/pipeline.py  docs/cpu-timing-spec.md（實作時發現的缺漏）
```

### 驗證

- C++ 與 Python 相同；開與關 forwarding 的 CPI 對照表記進 baseline
- 改 C 程式的一行（把載入和使用的地方拉開），load-use 的次數照預期減少
- 選用：和教學用模擬器 Ripes 的五級管線比小段組語的週期數，逐項列出規則的差別

### 這一步不做

- 不改韌體的編譯選項去迎合管線
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
forwarding 開與關，兩種都和公式相同
  ↓
每一支 C 程式的停頓都能依原因加總回總週期
```

### Step 34 — 分支預測與 CPI 報告

**目標**

加上分支預測，比較幾種做法在真的 C 程式上的猜對率與 CPI。

**規模目標**

```text
預估新增 code：約 250 lines
```

**實作範圍**

- 預測器介面與三種實作：一律猜不跳、2 位元飽和計數器（BHT）、BHT 加上目標位址表（BTB）
- 每種預測器的規則、表的大小、更新的時刻，補進時序規格
- `scripts/report_cpi.py`：每支程式一張表，CPI 拆成基本、資料停頓、控制作廢、多週期運算

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- 2 位元計數器為什麼比 1 位元好：迴圈每次結束只猜錯 1 次，不是 2 次。用一個 10 圈的迴圈手算
- 只猜「會跳」沒有用，還要在 IF 就知道「跳去哪」，所以需要 BTB
- 兩個分支的位址用到同一格（aliasing）時會互相干擾

先寫測試：

```text
test/test_branch_predictor.cpp:
  - 2 位元計數器的狀態轉換，每一格一個測試
  - 10 圈的迴圈跑兩次：三種預測器的猜錯次數和手算相同
  - 刻意讓兩個分支撞在同一格
test/test_pipeline.cpp（新增）:
  - 猜對不作廢、猜錯作廢 2 條；BTB 沒有目標時照猜錯算
```

### 預期檔案

```text
include/bitexact/branch_predictor.h  src/branch_predictor.cpp
scripts/report_cpi.py  test/test_branch_predictor.cpp
```

### 驗證

- C++ 與 Python 的猜錯次數、總週期相同
- 三支程式 × 三種預測器的表記進 baseline，並解釋排序為什麼最難猜
- 突變：計數器在猜錯時少更新一次，單元測試與總週期都抓得到

### 這一步不做

- 不把管線的週期接回 `mcycle` 與 NPU 的時間：那會改動 `docs/npu-spec.md` 第 10 節與既有的基線（記在選修清單）
- 不做快取、不做更複雜的預測器
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
三種預測器的手算例子都對
  ↓
每支程式的 CPI 拆解加總 == 總週期 ÷ 指令數
```
