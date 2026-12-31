# Phase 12 — RISC-V Linux 與 NPU 驅動：一般程式也能叫 NPU 推論

> Parent roadmap: `ROADMAP.md`
> 規格：`docs/npu-spec.md`、Linux 核心附的文件（driver-api、dma-api-howto、devicetree）、RISC-V 特權規格的 S-mode；標準答案：`scripts/npu_fw_reference.py --numpy`、Step 46 存下來的隨機層（輸出由 NumPy 算）
> 前置：Phase 11 全部。不需要寫過核心驅動程式，Step 47 從零開始

## 目的

Phase 5 的韌體獨佔整台機器：想讀哪個位址就讀哪個位址。真的產品上跑的是 Linux，一般程式碰不到硬體，也看不到實體位址，要請核心裡的**驅動程式**代勞。這個 Phase 在 QEMU 裡開一個最小的 RISC-V Linux，替 NPU 寫驅動，最後讓一支普通的 C++ 程式跑完小 CNN。

```text
 一般程式（U-mode）     bxnpu_run：讀模型、逐層送出工作
      │  open、mmap、ioctl                                  ← Step 51、52
 ─────┼───────────────────────────────────────────────────
 核心（S-mode）         bitexact_npu.ko：檢查參數、排隊、寫暫存器、等中斷
      │  讀寫暫存器、DMA 緩衝區、中斷                         ← Step 48、49
 ─────┼───────────────────────────────────────────────────
 QEMU 的 virt 板子      NPU 的外殼（Phase 11）──▶ 同一份 C++ 模型
```

**這就是 C-Model 的用途之一**：晶片還沒做好，驅動已經寫完、測完。過程中還會發現硬體少了東西（Step 50），這時候改規格還來得及。

核心是 64 位元的，NPU 仍然是 32 位元的裝置（決策 D211）：驅動要負責把緩衝區放在它搆得到的地方，真的 SoC 上也常這樣搭配。

## 必須理解

| 寫韌體的時候（Phase 5、9） | 在 Linux 裡 |
|---|---|
| 位址就是位址 | 三種：程式看的虛擬位址、核心的虛擬位址、NPU 看的匯流排位址 |
| `#define NPU_BASE 0x10010000` | 裝置樹說它在哪裡，核心拿著裝置樹找驅動 |
| 自己設 `mtvec`、`mie` | 向核心登記一個處理函式；中斷先經過 PLIC |
| `wfi` | 睡在一個 completion 上，核心去跑別的程式 |
| 寫錯就當機，重開 | 寫錯是整台機器一起當；所以要先有會抓錯的工具 |
| 呼叫的人就是自己 | **呼叫的人不能信**：任何程式都可能傳來任何數字 |

## 完成標準

- 一般程式在 Linux 上跑完小 CNN 300 張，每層輸出和 NumPy、功能模型逐位元相同
- 兩支程式同時用、中途被殺掉、NPU 沒有回應：都不會當機，也不會看到別人的資料
- 開著記憶體與鎖的檢查工具（KASAN、lockdep、DMA 除錯）跑完全部測試，沒有任何警告
- 釘住核心版本，從零建得出來，一次開機加測試不到一分鐘

做到 Step 49 就已經「從 Linux 叫得動 NPU」，是可以停下來的地方；Step 50 之後才是給一般程式用。

---

<!-- STEP_PLAN_START -->
## Step 規劃

### Step 47 — 在 QEMU 裡開一個最小的 Linux

**目標**

建出釘住版本的核心，和一個自己寫的 `init`，在 QEMU 的 `virt` 板子上開機、印一行字、關機。

**規模目標**

```text
預估新增 code：約 150 lines（init、共用的小函式）；實際 init 約 70 行，其餘是腳本與測試
```

**實作範圍**

- `scripts/build_linux.sh`：抓釘住的 6.18.71 長期版，用 `linux/configs/virt.config` 這份小設定建核心；冪等
- `linux/init/init.c`：核心開機後跑的第一支程式：掛上 `/dev`、`/proc`、`/sys`，執行指定的測試，把結果印出來，關機
- `scripts/run_linux.sh`：打包 initramfs、開 QEMU、逾時就殺掉、把客體的結果換成結束碼
- 環境檢查、`docs/setup.md`、CI 加上 `gcc-riscv64-linux-gnu`（`g++` 的那一個 Step 51 才用到）；回歸加 `linux-boot`，放在新的一組 `--group linux`（決策 D220）

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
QEMU 開機 ─▶ OpenSBI（M-mode，QEMU 內附）─▶ 核心（S-mode）─▶ init（U-mode）─▶ 關機
             相當於 PC 的韌體                找裝置、起排程器    第一支一般程式
```

要實際弄懂：

- 三個特權層次各管什麼；從 S-mode 請 M-mode 做事的 `ecall`（SBI）和 Step 37 的 `ecall` 是同一條指令
- 虛擬記憶體：每支程式都以為自己從同一個位址開始；分頁表在哪裡
- 核心要的東西很少：一份核心映像、一份裝置樹、一個 initramfs。不需要發行版，也不需要硬碟
- 為什麼不用 `defconfig`：什麼都建，要久得多；小設定才看得出每一項是為了什麼

先寫測試：

```text
tests/test_linux_boot.sh:
  - 印出 init 的那一行、關機、結束碼 0；init 回報失敗 → 結束碼 1
  - 核心 panic、卡住：逾時內結束，印最後幾行，沒有殘留的 QEMU
```

### 預期檔案

```text
scripts/{build_linux.sh,run_linux.sh,make_initramfs.py}  linux/configs/virt.config  linux/init/init.c
tests/{test_linux_boot.sh,test_build_linux.sh}
```

### 驗證

- 規劃時的原型（4 核心）：建核心 64 秒，核心映像 2.7 MB，開機加上跑完 300 張 1.3 秒
- `virt.config` 的每一項都寫一句為什麼要；拿掉序列埠那一項，看會怎樣

### 這一步不做

- 不用 Buildroot、不裝發行版（決策 D213）；想要有 shell 可以玩時，再另外放一個 BusyBox
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
從零建出核心，開機到自己的 init，自己關機
  ↓
開不起來時，腳本說得出停在哪裡
```

### Step 48 — 第一個核心模組：讓驅動找到 NPU

**目標**

把 NPU 接上 `virt` 板子，寫一個最小的驅動：核心照裝置樹找到它，讀出 ID 與版本。

**規模目標**

```text
預估新增 code：約 200 lines；實際約 150 行（驅動 50、QEMU 的 patch 56、其餘是外殼、init 與 CMake），另有測試與腳本
```

**實作範圍**

- `qemu/patches/0002-*.patch`：`virt` 板子多一個 NPU：同樣在 `0x1001_0000`，中斷接到 PLIC，裝置樹多一個節點；NPU 看得到的 RAM 最多到 4 GiB 的位址為止（從 `0x8000_0000` 起 2 GiB），再大也只告訴模型這麼多
- `linux/driver/`：核心模組 `bitexact_npu.ko`；暫存器位址用同一份產生的 `regs.h`
- 除錯用的第二份核心設定 `debug.config`：KASAN、lockdep、DMA 除錯、在不能睡的地方睡覺會叫

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
QEMU 產生裝置樹                      核心                         我們的模組
npu@10010000 {                       一個一個節點看               我認得 "bitexact,npu"
  compatible = "bitexact,npu";  ──▶  compatible 對上了   ──▶     probe()：對應暫存器、讀 ID
  reg = <0x10010000 0x1000>;                                     ID 不對就退出，不碰其他東西
  interrupts = <13>;
};
```

要實際弄懂：

- 核心模組是什麼：載入到核心裡的一個目的檔。沒有 `main`、沒有 C 函式庫，出錯就是整台機器出錯
- 為什麼要有裝置樹：同一份核心要能開在不同的板子上；PCI 裝置可以自己報到，SoC 裡的不行
- 暫存器要先對應到核心的虛擬位址，再用 `readl`、`writel` 讀寫：不能直接用指標
- `devm_` 開頭的函式：裝置拿掉時自動歸還，和 C++ 的 RAII 是同一個想法
- 核心模組的授權標記為什麼會影響能用哪些函式

先寫測試：

```text
tests/test_linux_probe.sh:
  - 載入：印出 ID、版本；/proc/iomem 裡看得到；卸載再載入 100 次，沒有洩漏、沒有警告
  - 裝置樹裡沒有 NPU：模組載得進來，probe 不會被叫
  - ID 不對（QEMU 的參數）：probe 失敗、說出原因、核心沒事
tests/test_qemu_npu_regs.py（加上 virt 板子）:
  - 同一串隨機讀寫，結果和 -M bitexact 相同
```

### 預期檔案

```text
qemu/patches/0002-*.patch  linux/driver/{Kbuild,bitexact_npu.c}  linux/configs/debug.config
scripts/{build_driver.sh,build_linux.sh,run_linux.sh}  linux/tests/module_tool.c
tests/{test_linux_probe.sh,linux_lib.sh}
```

### 驗證

- `0x1001_0000` 在 `virt` 上是空的（QEMU 11.2 的位址表查過），開工當天對釘住的版本再查一次
- 突變：故意在模組裡多寫一個位元組，KASAN 指得出哪一行（做到了；但是 `devm_` 配的記憶體尾端有湊滿整格的空位，寫過頭一點它看不出來）
- 開工時加的：直接用指標讀暫存器，在 QEMU 裡跑答案全對，要靠 `sparse` 才抓得到，所以放進回歸

### 這一步不做

- 不碰 DMA 與中斷（Step 49）；不做 `/dev` 底下的檔案（Step 51）
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
核心自己找到 NPU，讀出正確的 ID
  ↓
故意寫錯，檢查工具說得出是哪一行
```

### Step 49 — 驅動的記憶體與中斷：在核心裡跑完一層

**目標**

驅動自己準備緩衝區、啟動 NPU、睡著等中斷，跑完一層並檢查答案。還沒有一般程式參與。

**規模目標**

```text
預估新增 code：約 250 lines；實際約 230 行（npu_hw 110、selftest 105、其餘是 QEMU 外殼與接線），另有測試與腳本
```

**實作範圍**

- 緩衝區：`dma_set_mask_and_coherent`（32 位元）加 `dma_alloc_coherent`
- 中斷：`devm_request_irq`、處理函式只做「讀狀態、清掉、叫醒」；用 `completion` 等，加上逾時
- 自我測試：載入時帶參數就跑 N 層，題目與答案從 `/lib/firmware` 讀（`scripts/cnn_layers.py` 用 NumPy 算好），結果印出來
- QEMU 外殼加一個只給測試用的參數：啟動之後永遠不完成

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
驅動                                 NPU                         核心的其他部分
填緩衝區（核心的虛擬位址）
寫暫存器（NPU 看的位址）───START──▶  BUSY
wait_for_completion_timeout ────────────────────────────────▶    去跑別的程式
                                     完成，拉中斷線 ──PLIC──▶     中斷處理：清掉、complete()
醒來、讀結果  ◀──────────────────────────────────────────────
```

要實際弄懂：

- 同一塊記憶體有兩個位址：驅動用一個，NPU 用另一個。`dma_alloc_coherent` 一次給兩個
- NPU 的位址暫存器只有 32 位元，核心是 64 位元的：先宣告「我只搆得到 4 GiB 以下」
- 中斷處理函式裡不能睡覺、不能做久；和 Step 38 的 `FromISR` 是同一個規矩
- 啟動之前要先重設 completion，順序反了會少等一次或多等一次（同 `fw/drivers/npu.c`）
- **快取一致性在這裡測不出來。** QEMU 沒有模擬快取，忘了同步也會對。照 DMA API 的規矩寫，再用核心的 DMA 除錯檢查有沒有照規矩

先寫測試：

```text
tests/test_linux_selftest.sh:
  - 六種層各一筆：輸出、CYCLES 和入庫的向量相同；連跑 1000 次，中斷次數剛好 1000
  - NPU 不回應：逾時、重設、回報錯誤；下一次照樣成功
  - 客體的記憶體給 4 GiB：緩衝區仍然在 NPU 搆得到的那 2 GiB 裡，層照樣跑得完
```

### 預期檔案

```text
linux/driver/{npu_main.c,npu_hw.c,npu_hw.h,selftest.c}  qemu/hw/bitexact_npu.c
scripts/cnn_layers.py  tests/test_linux_selftest.sh
```

### 驗證

- 兩種核心設定（一般、除錯）都跑；除錯版沒有任何警告
- 突變：中斷處理忘了清 DONE（中斷線一直拉著，系統卡在中斷裡）、拿掉 32 位元的宣告，各看到什麼訊息。結果和原本想的不同（2026-12-31，`docs/baseline.md`）：忘了清不會卡死，而是每一層都讀到上一層的結果；拿掉宣告沒有差別，因為平台裝置的預設就是 32 位元，要寫成 64 位元才看得到錯

### 這一步不做

- 不做 `dma_map_single` 之類一筆一筆的對應：緩衝區固定一塊就夠用
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
核心裡的驅動跑完六種層，答案逐位元相同
  ↓
NPU 不回應時，系統還活著
```

### Step 50 — 硬體少了一道門：NPU 的 DMA 視窗（規格 1.4）

**目標**

開放給一般程式之前，先問：能不能信任它傳來的東西？答案是現在的硬體擋不住。替 NPU 加上兩個暫存器，限制它能碰的記憶體範圍。

**規模目標**

```text
預估新增 code：約 100 lines；實際約 130 行（暫存器與檢查約 30、驅動 15、自我測試裡試著闖出去的那一段 85），另有測試
```

**實作範圍**

- 規格 1.4：`DMA_BASE`、`DMA_LIMIT`，不在這個範圍內的位址一律 `ERR_ADDR`；重置值是全部都可以，現有的韌體不受影響
- `spec/npu_regs.toml`、`NpuDevice` 的啟動檢查；模擬器、TLM、RTL 模式、QEMU 用的是同一份檢查，一起生效
- 驅動每次啟動前設好視窗

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
現在：NPU 只檢查「在 RAM 裡」            加上視窗之後
┌─────────┬──────────────┬────────┐   ┌─────────┬──────────────┬────────┐
│ 核心的   │ 給程式的緩衝區 │ 別人的  │   │ 核心的   │ 給程式的緩衝區 │ 別人的  │
│ 資料     │          ▓▓▓▓▓▓▓▓▓    │   │ 資料     │          ▓▓▓▓✗        │
└─────────┴──────────────┴────────┘   └─────────┴──────────────┴────────┘
   輸出的起點合法，長度由層紀錄決定          超出去的一開始就被拒絕
```

規劃時真的做過一次：輸出的起點放在緩衝區的尾端，一層算完，緩衝區外面有 495 個位元組被改掉，驅動完全不知道。

要實際弄懂：

- 為什麼不讓驅動自己算輸出多大：等於在核心裡再寫一份層紀錄的解析，而且程式可以在檢查之後、啟動之前改掉內容（檢查與使用之間的空隙）。硬體檢查的是它自己讀進來的那一份，沒有這個空隙
- 真的 SoC 用 IOMMU 或記憶體防火牆做這件事；這兩個暫存器是最小的版本
- 改規格的代價：哪些地方要一起改、哪些基線不可以變

先寫測試：

```text
test/test_npu_device.cpp（新增）:
  - 層紀錄、輸入、輸出各自剛好貼齊邊界、超出一個位元組：前者成功，後者 ERR_ADDR、記憶體沒動
  - BUSY 時改視窗沒有作用；SOFT_RESET 之後回到全部都可以
tests/test_linux_selftest.sh（新增）:
  - 剛才那個超出去的例子：回報錯誤，緩衝區外面一個位元組都沒變
```

### 預期檔案

```text
docs/npu-spec.md  spec/npu_regs.toml  include/bitexact/npu/regs.h  src/npu/device.cpp
test/test_npu_device.cpp  linux/driver/{npu_hw.c,npu_main.c,selftest.c}  tests/test_linux_selftest.sh
```

### 驗證

- 先在舊的模型上跑新測試，看它紅；再加視窗
- 原本的完整回歸：除了 `VERSION` 的值，所有數字都不變
- 驅動自己試四個位置：貼齊尾端、一半在外面、尾端多一個位元組、開頭前面一個位元組

### 這一步不做

- 不做位址轉換（真的 IOMMU）；RTL 的檢查照舊留在 C++（決策 D82；Step 54 把它做進 RTL）
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
超出視窗的每一種情況都在啟動時被拒絕
  ↓
現有的韌體與基線完全不變
```

### Step 51 — 給一般程式用的介面：`/dev/bitexact-npu`

**目標**

把驅動開放給一般程式：開檔、對應一塊緩衝區、送出一層、拿回結果。先寫成文件，再寫程式。

**規模目標**

```text
預估新增 code：約 300 lines；實際約 270 行（chardev 170、共用的標頭 60、npu_hw 與接線 40），另有測試程式約 430 行
```

**實作範圍**

- `docs/npu-uapi.md`：每個操作的參數、錯誤碼、誰負責什麼；`linux/uapi/bitexact_npu.h` 是程式與核心共用的標頭
- 三個操作：`open`（一人一塊緩衝區）、`mmap`（直接讀寫它，不用複製）、`ioctl` 兩個：查硬體資訊、跑一層
- 程式只給「緩衝區裡的位移」，永遠不給、也看不到位址
- 一把鎖：NPU 同時只做一層，後到的等前一個做完（公平、逾時、中途被殺掉留到 Step 53）

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
程式                                 核心
fd = open("/dev/bitexact-npu")  ──▶  配一塊緩衝區、清成 0
p  = mmap(fd, 256 KiB)          ──▶  同一塊記憶體，對應到程式的位址空間
把層紀錄、輸入寫進 p
ioctl(fd, RUN, {位移、形狀})     ──▶  複製參數、檢查、設視窗、啟動、睡著等
從 p 讀輸出                     ◀──  回傳形狀、週期、NPU 的錯誤碼
close(fd)                       ──▶  還沒做完就先等它停，再釋放
```

要實際弄懂：

- 為什麼給位移不給位址：程式說的位址對 NPU 沒有意義，也不能信
- 介面一旦公布就不能改：結構的大小固定、保留欄位要檢查是 0、32 與 64 位元的程式看到的排列要相同
- 配給程式的記憶體一定要先清掉，不然會看到別人留下的資料
- 兩種錯誤要分開：參數不對、逾時是 `errno`；NPU 自己回報的錯誤碼照樣交給程式

先寫測試：

```text
linux/tests/uapi_test.cpp（一般程式，在客體裡跑）:
  - 六種層各一筆：和標準答案（NumPy）逐位元相同；和功能模型比放在 Step 52 的 `--check`
  - 每個欄位各給一個壞值：回傳文件寫的那個 errno，核心沒有警告
  - 對應的長度太大、位移不是 0；重複 mmap；close 之後記憶體還對應著
  - 剛配到的緩衝區全是 0
  - 兩支程式同時各送 1000 層：答案都對
```

### 預期檔案

```text
docs/npu-uapi.md  linux/uapi/bitexact_npu.h  linux/driver/{chardev.c,npu_hw.c,selftest.c}
linux/configs/virt.config  linux/tests/uapi_test.cpp  tests/test_linux_uapi.sh
```

### 驗證

- 隨機的 `ioctl` 參數 10 萬組：不當機、除錯核心沒有警告
- 突變：拿掉一項檢查，測試指出是哪一項

### 這一步不做

- 不接 `drivers/accel` 子系統、不做 `poll()` 與非同步送出（決策 D214，前者列為選修）
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
文件的每一條錯誤都有測試
  ↓
一般程式送出六種層，答案逐位元相同
```

### Step 52 — 一般程式跑完小 CNN

**目標**

寫一個 C++ 的小函式庫把 `/dev/bitexact-npu` 包起來，再用它寫一支普通的程式，在 Linux 上跑完 300 張影像。

**規模目標**

```text
預估新增 code：約 250 lines；實際約 330 行（函式庫 160、bxnpu_run 170），另有建置腳本與測試
```

**實作範圍**

- `linux/lib/`：`NpuSession`（開檔、對應、關檔都由物件的生命期管），出錯丟例外；不認識 CNN，只認識「一層」
- `linux/apps/bxnpu_run.cpp`：讀 `tiny_cnn.bin` 與影像，印出和 `npu_demo` 相同格式的每層檢查碼與分類；`--check` 另外用功能模型在客體裡算一次，指出第一個不同的座標
- 模型檔的讀取沿用 `src/npu/model.cpp`，編成 riscv64

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

要實際弄懂：

- 同一份 C++ 模型現在編成三種：x86、QEMU 裡的函式庫、riscv64 的 Linux 程式。結果都要相同
- 層與層之間不用搬資料：上一層的輸出直接當下一層的輸入，只換位移
- 一層的時間花在哪裡：系統呼叫、複製參數、等中斷、被叫醒。只能在同一台機器上比相對的大小，不代表真的晶片

先寫測試：

```text
tests/test_linux_cnn.sh:
  - 300 張：每層檢查碼與分類和 npu_fw_reference.py --numpy --count 300 逐行相同
  - 答對 287 張、NPU 週期合計 735900；--check 時 2100 層和功能模型也相同
  - 模型檔壞掉、裝置不存在：說出原因、非 0 結束、沒有洩漏
```

### 預期檔案

```text
linux/lib/{npu_session.h,npu_session.cpp}  linux/apps/bxnpu_run.cpp
scripts/build_linux_apps.sh  tests/test_linux_cnn.sh
```

### 驗證

- 規劃時的原型：2100 層逐位元相同、答對 287 張、735900 週期（100 張 245300 的 3 倍）
- 突變：故意把一層的 zero point 傳錯，`--check` 指得出第幾張、第幾層、哪個座標

### 這一步不做

- 不做圖形介面、不做常駐服務
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
一般程式的輸出 == 韌體的輸出 == NumPy
```

### Step 53 — 很多程式同時用，以及出事的時候

**目標**

驅動最難的不是正常的時候。讓多支程式同時用，並在每個時間點故意弄壞它：被殺掉、逾時、模組被卸載。

**規模目標**

```text
預估新增 code：約 200 lines；實際驅動約 70 行，另有壓力測試與腳本約 330 行
```

**實作範圍**

- 排隊：把 Step 51 的那把鎖換成先來先做的隊伍；等的時候可以被訊號打斷
- 收尾：程式在任何時刻消失，NPU 停下來之後才釋放緩衝區
- 逾時之後重設 NPU，只影響送出那一層的程式
- 回歸加 `linux-stress`；每晚加隨機層與隨機的「何時殺掉」，種子印出來可以重現

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
程式 A  ──RUN──▶ ▓▓▓▓▓▓▓▓ 被殺掉
                     ↑ 緩衝區還不能還：NPU 正要往裡面寫
程式 B  ──RUN──▶ ........排隊........▓▓▓▓▓▓▓▓ 答案不受影響
```

要實際弄懂：

- 緩衝區的主人不只有程式：NPU 還在用的時候，它也是一個主人。數清楚還有幾個主人，最後一個走了才能還
- 忘了等會怎樣：NPU 把輸出寫進已經換了主人的記憶體。先做出這個錯，再修
- 鎖的順序、在不能睡的地方睡覺：人很難看出來，讓 lockdep 說

先寫測試：

```text
linux/tests/stress.cpp、tests/test_linux_stress.sh:
  - 8 支程式各跑 100 張：每一支的檢查碼都對；沒有誰一直排不到
  - 在 0–500 微秒之間的隨機時刻殺掉其中一支，重複 500 次：其他程式不受影響、沒有洩漏
  - 讓 NPU 卡住：只有那一支收到逾時，下一支照常
  - 還開著檔案就卸載模組：被拒絕，或安全地結束
  - 1000 個隨機層（Step 46 的那一批檔案），和 NumPy 的輸出相同
```

### 預期檔案

```text
linux/driver/npu_hw.c  linux/configs/{virt,debug}.config  linux/tests/{stress.cpp,npu_client.h}
tests/test_linux_stress.sh  scripts/regress.sh  .github/workflows/ci.yml
```

### 驗證

- 全部測試在除錯核心上沒有警告（規劃時的原型在除錯核心上開機加跑 300 張是 10.6 秒）
- 核心設定打開 SMP，多核心（`-smp 4`）與單核心各跑一次：有些錯只有真的同時跑才會出現
- 突變：釋放前不等 NPU、逾時後不重設、少拿一次鎖，各由哪個工具抓到，列成表

### 這一步不做

- 不做優先權、不做多顆 NPU、不做省電
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
八支程式同時跑，答案都對
  ↓
在任何時刻殺掉任何一支，系統與別人的答案都不受影響
```

### Step 54 — 把門做進電路：RTL 自己檢查 DMA 視窗

**目標**

Step 50 的檢查寫在包住 RTL 的 C++ 外殼裡，做成晶片時不會跟著去。讓電路自己擋住視窗外的讀寫（2026-12-31 追加）。

**規模目標**

```text
預估新增 code：約 60 lines 的 RTL；實際約 90 行（含註解），斷言約 20 行，測試約 260 行
```

**實作範圍**

- `rtl/dma_window.sv`：一段在不在視窗裡，純組合邏輯
- `rtl/npu_core.sv`：啟動的 4 個週期輪流查 4 段；有一段不通過就結束，`refused` 亮起
- 斷言：送上匯流排的每一個位元組都在視窗裡；功能覆蓋率加上「被擋下」
- `NpuDevice` 的 RTL 模式：輸入與輸出的視窗交給電路，C++ 不先攔（決策 D275）

<!-- STEP_DETAIL_START -->
### 這一步到底要做什麼

```text
週期     0        1          2          3
查      層紀錄 → 要搬的輸入 → 整個輸入 → 輸出 ─┬─ 都在裡面：週期 4 開始搬，和以前相同
                                              └─ 有一段伸出去：做完了，refused = 1，記憶體一次都沒有要求過
```

先寫測試：

```text
test/rtl/test_dma_window.cpp:
  - 兩端各差一個位元組、位址空間的兩端（加法會繞回 0）、20 萬組隨機值，和 64 位元的 C++ 相同
test/rtl/test_npu_core.cpp（沒有 C++ 外殼）:
  - 小 CNN 7 層 × 4 種排法：剛好貼齊時答案與週期都不變；任何一端少一個位元組就在 4 個週期內擋下，沒有要求過記憶體
  - 整個輸入比要搬的大（最多 2^22 個位元組）；外殼把整個輸入的長度算小了也擋得住
  - 擋下之後、檢查到一半被重置之後，下一層照常
  - 啟動之後任何一個週期換掉位址、長度與視窗的接腳：結果不變
test/rtl/test_npu_random.cpp:
  - 1000 個隨機層：一半用剛好貼齊的視窗；每一層之前先切掉一截試一次
```

### 預期檔案

```text
rtl/{dma_window.sv,npu_core.sv,npu_pkg.sv}  rtl/sva/{npu_core_sva.sv,bind_npu.sv}  rtl/cov/npu_core_cov.sv
src/npu/{device.cpp,rtl_engine.cpp,layer_config.cpp}  test/rtl/  spec/coverage_floor.toml
```

### 驗證

- 檢查一律說「可以」時，新測試要紅
- 視窗全開時，既有回歸的答案與週期數都不變
- 突變：每一段各漏查一次、兩端各差一個、少一個位元、結果沒記住、沒清掉、擋下了卻照做

### 這一步不做

- 暫存器、層紀錄的解析、其他啟動檢查不搬進 RTL（決策 D82）
<!-- STEP_DETAIL_END -->

**驗收條件**

```text
沒有 C++ 幫忙時，電路自己擋下任何一端多一個位元組的讀寫
  ↓
視窗全開時，答案與週期數和以前完全相同
```
