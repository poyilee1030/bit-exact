# Phase 11 — NPU 變成 QEMU 裡的一個裝置

> Parent roadmap: `ROADMAP.md`
> 規格：`docs/npu-spec.md`（第 6、7、10 節）、QEMU 11.2 的原始碼與文件；標準答案：現有的模擬器（同一個 ELF）、`scripts/golden/`（NumPy）
> 前置：Phase 5；另外用到 Step 29 的隨機層、Step 41 的「還有幾個週期會有事」（`cycles_to_event`），跑 FreeRTOS 的韌體要 Phase 9。不需要用過 QEMU，Step 43 從零開始

## 目的

到目前為止，NPU 只活在我們自己的模擬器裡。真的晶片團隊會把還沒做好的晶片放進 QEMU，讓寫軟體的人先開工：這就是「虛擬平台」。這個 Phase 把同一個 NPU 裝進 QEMU，證明韌體一行不改、答案一個位元都沒變；下一個 Phase 才在上面開 Linux。

```text
        同一支韌體（ELF，不重編）
          │                    │
          ▼                    ▼
  bitexact run            qemu-system-riscv32 -M bitexact
  ┌───────────────┐       ┌──────────────────────────────┐
  │ 自己的 Hart    │       │ QEMU 的 CPU（翻譯成 x86 執行） │
  │ 自己的匯流排    │       │ QEMU 的匯流排                 │
  │ NpuDevice ────┼──┐    │ 外殼 bitexact_npu.c（本 Phase）│
  └───────────────┘  │    └──────────────┬───────────────┘
                     ▼                   ▼ C 介面
                 同一份 C++ 的 NPU 模型（Phase 3、4）
          │                    │
          └── 每層檢查碼、分類、NPU 週期都要相同 ──┘
```

**外殼與模型分開。** QEMU 那一側只寫外殼：暫存器的讀寫怎麼進來、中斷線怎麼拉、DMA 怎麼碰到 RAM、多久之後完成。算的部分是現有的 C++ 模型，不另外用 C 重寫一次（決策 D207）。

## 必須理解

- QEMU 怎麼跑得快：把一整段 RISC-V 指令翻成 x86 再執行，不是一條一條解釋
- QEMU 的裝置是一個 C 語言寫的「類別」（QOM）：和 C++、Qt 的對照見下表
- **QEMU 不算週期。** 它的時間是主機的時鐘，或用 `-icount` 規定「一條指令算幾奈秒」。效能的問題仍然看 Phase 4、8、10 的模型

給寫過 C++ 與 Qt 的人的第一張對照表（Step 43 的教學章會展開）：

| C++／Qt | QEMU |
|---|---|
| `class NpuDevice : public Device` | `TypeInfo`，`parent = TYPE_SYS_BUS_DEVICE` |
| 建構子、解構子 | `realize`、`unrealize` |
| `Q_PROPERTY` | `DEFINE_PROP_…`，命令列用 `-global` 設定 |
| 虛擬函式 `read`、`write` | `MemoryRegionOps` 裡的兩個函式指標 |
| `signal` 接 `slot` | `qemu_irq`：裝置拉線，另一頭的函式被呼叫 |
| `QTimer::singleShot` | `QEMUTimer`，用的是模擬的時間 |

## 完成標準

- Phase 2、5、9 的韌體不改一行，在 QEMU 上的輸出和模擬器相同（只有核心自己的步數與時間統計不同）
- 小 CNN 100 張：每層檢查碼、分類、NPU 總週期 245300 都相同
- 隨機的暫存器操作與隨機層：QEMU 裡的裝置和 `NpuDevice` 逐次相同
- 從零建得出來：釘住版本、本機與 CI 用同一支腳本

---

<!-- STEP_PLAN_START -->
## Step 規劃

### Step 43 — 從原始碼建 QEMU，寫一個最小的裝置

**目標**

建出釘住版本的 QEMU，並寫第一個自己的裝置：`tohost`，8 個位元組，寫進去就結束模擬。它小到只有一個暫存器，但下一步的板子真的需要它。

**規模目標**

```text
預估新增 code：約 150 lines（一個裝置、建置的接線）；實際 189 行（裝置 100、板子的骨架 79、接線 10）
```

**實作範圍**

- `scripts/build_qemu.sh`：抓釘住的 v11.2.0，放進我們的檔案、套上 patch、只建 `riscv32` 與 `riscv64` 兩個系統模擬器；冪等，做法照 `build_spike.sh`
- `qemu/`：自己寫的裝置放 `qemu/hw/`；對 QEMU 既有檔案的修改放 `qemu/patches/`，只做接線
- `qemu/hw/bitexact_tohost.c`：第一個裝置
- `qemu/hw/bitexact_board.c`：板子的骨架，只有 RAM、一個核心、tohost。接在固定位址上的裝置要有板子擺它，qtest 的讀寫也要從一個核心看出去，所以骨架提早到這一步（決策 D219）
- `scripts/regress.sh` 加上 `--group core|qemu|all`：現有的項目都是 `core`，也是不加參數時跑的那一組；要檢查哪些工具由那一組決定。`linux` 這一組等 Step 47 有項目時才加：空的一組跑起來是綠的，會讓人以為驗過了（決策 D220）
- 授權：`qemu/` 的檔案標 `GPL-2.0-or-later`；其他部分是 MIT（決策 D223）
- 環境檢查、`docs/setup.md` 加上 QEMU；CI 加一個獨立的 job，只跑新的那幾組（決策 D218）；回歸加 `qemu-build-tests`、`qemu-build`、`qemu-unit`

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

誰和誰互動：

```text
測試程式（initiator）──qtest 協定：writel 位址 值──▶ QEMU 的匯流排 ──▶ bitexact_tohost（target）
                    ◀──結束碼───────────────────────────────────────┘
```

要實際弄懂：

- 一個 QEMU 裝置從「登記型別」到「出現在位址 X」經過哪幾個函式
- qtest：不跑任何 RISC-V 指令，由測試程式直接讀寫位址、撥時鐘。等於 QEMU 版的 GoogleTest 對 `Device` 的測試
- 為什麼要改 QEMU 的原始碼再重建：這種接在固定位址上的裝置，QEMU 沒有從外面掛進來的方法（`vfio-user` 可以把裝置放在另一個程式裡，但只限 PCI 裝置）

先寫測試：

```text
tests/test_qemu_devices.py（經 qtest）:
  - 寫 1：結束碼 0；寫 (5 << 1) | 1：回報第 5 項失敗；寫 0：不結束；只寫 1 個位元組：不結束
tests/test_build_qemu.sh:
  - 已經建好同一版就直接結束；缺工具時結束碼 2，說出缺哪一個；patch 套不上去時停下來
```

### 預期檔案

```text
scripts/build_qemu.sh  qemu/hw/{bitexact_tohost.c,bitexact_board.c,meson.build,Kconfig}  qemu/patches/0001-*.patch
tests/{test_build_qemu.sh,test_qemu_devices.py,qemu_qtest.py}
LICENSE  qemu/{LICENSE,README.md}
scripts/{regress.sh,check_host_env.sh}  .github/workflows/ci.yml
```

### 驗證

- `--group core` 跑的項目和這一步之前完全相同；`--group qemu` 在沒有 Spike、Verilator 的機器上也跑得起來
- 本機與 CI 從零建得起來，第二次起用快取；建置時間記進 baseline（規劃時在 4 核心的雲端機器上是 1 分 41 秒）
- 突變：讀寫的長度限制拿掉，測試指出哪一筆存取不該通過

### 這一步不做

- 不碰 NPU（Step 45）；板子還不能載入程式，也沒有 CLINT、UART（Step 44）
- 不把程式送回 QEMU 上游
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
釘住的 QEMU 從零建得出來
  ↓
自己的裝置收得到寫入，結束碼照約定
```

### Step 44 — 在 QEMU 裡搭一塊和模擬器一樣的板子

**目標**

寫一塊新的板子 `-M bitexact`，記憶體配置和 `System` 完全相同，讓還沒用到 NPU 的程式不改一行就能跑。

**規模目標**

```text
預估新增 code：約 200 lines；實際板子 171 行（比 Step 43 多 92），run_qemu.sh 26 行
```

**實作範圍**

- `qemu/hw/bitexact_board.c`（Step 43 有了骨架：RAM、tohost、一個核心）：加上 CLINT、UART、核心的選項、載入 ELF；這些用 QEMU 現成的，只負責擺位置與接線
- 從 ELF 的符號表找 `tohost` 的位址；Step 43 是用命令列的 `-M bitexact,tohost=位址` 給的
- `scripts/run_qemu.sh`：在 QEMU 上跑一支韌體，用法和結束碼與 `bitexact run` 對應
- `tests/test_qemu_board.sh`：官方測試、C 程式、`two_tasks`、FreeRTOS 的四支

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

QEMU 現成的兩塊板子都不能直接用：

| 板子 | 差在哪裡 |
|---|---|
| `spike` | 沒有 UART；它的 HTIF 要求 `tohost` 符號有大小、而且兩個 32 位元都要寫，我們的韌體只寫低的那一半，會停在那裡不結束 |
| `virt` | 有 UART，但沒有 `tohost`；外部中斷要經過 PLIC，現有的驅動沒有 |

要實際弄懂：

- 「板子」在 QEMU 裡只是一個函式：建出零件、擺在位址上、把線接起來。和 `System` 的建構子做的事一樣
- **一頁 4 KiB 裡只要有一個位元組是裝置，整頁都走慢的路。** `tohost` 和 `.data` 剛好在同一頁：規劃時量到同一支程式 3.3 秒，把 `.data` 移到下一頁之後 0.11 秒
- CPU 的選項要和我們的核心一致，否則測到的是別的機器
- 哪些數字不該比：QEMU 的 `minstret`、`mtime` 跟著主機的時鐘走

先寫測試：

```text
tests/test_qemu_board.sh:
  - 67 支官方測試的結果；和模擬器不同的，每一支寫出原因
  - 6 個 C 程式的 ELF：輸出 == 模擬器 == x86
  - two_tasks、FreeRTOS 四支：去掉統計行之後輸出相同，結束碼相同
  - 沒有 tohost 符號的 ELF：說出原因、非 0 結束
```

### 預期檔案

```text
qemu/hw/bitexact_board.c  scripts/run_qemu.sh  tests/test_qemu_board.sh  fw/link.ld
```

### 驗證

- 規劃時的原型：67 支裡 65 支通過。實作時確認：`ma_data` 兩邊都回報例外，所以是相同；真的不同的只有 `instret_overflow`，因為 QEMU 的 `minstret` 不是逐條數的
- 先用原本的 ELF 通過上面全部測試，再調整 `fw/link.ld`（獨立一個 commit，只挪 `.data` 的位置），改完跑一次原本的回歸；速度前後並列記進 baseline
- 突變：CLINT 的位址放錯 8 個位元組，FreeRTOS 的測試會紅（差 4 個位元組時 QEMU 自己就拒絕）

### 這一步不做

- 不逐指令比對：Spike 已經做了，QEMU 一次翻一整段，單步紀錄的意義不同
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
同一個 ELF：QEMU 的輸出 == 模擬器的輸出
  ↓
每一個不同的地方都說得出原因
```

### Step 45 — NPU 的外殼：C 介面與暫存器

**目標**

把現有的 `NpuDevice` 包成 C 的介面，在 QEMU 裡寫一個外殼呼叫它。這一步先做到暫存器、存取錯誤、重設與中斷線，不碰記憶體。

**規模目標**

```text
預估新增 code：約 250 lines；實際 357 行（外殼 175、C 介面 146、板子 36）
```

**實作範圍**

- `include/bitexact/npu/c_api.h`、`src/npu/c_api.cpp`：建立、讀、寫、中斷線、還有幾個週期會有事、走到那一刻；DMA 用函式指標交給外面做
- CMake 的新目標：共享函式庫 `libbitexact_npu.so`，只露出 C 介面的函式，固定不開 sanitizer（QEMU 沒有開）
- `qemu/hw/bitexact_npu.c`：外殼；放到板子的 `0x1001_0000`，中斷線直接接核心的 MEIP

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
QEMU（C）                          libbitexact_npu.so（C++）
外殼 ──bx_npu_write(位移, 值)──▶    NpuDevice::write
     ◀─bx_npu_irq()─────────────   NpuDevice::irq
     ◀─要讀寫 RAM：呼叫外殼給的函式──  NpuDevice 的 DMA
```

要實際弄懂：

- 為什麼中間要隔一層 C：QEMU 是 C，C++ 的類別、例外、名稱修飾都不能越過這條線。例外一定要在介面裡接住
- **模型改了，QEMU 不用重建。** 函式庫是執行時才載入的，所以 CI 的快取只看 `qemu/`、建置腳本與 `c_api.h` 有沒有變；介面另外帶一個版本號，載入時對不上就停下來
- 存取寬度不對時，QEMU 要回報錯誤，核心才會收到 access fault

先寫測試：

```text
test/test_npu_c_api.cpp:
  - 20 萬次隨機的讀寫與推進：C 介面和直接用 NpuDevice，每一次的值、錯誤、中斷線都相同
  - C++ 那一側丟例外：介面回傳錯誤，不會穿過去
tests/test_qemu_npu_regs.py（經 qtest）:
  - 同一串隨機讀寫送進 QEMU，和 C 介面的答案逐次比；失敗時印出第幾次、哪個暫存器
  - 重設之後每個暫存器都是規格的值
  - 介面的版本號不合：外殼說出兩邊的版本、不開機
test/asm/npu_access_width.S（在板子上跑）:
  - 讀 1、2 個位元組：mcause = 5；寫：mcause = 7
  - 中斷線接到核心的 mip.MEIP
```

### 預期檔案

```text
include/bitexact/npu/c_api.h  src/npu/c_api.cpp  qemu/hw/bitexact_npu.c
test/test_npu_c_api.cpp  tests/test_qemu_npu_regs.py  test/asm/npu_access_width.S
```

### 驗證

- 突變：外殼少拉一次中斷線、存取寬度的限制放寬，各由哪一個測試抓到
- 注意：qtest 看不到 access fault（寬度不對時讀到 0），所以那一項一定要用真的指令測

### 這一步不做

- 不接 DMA 與時間：寫 START 的情況留到 Step 46
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
C 介面 == NpuDevice；QEMU 的外殼 == C 介面
```

### Step 46 — DMA、時間與中斷：同一支韌體跑完 100 張

**目標**

讓 NPU 在 QEMU 裡真的讀寫 RAM、過了該過的時間才完成、用中斷叫醒核心，然後跑完現有的全部 NPU 韌體。

**規模目標**

```text
預估新增 code：約 150 lines；實際約 130 行（外殼 40、題目產生器 90），另有測試與腳本
```

**實作範圍**

- DMA：外殼提供讀寫 RAM 的函式；讀寫的時刻照規格第 10 節（啟動時讀、完成時寫）
- 時間：模型說還要 T 個週期，外殼用 `QEMUTimer` 排在 T × 週期長度之後；週期長度是裝置的參數，預設 10 奈秒（和 Step 40 的 TLM 平台相同）
- 真正的 NumPy 標準答案：現在的 `scripts/npu_fw_reference.py` 只是把 C++ 功能模型的輸出排版，和 QEMU 裡的是同一份程式。加上 `--numpy`，改由 `scripts/golden/model.py` 自己讀模型檔、自己算
- 把 Step 29 的隨機層寫成檔案的小工具，輸出由 NumPy 算好附在旁邊；Phase 12 也用同一批
- 回歸加 `qemu-fw`、`qemu-npu-random`；`scripts/locate_failure.py` 認得它們的輸出

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
韌體寫 START      外殼                                 模型
   │ ───────────▶ │ bx_npu_write ────────────────────▶ │ 檢查、讀層紀錄與輸入、算完
   │              │ ◀── 還要 388 個週期 ──────────────── │
   │ wfi          │ 定時器：3880 奈秒之後                 │（輸出還沒寫出去）
   │              │ 時間到 ──▶ 走到那一刻 ─────────────▶ │ 寫輸出、DONE = 1
   │ ◀── 中斷 ─── │ 拉線                                 │
```

要實際弄懂：

- 算其實在啟動的那一刻就做完了，只是晚一點才讓韌體看到：虛擬平台都這樣做
- 重設時定時器還在排隊怎麼辦；BUSY 時又寫一次 START 怎麼辦
- `-icount`：規定一條指令剛好等於 NPU 的一個週期，就能重現規格第 10 節的時間對齊，結果每次都一樣

先寫測試：

```text
tests/test_qemu_npu_fw.sh:
  - 輪詢、中斷、錯誤三支韌體，與 FreeRTOS 的三支：檢查碼、分類、NPU 週期、結束碼
    和 npu_fw_reference.py --numpy、模擬器相同
tests/test_qemu_npu_random.py（經 qtest）:
  - 1000 個隨機層：輸出和 NumPy 逐位元相同，CYCLES 和架構模型相同
  - 時鐘撥到完成前 1 奈秒：還是 BUSY、輸出區沒動；再撥 1 奈秒：DONE、輸出都在
  - 算到一半重設：不會有遲到的中斷或輸出
```

### 預期檔案

```text
qemu/hw/bitexact_npu.c  tests/{test_qemu_npu_fw.sh,test_qemu_npu_random.py}
scripts/{npu_fw_reference.py,random_layers.py,regress.sh,locate_failure.py}  test/tools/dump_random_layers.cpp
```

### 驗證

- 規劃時的原型：六支韌體的答案都相同，100 張的 NPU 週期是 245300；用 `-icount` 時，指令數和模擬器只差一點：中斷版差 1（7660333 對 7660332）、輪詢版差 301（7864733 對 7864432），差在哪裡要查出來寫進 baseline
- 差在哪裡查出來了（2026-12-30，`docs/baseline.md`）：1 條是 QEMU 把清掉 `minstret` 的指令自己也算進去；300 條是定時器在第 T 條指令做完之後才響，剛好在那一條讀 `STATUS` 的層要多輪詢一圈
- 突變：把 C++ 模型的捨入改錯一處，`--numpy` 的比對會紅、和模擬器的比對不會紅（證明兩種都需要）；完成時忘記寫輸出、重設時忘記取消定時器、DMA 的位址少加基底，各由哪個測試抓到
- 速度：模擬器、TLM 平台、QEMU 並列一張表

### 這一步不做

- 不在 QEMU 裡跑 RTL 模型（選修）
- 不模擬匯流排的競爭：那是 Step 42 的工作
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
韌體不改一行：100 張的檢查碼、分類、NPU 週期都相同
  ↓
1000 個隨機層逐位元相同；時間差一奈秒都看得出來
```
