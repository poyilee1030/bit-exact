# Phase 10 — SystemC／TLM：把平台改寫成業界常見的建模方式

> Parent roadmap: `ROADMAP.md`
> 規格：IEEE 1666（SystemC 與 TLM-2.0）、`docs/npu-spec.md`；標準答案：現有的 C++ 模擬器（同一個 ELF，輸出與逐指令紀錄相同）
> 前置：Phase 5；要跑 FreeRTOS 的那一項需要 Phase 9。和 Phase 6–8 互相獨立

## 目的

現在的匯流排、裝置與時間，都是這個 repo 自己定的介面。晶片公司之間要交換模型，用的是 SystemC 與 TLM-2.0：每個模型都用同一種插座（socket）、同一種封包（payload），才接得起來。這個 Phase 不重寫模型本身，只把**外殼與連線**換成標準的寫法，並證明換了之後什麼都沒變。

```text
      自己的寫法（保留，當標準答案）                SystemC／TLM 的寫法（本 Phase）
Hart ─Bus::read/write─▶ SystemBus           CpuTlm ══socket══▶ BusTlm ══▶ RamTlm、ConsoleTlm、
                          │ 查位址表           ▲   tlm_generic_payload      │    ClintTlm、NpuTlm
                          ▼                   └──────── NpuTlm 的 DMA ─────┘
                    Device::read/write        裡面包的還是同一個 Hart、Ram、NpuDevice
主迴圈：核心一步、裝置一個週期                  SystemC 的排程器與 sc_time
```

## 必須理解

- SystemC 是一個 C++ 函式庫加上一個事件排程器：模擬的時間往前跳，不是一個週期一個週期數
- **TLM 的兩種時間精細度**：LT（loosely timed，一次呼叫走完一筆交易，附上花了多久）與 AT（approximately timed，把一筆交易拆成幾個階段）
- 抽象程度與速度的取捨：越細越慢。同一個平台，不同的人要不同的精細度

| 層次 | 這個 repo 的對應 | 誰在用 |
|---|---|---|
| 功能模型 | Phase 3 | 演算法、軟體 |
| LT 平台 | Step 40、41 | 韌體開發（虛擬平台） |
| AT 模型 | Step 42 | 架構探索：匯流排夠不夠快 |
| 週期模型 | Phase 4 | 架構設計、RTL 的參考 |
| RTL | Phase 6 | 真的做成晶片 |

## 完成標準

- 同一批 ELF 在 TLM 平台上，輸出、逐指令紀錄、NPU 週期都和原本的模擬器相同
- 量得出 TLM 平台的速度，以及 quantum 大小對速度與中斷時機的影響
- AT 模型算得出兩個 master 搶匯流排的代價，和手算的例子相同

---

<!-- STEP_PLAN_START -->
## Step 規劃

### Step 39 — SystemC 起步

**目標**

把 SystemC 接進建置，用兩個小模組弄懂它的時間與排程：一個照時脈走，一個照事件走。

**規模目標**

```text
預估新增 code：約 150 lines
```

**實作範圍**

- `tlm/` 目錄與獨立的執行檔 `bitexact-tlm`；沒有裝 SystemC 時只略過這個目標，原本的模擬器照樣建得出來
- `DelayLine`：和 Step 20 的 `skew_delay` 同一個功能，用 `sc_signal` 與 `SC_METHOD` 寫
- `Timer`：用 `SC_THREAD`、`wait(時間)` 與 `sc_event`，時間到了通知別人
- 環境檢查、`docs/setup.md`、CI 加上 SystemC；回歸加 `tlm-unit`

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- `sc_signal` 寫進去的值，要到下一個 delta cycle 才讀得到：和 SystemVerilog 的 `<=`、Step 15 的兩段式更新是同一件事
- `SC_METHOD` 與 `SC_THREAD` 的差別：前者每次從頭跑到尾，後者可以停在中間等
- **連結時的版本檢查**：Ubuntu 的 SystemC 套件用 C++17 編，本 repo 用 C++20，直接連會失敗；處理方式見決策 D84
- `SC_THREAD` 有自己的堆疊，AddressSanitizer 會誤判；要關掉哪兩個檢查也在 D84

先寫測試：

```text
test/tlm/test_delay_line.cpp：和 Step 20 同一批輸入，逐週期相同
test/tlm/test_timer.cpp：在 t = 100 設定 50 之後通知，剛好在 150 收到；中途取消就不通知
```

### 預期檔案

```text
tlm/{delay_line,timer}.h  tlm/CMakeLists.txt  test/tlm/*.cpp
```

### 驗證

- GCC、clang 各建一次；sanitizer 下能跑
- 突變：`sc_signal` 換成一般變數，結果會跟著程序的執行順序變：實際跑出兩種結果

### 這一步不做

- 不碰匯流排與 TLM（Step 40）
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
同一個延遲線：C++、RTL（Phase 6 已完成的話）、SystemC 逐週期相同
```

### Step 40 — TLM 匯流排：核心、RAM、console、tohost

**目標**

用 TLM-2.0 的插座與封包重接整個平台（先不含 NPU），官方測試與 C 程式的結果完全不變。

**規模目標**

```text
預估新增 code：約 350 lines
```

**實作範圍**

- `BusTlm`：依位址轉送、把位址換成裝置內的位移、沒有裝置時回報位址錯誤
- `DeviceTlm`：把任何一個現有的 `Device` 包成 target，不為每個裝置各寫一份
- `CpuTlm`：包住 `Hart`；它要的 `Bus` 介面，換成發出 `b_transport` 的實作
- `bitexact-tlm run <elf>`：參數、結束碼、`--trace` 都和 `bitexact run` 相同

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- `tlm_generic_payload` 的每個欄位：命令、位址、資料指標、長度、回應狀態；誰負責填、誰不能改
- target 出錯時填的是回應狀態，不是丟例外；核心再把它變成 access fault
- 一筆 `b_transport` 帶著「到目前為止花了多久」往下傳，每一層加上自己的延遲
- 把舊介面包起來（adapter），而不是改寫：原本的類別不用動，才能和原本的模擬器一直互相比對

先寫測試：

```text
test/tlm/test_bus_tlm.cpp:
  - 位址轉送、跨越邊界、沒有裝置、裝置拒絕：四種回應狀態
  - 經過匯流排之後，封包裡不該改的欄位沒有被改；延遲正確累加
tests/test_tlm_run.sh:
  - 官方測試與 6 個 C 程式的 ELF：輸出、結束碼、逐指令紀錄都和 bitexact run 逐位元組相同
```

### 預期檔案

```text
tlm/{bus_tlm,device_tlm,cpu_tlm,platform}.h  tlm/{bus_tlm,cpu_tlm,main}.cpp
test/tlm/test_bus_tlm.cpp  tests/test_tlm_run.sh
```

### 驗證

- 67 個官方測試的結果與逐指令紀錄全部相同
- 速度（MIPS）和原本的模擬器並列，記進 baseline：標準介面的代價是多少

### 這一步不做

- 不做 DMI（直接給記憶體指標的快速路徑）：先有基線，值不值得再說
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
同一批 ELF：TLM 平台的逐指令紀錄 == 原本的模擬器
```

### Step 41 — NPU、CLINT 與中斷：LT 平台跑完整個韌體

**目標**

把 NPU 與 CLINT 也接上 TLM，跑完 Phase 5 與 Phase 9 的韌體；再加上 quantum，用時間的精細度換速度。

**規模目標**

```text
預估新增 code：約 300 lines
```

**實作範圍**

- `NpuTlm`：同時是 target（暫存器）與 initiator（DMA）；完成的時刻用 `sc_event` 排程，不必每個週期都叫它
- `ClintTlm`：直接算出「下一次中斷在什麼時候」；中斷線用 `sc_signal<bool>`
- `tlm_quantumkeeper`：核心可以先跑 Q 個週期再和別人對時，`--quantum Q`

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- 核心每走一步都對時（Q = 1）最準也最慢；Q 變大，核心會「跑在前面」，中斷最多晚 Q 個週期才看到
- 哪些結果不該隨 Q 改變（檢查碼、分類），哪些一定會變（指令數、中斷的時機）
- 裝置從「每個週期被叫一次」變成「排一個未來的事件」，核心在睡的時候時間可以直接跳過去

先寫測試：

```text
test/tlm/test_npu_tlm.cpp:
  - Q = 1：寫 START 之後第 T 條指令看到 DONE，和規格第 10 節相同
  - 核心與 NPU 的 DMA 走同一條匯流排，內容正確
tests/test_npu_fw.sh、tests/test_freertos.sh（加上 TLM 平台）:
  - Q = 1：檢查碼、NPU 週期、中斷次數、指令數，都和原本的模擬器相同
  - Q = 100、1000：檢查碼相同；其他數字允許不同，但要印出來
```

### 預期檔案

```text
tlm/{npu_tlm,clint_tlm}.h  tlm/{npu_tlm,clint_tlm}.cpp  test/tlm/test_npu_tlm.cpp
```

### 驗證

- Q = 1、10、100、1000 的速度與中斷延遲，一張表記進 baseline

### 這一步不做

- 不改 NPU 內部的模型：外殼換了，算的還是同一份
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
Q = 1 時，韌體的每一個數字都和原本的模擬器相同
  ↓
Q 變大：答案不變、速度變快，代價寫得出數字
```

### Step 42 — AT 模型：兩個 master 搶匯流排

**目標**

用 TLM 的四階段交易模擬仲裁，回答前面一直擱著的問題（決策 D44）：核心和 DMA 搶同一條匯流排時，會慢多少？

**規模目標**

```text
預估新增 code：約 350 lines
```

**實作範圍**

- `docs/bus-spec.md`：匯流排一次服務誰、一筆多久、同時要求時誰先（固定優先權與輪流兩種），附手算的時間軸
- `ArbiterTlm`：`nb_transport_fw`／`nb_transport_bw` 四個階段（要求開始、要求結束、回應開始、回應結束）
- DMA 切成一筆一筆的突發（burst），才有機會交錯
- `--bus=lt|at`；報告每個 master 等了多久、匯流排忙碌的比例

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
time          0    10   20   30   40
CPU   request ▓▓▓▓▓............▓▓▓▓▓        ▓ = holds the bus
DMA   request .....▓▓▓▓▓▓▓▓▓▓▓▓             . = waits
```

要實際弄懂：

- 為什麼 LT 看不到競爭：一次呼叫就走完一筆交易，中間沒有別人插得進來
- 四個階段各代表什麼、誰能延後回答；封包的生命期（用完才能回收）
- 飢餓：固定優先權可能讓一方一直等不到

先寫測試：

```text
test/tlm/test_arbiter.cpp:
  - 規格裡手算的時間軸：每一筆的開始與結束時間相同
  - 只有一個 master 時，時間和 LT 完全相同
  - 固定優先權會餓死另一方；輪流不會
tests/test_tlm_at.sh:
  - 小 CNN 100 張：檢查碼不變；總時間 ≥ LT 的總時間
```

### 預期檔案

```text
docs/bus-spec.md  tlm/arbiter_tlm.{h,cpp}  test/tlm/test_arbiter.cpp  tests/test_tlm_at.sh
```

### 驗證

- 兩種仲裁、三種匯流排寬度的表記進 baseline，並回答：小 CNN 的瓶頸在計算還是搬運？
- 突變：仲裁少記一個等待中的要求，測試指出哪一筆不見了

### 這一步不做

- 不模擬真的匯流排協定（AXI 的五個通道、亂序）與 DRAM 的時序
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
手算的時間軸逐筆相同；沒有競爭時 AT == LT
  ↓
答案不變，競爭的代價有數字
```
