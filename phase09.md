# Phase 9 — 計時器中斷與 FreeRTOS

> Parent roadmap: `ROADMAP.md`
> 規格：RISC-V 特權規格（`mtime`、`mtimecmp`、中斷的優先序、`wfi`）、FreeRTOS-Kernel 的 RISC-V 移植層；標準答案：規格的例子、同一個 ELF 在 Spike 上的輸出、Phase 5 的檢查碼
> 前置：Phase 5。和 Phase 6–8 互相獨立，可以先做

## 目的

到目前為止，韌體只有一條執行緒，唯一的中斷來自 NPU。加上計時器之後，就能「時間到了，換另一個工作做」：這是所有 RTOS 的起點。這個 Phase 先做出計時器，自己寫一個最小的工作切換，再換成業界常用的 FreeRTOS，最後讓 NPU 的推論變成其中一個工作。

```text
  CLINT（新裝置）                       韌體
  mtime 每一步加 1                      ┌───────────────┐
      │ mtime ≥ mtimecmp                │  FreeRTOS     │
      └──計時器中斷（MTIP）──▶ 核心 ──▶ │  每個 tick：   │──▶ 工作 A：餵影像給 NPU、等它完成
  NPU ──外部中斷（MEIP）────▶           │  該換誰跑？    │──▶ 工作 B：印結果
                                       └───────────────┘──▶ 閒置：wfi，核心真的停住
```

用過 STM32 的話，CLINT 的計時器就是那顆 SysTick。

## 必須理解

- 中斷的三種來源（軟體、計時器、外部）、各自的致能位元，以及同時發生時誰先
- 工作切換的本質：把暫存器存進舊工作的堆疊，從新工作的堆疊還原，`mret` 就回到新工作
- 搶先式多工帶來的新問題：兩個工作共用資料、旗標檢查與 `wfi` 之間的空隙

## 完成標準

- 計時器、優先序、`wfi` 的規格都有測試
- FreeRTOS 的示範程式在本模擬器與 Spike 上輸出相同（同一個 ELF）
- FreeRTOS 上的推論工作跑完 100 張，檢查碼與 Phase 5 相同

---

<!-- STEP_PLAN_START -->
## Step 規劃

### Step 35 — CLINT：計時器、軟體中斷與真的會停的 wfi

**目標**

加上 CLINT 裝置與兩種新的中斷來源，並讓 `wfi` 真的停住核心。

**規模目標**

```text
預估新增 code：約 250 lines
```

**實作範圍**

- `Clint`：`msip`、`mtimecmp`、`mtime`，位址和 Spike 相同（基底 `0x0200_0000`，位移 `0x0`、`0x4000`、`0xbff8`）
- `mip` 的 MTIP、MSIP；優先序照特權規格：外部、軟體、計時器
- `time`、`timeh` 接到 `mtime`（決策 D14 留到現在的那一項）
- `wfi`：沒有任何「致能而且待決」的中斷時停住；時間、NPU 照走，`minstret` 不加
- `docs/npu-spec.md` 第 7.4、10 節更新：停住的那一步也算一步

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- `mtimecmp` 沒有「清除中斷」的位元：把它設到未來，中斷就放開
- 在 RV32 上寫 64 位元的 `mtimecmp` 要分兩次，順序錯了會多一次假的中斷
- `wfi` 看的是 `mie & mip`，不看 `mstatus.MIE`。所以正確的等法是：關中斷 → 查旗標 → `wfi` → 開中斷
- **現有的驅動會踩到這個坑。** `fw/drivers/npu.c` 的 `wait_done` 開著中斷查旗標再 `wfi`：中斷剛好落在兩者之間時，處理程式已經把中斷線放開，接下來的 `wfi` 就等不到人了。現在 `wfi` 是 nop 所以沒事；這一步要先寫出會卡住的測試，再修
- 為什麼不能和 Spike 逐指令比：Spike 的 `mtime` 每 5000 條指令才跳 50，而且只在每一段開始時檢查中斷。本模型每一步加 1、每一步檢查

先寫測試：

```text
test/test_clint.cpp:
  - mtime 到達 mtimecmp 的那一步 MTIP 設起；改 mtimecmp 就放開
  - 高低兩半分開讀寫；三種中斷同時待決時的順序；每一種的 mcause
  - time CSR == mtime
test/test_interrupt.cpp（新增）:
  - wfi 停住 k 步：minstret 不變、mtime 與 NPU 都走了 k 步
  - MIE = 0 而有待決中斷：wfi 不停、也不進 trap
test/asm/wfi_race.S:
  - 中斷落在查旗標與 wfi 之間的每一個位置，都不會卡住
```

### 預期檔案

```text
include/bitexact/clint.h  src/clint.cpp  src/{hart,csr,trap,system}.cpp
fw/drivers/npu.c  test/{test_clint,test_interrupt}.cpp  test/asm/wfi_race.S
```

### 驗證

- 67 個官方測試、Spike 逐指令比對、100 張的檢查碼都和之前相同
- 中斷版韌體的指令數會變少（核心真的在睡），差額逐筆歸因，新數字追加到 baseline

### 這一步不做

- 不做 PLIC：外部中斷仍然只有 NPU
- 不做 S-mode 的計時器
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
三種中斷的優先序與 mcause 有測試
  ↓
wfi 真的停住；中斷落在任何位置都不會卡死
  ↓
NPU 的結果與檢查碼完全沒變
```

### Step 36 — 自己寫一個最小的工作切換

**目標**

用計時器中斷，讓兩個各自跑無窮迴圈的函式輪流執行。看懂這 100 多行，下一步的 FreeRTOS 就不是黑盒子。

**規模目標**

```text
預估新增 code：約 250 lines
```

**實作範圍**

- `fw/minirtos/switch.S`：進 trap 時把全部暫存器、`mepc`、`mstatus` 存到目前工作的堆疊，換堆疊，還原，`mret`
- `fw/minirtos/sched.c`：建立工作（預先在堆疊上擺好「第一次」的內容）、輪流選下一個、設下一次的時間
- 示範：兩個工作各數各的，數到指定次數就結束

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
工作 A 的堆疊              硬體／switch.S                   工作 B 的堆疊
┌──────────┐  1 存 A 的暫存器    2 sp ← B 的 sp   3 還原 B  ┌──────────┐
│ x1…x31   │◀───────────────  計時器中斷  ───────────────▶│ x1…x31   │
│ mepc     │                                   4 mret 到 B │ mepc     │
└──────────┘                                               └──────────┘
```

要實際弄懂：

- 一般的中斷處理只存呼叫端保存的 16 個暫存器（Step 18）；換工作為什麼要存全部
- 從來沒跑過的工作怎麼「還原」：事先假造一份存檔
- 兩個工作同時改一個全域變數會錯：做出錯的版本，再用關中斷保護

先寫測試：

```text
tests/test_minirtos.sh:
  - 兩個工作都有進度；每次切換之後，31 個暫存器都保持原來的值（每個暫存器放不同的樣式檢查）
  - 不保護的共用計數器：總數不對；保護之後正確
```

### 預期檔案

```text
fw/minirtos/{switch.S,sched.c,sched.h}  fw/apps/two_tasks.c  tests/test_minirtos.sh
```

### 驗證

- 時間片改成 100、101、…、200 步各跑一次，都正確（切換點落在不同的指令上）
- 突變：少存一個暫存器，測試指出是哪一個
- 同一個 ELF 在 Spike 上的最終輸出相同（時間不同，所以只比輸出）

### 這一步不做

- 不做優先權、佇列、睡眠：那些是 FreeRTOS 的事
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
切換點落在任何指令上，暫存器都不會壞
  ↓
共用資料的錯誤做得出來，也修得好
```

### Step 37 — FreeRTOS 移植

**目標**

把 FreeRTOS-Kernel 搬上本模擬器，用官方的 RISC-V 移植層，跑一支有兩個工作與一個佇列的程式。

**規模目標**

```text
預估新增 code：約 150 lines（設定檔、啟動、示範程式；核心本身是第三方）
```

**實作範圍**

- `third_party/FreeRTOS-Kernel`：submodule 釘住版本，不修改內容
- `fw/rtos/FreeRTOSConfig.h`：`mtime`、`mtimecmp` 的位址、tick 頻率、堆積大小、`configASSERT` 接到 tohost
- 核心要的 `<string.h>`、`<stdlib.h>`：交叉編譯器沒有 C 函式庫（決策 D4），自己提供最小的標頭，函式用 `fw/lib/` 既有的
- 示範：一個工作送數字、一個工作收，佇列滿與空時各自等待

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- 移植層做了什麼：把 `portASM.S` 和 Step 36 的 `switch.S` 並排，每一段對應到哪裡
- `mtvec` 要指到 FreeRTOS 的入口；外部中斷由它再轉給應用程式的處理函式
- 工作主動讓出 CPU 是用 `ecall` 做的，所以模擬器的 `ecall` 也會進到 FreeRTOS
- tick 的頻率是「模擬的時間」：設太密，時間都花在切換

先寫測試：

```text
tests/test_freertos.sh:
  - 收到的數字一個不少、順序正確
  - vTaskDelay(10) 醒來的 tick 剛好差 10
  - 故意讓堆疊溢出、讓 configASSERT 失敗：印得出原因，以非 0 結束，不是默默卡住
```

### 預期檔案

```text
third_party/FreeRTOS-Kernel（submodule）
fw/rtos/{FreeRTOSConfig.h,rtos_main.c,include/}  fw/apps/rtos_queue.c  tests/test_freertos.sh
```

### 驗證

- 同一個 ELF 在本模擬器與 Spike 上輸出相同
- 執行檔裡沒有 RV32IM 以外的指令；切換一次要幾條指令，記進 baseline

### 這一步不做

- 不接 NPU（Step 38）；不用 FreeRTOS 的多核心、MPU、軟體計時器
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
兩個工作、一個佇列：資料完整、時間正確
  ↓
同一個 ELF：本模擬器的輸出 == Spike 的輸出
```

### Step 38 — FreeRTOS 上的 NPU 推論

**目標**

把 NPU 驅動改成 RTOS 的寫法：啟動之後工作去睡，中斷叫醒它；同時有另一個工作在做別的事。

**規模目標**

```text
預估新增 code：約 250 lines
```

**實作範圍**

- 驅動：中斷處理用 `xSemaphoreGiveFromISR` 叫醒等待的工作；等待加上逾時
- 三個工作：推論（高優先權）、印結果（經佇列）、背景計算（低優先權，拿剩下的時間）
- 閒置時 `wfi`；統計核心忙、背景計算、閒置各佔多少

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- 中斷裡能呼叫哪些函式、為什麼要用 `FromISR` 的版本，以及結尾那一行「要不要立刻換工作」
- NPU 算的時候 CPU 可以做別的：把 Phase 5 的「空等」變成有用的工作，量得出省了多少
- NPU 一直沒完成時，逾時要能回報，不能讓整個系統停住

先寫測試：

```text
tests/test_npu_rtos.sh:
  - 100 張：每層檢查碼與分類結果和 Step 18 完全相同
  - 背景計算的結果正確，而且確實在推論期間有進度
  - 故意不開 NPU 的中斷：逾時、印出哪一層、非 0 結束
```

### 預期檔案

```text
fw/drivers/npu_rtos.c  fw/apps/npu_rtos.c  tests/test_npu_rtos.sh
```

### 驗證

- NPU 總週期仍是 245300；總步數、閒置比例和 Step 18 的輪詢版、中斷版並列成表
- NPU 的三種模型（功能、架構，Phase 6 完成後加上 RTL）都跑得過

### 這一步不做

- 不做多個 NPU 工作的排隊、不做優先權反轉的實驗
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
100 張的檢查碼和 Phase 5 相同
  ↓
NPU 在算的時候，背景工作真的有進度
```
