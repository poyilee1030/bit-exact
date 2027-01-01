# bit-exact

用 C++ 寫兩個「和硬體逐位元相同」的軟體模型，最後接成一個小 SoC 的模型：

1. **RV32IM 指令集模擬器**：以 RISC-V 官方 `riscv-tests` 驗收，並和參考模擬器 Spike 逐指令比對。
2. **NPU 的 C-Model**：逐位元正確的 int8 卷積與量化（功能模型），以及 MAC 陣列的週期近似模型（架構模型）。
3. **系統整合**：RISC-V 韌體經記憶體映射暫存器驅動 NPU，跑完一個小 CNN。

完整計畫見 [ROADMAP.md](ROADMAP.md)，每一步的教學章在 [docs/](docs/)。Step 1–58 全部完成。

## 目前進度（照實寫）

| 部分 | 狀態 |
|---|---|
| 開發環境檢查（`scripts/check_host_env.sh`） | 完成，本機全過（Step 1） |
| 專案骨架、建置、回歸腳本、CI | 完成（Step 2）；本機與 GitHub Actions 回歸全過（目前 59 項，另有 QEMU 的 8 項、Linux 的 9 項；一鍵回歸與自動定位見下面「建置與測試」） |
| RV32I 模擬器 | 完成（Step 3–6）：解碼器、執行核心與記憶體、CSR／M-mode trap／tohost、ELF 載入。官方 riscv-tests 的 rv32ui-p 與 rv32mi-p 共 59 個：58 個通過，`rv32ui-p-ma_data` 照規格略過（它要求硬體直接做非對齊存取，本模型和 Spike 預設一樣回報例外，見 baseline）。和 Spike 逐指令比對（Step 7）：59 個官方測試從入口到寫 tohost，每一條指令的 PC、暫存器、CSR、記憶體都和 Spike 相同 |
| Spike 差分、RV32M、C 程式 | 完成（Phase 2）：Spike 逐指令比對（Step 7）、RV32M 乘除法（Step 8）完成：rv32um-p 8 個全過，官方測試共 67 個與 Spike 逐指令相同。C 程式（Step 9）完成：CRC-32、排序、矩陣乘法各編 -O0、-O2 兩份，模擬器的輸出 == 同一份 C 在 x86 上的輸出 == Spike 的輸出，6 個 ELF 也和 Spike 逐指令相同。效能（Step 10）完成：解碼快取讓模擬器從約 42 MIPS 到約 70 MIPS（Release 建置、本機），快取開與關的逐指令紀錄完全相同 |
| NPU 功能模型、架構模型 | 功能模型完成（Phase 3）；架構模型完成（Phase 4）：NPU 規格寫好（[docs/npu-spec.md](docs/npu-spec.md)，Step 14）：8×8 的 weight-stationary MAC 陣列、每個週期的時序與週期公式（附手算例子）、暫存器表與協定；暫存器表由 `spec/npu_regs.toml` 產生 C 與 C++ 共用的標頭。週期模型完成（Step 15）：逐週期模擬 N×N 個 PE（每個週期先用上一個週期的暫存器算新值、再一起換上），每一層的數值和功能模型逐位元相同、週期數等於規格的公式；小 CNN 一張影像 2609 週期（計算 1718）、外部記憶體 4190 位元組，和規格 9.1 的表一致。切塊完成（Step 16，規格 1.1）：緩衝區放不下的層切成「一組輸出通道 × 一段輸出列」，卷積多搬 halo；緩衝區縮到各 256、128 位元組，小 CNN 100 張 × 7 層照樣和 NumPy 逐位元相同；每一層的總週期拆成計算、搬運、等待，三種緩衝區大小都和 `scripts/report_npu.py` 另外寫的公式相同（一張 2609、3311、5588 週期）。Phase 3：量化規格定案（[docs/quant-spec.md](docs/quant-spec.md)，TFLite v2.16.1 的雙次捨入）；再量化與張量完成（Step 11），C++ 與獨立寫的 NumPy 參考實作在 10 萬組向量上逐位元相同。卷積與 depthwise 卷積完成（Step 12）：各 1000 組隨機形狀與 NumPy 逐位元相同，padding 照規格填輸入的 zero point。池化、ReLU、全連接與端到端的小 CNN 完成（Step 13）：手寫數字的 7 層 CNN 量化成 int8（[models/](models/README.md)），測試集 300 張 × 7 層，C++ 每一層的輸出與累加器都和自己讀檔的 NumPy 逐位元相同；浮點模型答對 288 張、int8 答對 287 張 |
| 系統整合 | 完成（Phase 5）：NPU 接上匯流排（Step 17，規格 1.2）：暫存器在 0x1001_0000，照 `spec/npu_regs.toml` 的表反應（ro、rw、w1c、w1p）；寫 START 時照規格 7.2 的順序檢查，NPU 的 DMA 經同一條匯流排在啟動時讀層紀錄與輸入、完成時寫輸出；核心每走一步 NPU 走一個週期。整個小 CNN 一層一層經暫存器跑，每一層等於功能模型、CYCLES 加起來 2609；組語程式在寫 START 之後第 61 條指令看到 61 個週期的完成；`bitexact run --npu-model=functional` 讓匯流排上的 NPU 改用功能模型（固定 16 個週期）。韌體驅動與中斷（Step 18）：模擬器支援機器模式外部中斷（`mip.MEIP`、`mie.MEIE`、`mstatus.MIE`，在下一條指令之前進 trap；`wfi` 當時是 nop，Step 35 起真的停住），NPU 完成或出錯時拉起中斷線；C 的驅動 `fw/drivers/npu.c` 用同一份產生的 `regs.h`，示範程式 `fw/apps/npu_demo.c` 在模擬器上跑完 100 張：每層的檢查碼與分類結果都和功能模型相同，輪詢版與中斷版相同，NPU 加總 260900 週期（每張 2609）；拿掉 NPU 的純 CPU 部分和 Spike 逐指令相同。一鍵回歸與錯誤定位（Step 19）：`scripts/regress.sh` 收齊全部驗證，失敗時自動指出最小的出錯位置；`bitexact npu-run --explain I,L,Y,X,C` 印出一個輸出元素怎麼算出來（每一項乘積、累加、再量化）；四種突變都被抓到而且定位正確 |
| RTL（SystemVerilog） | 完成（Phase 6）：NPU 的計算核心寫成 RTL，接上模擬器，由同一支韌體驅動（Step 26）。工具鏈接好（Step 20）——釘住版本的 Verilator、靜態檢查、GoogleTest 逐週期測試、波形；寫了兩個小模組：夾值 `rtl/sat_clamp.sv` 與斜切延遲線 `rtl/skew_delay.sv`。再量化單元 `rtl/requant.sv` 完成（Step 21）：10 萬組入庫向量與 100 萬組隨機輸入，四段中間值都和 C++ 逐位元相同。N×N 的 MAC 陣列 `rtl/{pe,mac_array}.sv` 完成（Step 22）：N = 2、4、8 各 1000 個隨機矩陣，每個週期、每個 PE 的部分和都和架構模型相同。矩陣乘法引擎 `rtl/{gemm_ctrl,acc_bank,gemm}.sv` 完成（Step 23）：狀態機、累加器、再量化接在一起，1000 組隨機的 (P, K, M) 數值與每個週期的動作都和架構模型相同，週期數等於規格的公式。緩衝區與位址產生 `rtl/{addr_gen,npu_compute,npu_core}.sv` 與緩衝區（Step 58 之後是 `{sram_1rw1r,lane_buffer,line_buffer}.sv`）完成（Step 24，規格 1.3）：放得進緩衝區的 conv2d、depthwise、全連接整層從緩衝區算到緩衝區，Phase 3 的 2000 組向量全部放得進而且逐位元相同，計算週期等於規格的公式。後處理單元與 DMA `rtl/{ppu,dma}.sv` 完成（Step 25）：六種層都能從外部記憶體跑到外部記憶體，小 CNN 的 7 層合計 2609 個週期、4190 個位元組，和規格 9.1 的表逐列相同；每一次搬運的位址與長度也和架構模型相同。接上模擬器（Step 26）：`npu-run --npu-model=rtl` 跑 300 張 × 7 層，和 NumPy 逐位元相同，每一段的週期和架構模型相同；`run --npu-model=rtl` 讓同一支韌體驅動 RTL 跑 100 張，檢查碼、260900 個 NPU 週期、700 次中斷、核心的步數都和架構模型相同。放不進緩衝區的層明確拒絕，不切塊。暫存器與層紀錄的解析留在 C++；面積與時脈見下面的 Phase 13 |
| 隨機測試與覆蓋率 | 完成（Phase 7，[phase07.md](phase07.md)）：隨機指令產生器完成（Step 27）——一個種子產生一支合法、會結束、不亂寫記憶體的 RV32IM 程式，含故意的例外；固定的 200 支和 Spike 逐條相同。指令集的覆蓋率完成（Step 28）——[spec/isa_coverage.toml](spec/isa_coverage.toml) 從規格列出 475 個情況，官方測試碰到 77.1%、隨機程式 97.7%，合起來 100%；執行指令的核心 415 行跑過 401 行。NPU 的 RTL 也一樣（Step 29）——1000 個隨機層與 16 個極端形狀，三個模型的答案與週期都相同；[rtl/sva/](rtl/sva) 的斷言在違規的那個週期就叫；行、翻轉、功能覆蓋率的每個洞都寫了理由（`scripts/rtl_coverage.sh`）。失敗的案例自動縮短（Step 30）——411 條的程式縮成 2 條、16×16×11 的卷積縮成 8 個乘加；CI 每晚用日期當種子跑 10 分鐘；覆蓋率有下限（[spec/coverage_floor.toml](spec/coverage_floor.toml)），低於它就紅 |
| CPU 五級管線（週期模型） | 完成（Phase 8，[phase08.md](phase08.md)）：時序規格 1.1（[docs/cpu-timing-spec.md](docs/cpu-timing-spec.md)），19 個手畫的例子每一格都和公式相同（Step 31、34）。`bitexact run <elf> --cpu-model=pipeline [--no-forwarding] [--branch-predictor=none\|bht\|btb] [--pipeline-view A:B]` 印週期數、CPI、停頓的原因、猜錯幾次與管線圖（Step 32–34）；6 支 C 程式與 100 支隨機程式，C++ 逐週期的模型和 `scripts/golden/pipeline.py` 的公式每一個數字都相同。三支 -O2 程式的 CPI：沒有 forwarding 1.74–2.20、有 1.33–1.52、加上 BHT 與 BTB 1.15–1.25（`scripts/report_cpi.py`）。只有 C++ 的時序模型，沒有 CPU 的 RTL |
| 計時器中斷、FreeRTOS | 完成（Phase 9，[phase09.md](phase09.md)）：CLINT 完成（Step 35）——`mtime`、`mtimecmp`、`msip`（位址和 Spike 相同）、三種中斷與優先序、`time`／`timeh`；`wfi` 真的停住，停住的步不退休、裝置照走。NPU 的驅動改成不會睡死的等法。最小的工作切換完成（Step 36，`fw/minirtos/`）：固定時間片、兩個工作輪流；FreeRTOS V11.3.3 移植完成（Step 37，`fw/rtos/`），核心不修改；NPU 的推論是其中一個工作（Step 38），等的時候讓出 CPU，結果與三種 NPU 模型都相同 |
| SystemC／TLM | 完成（Phase 10，[phase10.md](phase10.md)）：SystemC 接進建置（Step 39，`tlm/`，執行檔 `bitexact-tlm`）：延遲線和 RTL 逐週期相同；照事件走的計時器。TLM 平台（Step 40，`bitexact-tlm run`）：核心、匯流排、RAM、console、tohost 用 TLM-2.0 接起來，73 支程式的逐指令紀錄和 `bitexact run` 相同，速度約七分之一。NPU、CLINT、中斷也接上了（Step 41），10 支韌體的逐指令紀錄相同；`--quantum Q` 讓核心先跑 Q 步再對時，Q = 100 時快 4 倍、答案不變。`--bus=at`（Step 42，[docs/bus-spec.md](docs/bus-spec.md)）模擬核心與 NPU 的 DMA 搶匯流排，手算的時間軸逐筆相同 |
| QEMU 裡的 NPU、RISC-V Linux 驅動 | Phase 11、12 完成（[phase11.md](phase11.md)、[phase12.md](phase12.md)）：從原始碼建 QEMU 11.2.0，裡面有第一個自己寫的裝置 `tohost`（Step 43）。板子 `-M bitexact` 的位址和模擬器相同，沒用到 NPU 的韌體不改就能跑（Step 44，`scripts/run_qemu.sh <elf>`）：官方測試 67 支有 66 支結果相同，C 程式、`two_tasks`、FreeRTOS 的輸出與結束碼都相同。NPU 的外殼（Step 45）：同一份 C++ 模型編成 `libbitexact_npu.so`，經一層 C 介面（[c_api.h](include/bitexact/npu/c_api.h)）裝進板子，暫存器、存取錯誤、重設、中斷線和模型逐次相同。Step 46 接上 DMA、時間與中斷：100 張影像的答案和 NumPy 相同、NPU 260900 個週期和模擬器相同（`scripts/run_qemu.sh build/dev/fw/npu_demo_irq.elf`）。Step 47：在 QEMU 的 `virt` 板子上開一個自己建的最小 Linux（6.18.71，17 項設定），跑自己寫的 init，約半秒開機到關機（`scripts/run_linux.sh`）。Step 48：`virt` 板子接上同一個 NPU（`-M virt,npu-lib=…`），核心模組 `bitexact_npu.ko` 照裝置樹找到它、讀出 ID 與版本；另外建一份開了 KASAN、kmemleak、lockdep 的核心，故意寫錯一個位元組，腳本指得出是哪一行。Step 49：驅動自己配 NPU 搆得到的記憶體、睡著等中斷；載入時加 `selftest=1000`，小 CNN 的七層輪流跑 1000 次，輸出和 NumPy 逐位元相同、中斷剛好 1000 次；NPU 不回應時會放棄、重設，下一層照常。Step 50：規格 1.4 替 NPU 加上 DMA 視窗，寫錯的層紀錄寫不到緩衝區外面。Step 51：`/dev/bitexact-npu`，一般程式開檔、直接寫進 NPU 看得到的記憶體、送出一層（[docs/npu-uapi.md](docs/npu-uapi.md)）。Step 52：一般的 C++ 程式 `bxnpu_run` 在 Linux 上跑完 300 張影像，2100 層和 NumPy、功能模型逐位元相同，答對 287 張、782700 個週期（`scripts/build_linux_apps.sh`）。Step 53：先來先做的隊伍；四顆 CPU、8 支程式同時用、隨機殺掉 1000 支、NPU 卡住，沒有一層算錯，也沒有漏掉記憶體。Step 54：DMA 視窗的檢查做進 RTL，電路自己擋住視窗外的讀寫，週期數不變 |
| 合成：面積與時脈 | 完成（Phase 13，[phase13.md](phase13.md)）：用 Yosys、OpenSTA 與 SkyWater 130 奈米的元件庫合成 RTL（Step 55），運算邏輯 0.79 mm²，最高時脈約 14 MHz，卡在一個週期做完的平均池化除法與再量化。Step 56（規格 1.5）把這兩段切成好幾個週期：最高時脈約 64 MHz（典型條件、沒有算拉線），運算邏輯 0.74 mm²，小 CNN 一張從 2,453 變成 2,556 個週期，時間從 172 µs 變成 40 µs，答案逐位元不變。Step 57（規格 1.6）再把池化、讀輸入、再量化三條一起切短：約 91 MHz，運算邏輯 0.75 mm²，一張 2,572 個週期、28 µs。Step 58（規格 1.7）把緩衝區與累加器從「只能用正反器堆」改成真的 SRAM 做得到的讀寫：面積 44 → 8.4 mm²，一張 2,609 個週期、26 µs，約 100 MHz；面積是現成 SRAM 版圖的大小，時脈則建立在「SRAM 在下降緣之後 3 ns 出值」的假設上。合成出來的網表跑過整層測試，答案與週期和 RTL 相同 |

`bitexact run <elf> [--max-insns N]` 載入 ELF、跑到程式寫 `tohost` 為止：結束碼 0 = 通過，1 = 失敗或逾時（印出第幾項，以及第一次與最後一次 trap），2 = 載不進來或用法錯誤。`scripts/run_riscv_tests.sh --bitexact build/dev/bitexact` 建出並跑完整套官方測試。加上 `--trace FILE` 會每條退休的指令寫一行紀錄（格式和 Spike 的 `--log-commits` 相同）；`scripts/diff_spike.sh --bitexact build/dev/bitexact <elf>...` 讓兩邊各跑一次、逐指令比對，指出第一個不同的地方。`scripts/run_random.sh --bitexact build/dev/bitexact --count C --seed S` 產生 C 支隨機程式、每一支都這樣比；有不同時印出種子與重現的指令，程式和兩邊的紀錄留在 `build/random-fail/`。`scripts/run_isa_coverage.sh --bitexact build/dev/bitexact` 列出規格的哪些情況發生過、還缺哪些；`scripts/code_coverage.sh` 量程式碼覆蓋率（要 `gcovr`）。

程式寫到 console（位址 0x10000000，和 Spike 的 UART 相同）的字元印到 stdout，`bitexact run` 自己的 PASS／FAIL 印到 stderr。韌體在 `fw/`（啟動碼、連結腳本、最小的印字函式庫、三支 C 程式、NPU 的驅動與示範程式），隨主建置一起建出 `build/dev/fw/*.elf` 和 x86 版 `host_*`；`scripts/run_fw_apps.sh --bitexact build/dev/bitexact --fw-dir build/dev/fw` 做三方比對。`bitexact run build/dev/fw/npu_demo_irq.elf --max-insns 30000000` 用中斷跑完 100 張（`npu_demo_poll.elf` 是輪詢版），`tests/test_npu_fw.sh build/dev/bitexact build/dev/fw` 和 `scripts/npu_fw_reference.py` 算的標準答案逐行比對。

NPU 功能模型：`bitexact npu-run models/tiny_cnn.bin models/test_inputs.bin [--count N] [--dump FILE]` 讀量化模型（格式見 [docs/model-format.md](docs/model-format.md)），每張影像跑完整個網路，印出答對幾張；`--dump` 寫出每張、每層的輸出與累加器，`scripts/e2e_compare.py <模型> <影像> <傾印>` 和 NumPy 參考實作逐層比對，指出第一個不同的影像、層與座標。加上 `--npu-model=cycle` 改用架構模型跑、`--npu-model=rtl` 改用 RTL 跑，答案不變，另外印出每張的週期數、外部記憶體流量與每一層的塊數、計算、搬運、等待、總週期、整層利用率；`--npu-buffers=I,W,O` 改緩衝區大小（放不下就切塊），`--csv FILE` 寫出每一層的統計。`scripts/report_npu.py <模型> --bitexact build/dev/bitexact --images <影像>` 照規格的公式算每一層，和 C++ 比。`--explain I,L,Y,X,C` 印出第 I 張、第 L 層、輸出座標 (Y, X, C) 怎麼算出來：每一項乘積與累加、bias、再量化、加 zero point、夾住，旁邊附上模型實際算出的值；配 `--npu-model=rtl --wave FILE` 另外把第 L 層錄成 FST 波形。

RTL 的波形：`BITEXACT_WAVES=/tmp/waves build/dev/test/rtl/bitexact_rtl_tests` 讓每個測試各錄一個 FST 檔，用 `gtkwave` 打開，或用 `scripts/wave_table.py` 印成一個週期一行的表。不想裝 Verilator、只要模擬器時，建置加 `-DBITEXACT_RTL=OFF`。

量速度：`bitexact run <elf> --stats` 多印指令數、秒數、MIPS 與解碼快取的命中次數；`scripts/bench.sh --bitexact build/rel/bitexact --fw-dir build/rel/fw` 用固定的程式跑 5 次取中位數（要用 Release 建置：`cmake -S . -B build/rel -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo`）。`--no-decode-cache` 關掉解碼快取。

## 建置與測試

新機器先照 [docs/setup.md](docs/setup.md) 裝好工具，然後在 repo 根目錄：

```bash
scripts/check_host_env.sh        # 環境檢查：每一項 PASS / FAIL / WARN
scripts/regress.sh               # 一鍵回歸（完整版，本機約 15 分鐘）：58 項
scripts/regress.sh --quick       # 快速版（開 PR 時）：只用 GCC 建一次，略過回歸腳本本身的兩支慢測試，約 3 分鐘
scripts/regress.sh --only build-gcc,e2e-cnn   # 只跑列出的項目（要自己列出依賴的 build-gcc）
scripts/regress.sh --group qemu  # Phase 11 的 8 項（第一次會從原始碼建 QEMU，約 2 分鐘）；--group all 三組都跑
scripts/regress.sh --group linux # Phase 12 的 9 項，加上建 QEMU（第一次另外建兩份核心，約 3 分鐘）
```

`regress.sh` 的結束碼：0 = 全過、1 = 有項目沒過、2 = 無法量測（工具不在）或用法錯誤。
每一項印一行；有項目沒過時，印出 log 的最後幾行，再由 `scripts/locate_failure.py` 自動指出最小的出錯位置（「定位：」那一行：哪一條指令和 Spike 分歧、哪一張影像哪一層哪個座標、錯在乘加還是再量化、韌體收到哪個錯誤碼）。最後一張總表列出每一項的結果、秒數與定位。每一項的完整輸出在 `build/regress-logs/`。
CI（`.github/workflows/ci.yml`）跑的是同一支腳本：push 與 PR 跑 `--quick`，每晚與手動觸發跑完整版。目前完整版 59 項；QEMU 的 8 項、Linux 的 9 項各在另一個 job 同時跑。

### 每一項在驗什麼

| 項目 | 驗什麼 |
|---|---|
| env-check-tests、line-endings、book | 環境檢查腳本本身；所有檔案是 LF；教學書的連結、節錄、圖與重建結果 |
| decode-vectors、golden-quant、golden-conv、golden-layers、golden-model | 解碼器與量化、卷積、各層的向量檔是最新的；NumPy 參考實作本身的測試 |
| compare-tensors-tests、export-model-tests、report-npu-tests、locate-tests、model-reproducible、gen-regs-tests、synth-tests | 比對、匯出、週期公式、自動定位這些工具本身；入庫的模型可以重新產生；暫存器標頭和描述檔一致 |
| build-gcc、unit-gcc、build-clang、unit-clang | 兩個編譯器各建一次（Debug + ASan/UBSan、警告當錯誤），跑全部單元測試（`--quick` 只有 GCC；GCC 的 RTL 測試另外算在 rtl-unit） |
| tlm-run | TLM 平台跑 67 支官方測試與 6 支 C 程式：輸出、結束碼、逐指令紀錄都和原本的模擬器逐位元組相同 |
| tlm-fw | 10 支韌體（NPU、計時器、FreeRTOS）在 TLM 平台上：每一步對時就和原本逐指令相同；先跑 10、100、1000 步再對時，答案相同 |
| tlm-at | 核心與 DMA 搶匯流排：沒有人搶時和原本逐指令相同；兩種仲裁、三種寬度下答案不變，NPU 週期 = 公式 + 等待 |
| tlm-unit | SystemC：延遲線和規格、RTL 逐週期相同，程序的順序不影響結果；計時器的時間 |
| rtl-lint、rtl-unit | RTL：每個模組各當一次頂層，Verilator 的警告全開；單元測試逐週期和標準答案比 |
| runner-tests、riscv-tests | 官方 riscv-tests（rv32ui、rv32um、rv32mi）與跑它的腳本 |
| diff-trace-tests、diff-spike-tests、spike-diff | 和 Spike 逐指令比對：工具本身，以及官方測試、乘除法掃描、console、自我改寫、C 程式 |
| fw-apps-tests、fw-apps、bench-tests | C 程式在模擬器、x86、Spike 上的輸出相同；量速度的工具 |
| npu-run-tests、e2e-cnn | NPU 功能模型：小 CNN 300 張 × 7 層和 NumPy 逐位元相同 |
| cycle-vs-functional、e2e-cycle | 架構模型和功能模型、NumPy 逐位元相同；週期與流量照規格的公式（含縮小的緩衝區） |
| npu-fw | 韌體經驅動與中斷跑完 100 張，每層檢查碼與預測和功能模型相同；純 CPU 部分和 Spike 相同 |
| npu-rtos | FreeRTOS 上跑完 100 張（NPU 的功能、架構、RTL 三種模型），檢查碼不變、背景工作有進度；NPU 沒回應時逾時 |
| freertos | FreeRTOS 上兩個工作與一個佇列，資料完整、時間正確；堆疊用爆、assert 失敗、存取錯誤都說得出原因；和 Spike 的輸出相同 |
| minirtos | 兩個工作輪流跑：檢查迴圈的每一條指令都被打斷過，暫存器不變；少存任何一個都說得出是誰；和 Spike 的結果相同 |
| regress-self-test、regress-locate-tests | 回歸腳本本身：結束碼的契約；五種突變（指令、再量化、MAC 時序、韌體的暫存器位址、RTL 的 `<=` 寫成 `=`）都被抓到而且定位正確（`--quick` 略過） |
| qemu-build-tests、qemu-build、qemu-unit（`--group qemu`） | QEMU 的建置腳本本身（用假的 QEMU repo 跑完整個流程）；真的建一份（已經是現在的原始碼就馬上結束）；自己寫的裝置，經 qtest 直接讀寫位址 |
| qemu-host-build、qemu-board | 建模擬器與韌體（不要 RTL、SystemC）；同一個 ELF 在 QEMU 的板子上和在模擬器上的輸出、結束碼相同，不同的都有理由 |
| qemu-npu-regs | 2 萬次隨機的暫存器讀寫，QEMU 裡的 NPU 和 C 介面的值、中斷線逐次相同；不對的函式庫會被擋下 |
| qemu-npu-random | 1000 個隨機層在 QEMU 裡算：輸出和 NumPy 逐位元相同；做完前 1 奈秒還是 BUSY、輸出區沒動過；重設、位址不對的情境 |
| qemu-fw | 六支用到 NPU 的韌體不改就能跑。推論的四支：檢查碼與預測和 NumPy 相同；六支（含兩支故意出錯的）的輸出、NPU 週期、中斷次數、結束碼都和模擬器相同 |
| linux-build-tests、linux-build（`--group linux`） | 核心的建置腳本本身（用假的核心 repo）；真的建兩份（平常的與會抓錯的；設定沒改就馬上結束），設定檔的每一項都要還在 |
| linux-host-build | 給 QEMU 載入的 NPU 模型；不需要裸機的 RISC-V 編譯器 |
| linux-boot | 在 `virt` 板子上開機、跑 init 與一般程式、關機；程式沒過、核心 panic、卡住、映像壞掉時，結束碼是 1 而且說得出停在哪裡 |
| linux-probe | 兩份核心各跑一遍：找到 NPU、讀出 ID，重複載入 100 次沒有漏掉記憶體，ID 不對就不接手；故意寫錯的驅動，KASAN、kmemleak、sparse 各自抓得到 |
| linux-selftest | 驅動載入時自己跑：六種層的輸出、形狀、週期和 NumPy 與規格的公式相同，1000 層剛好 1000 次中斷；NPU 不回應、4 GiB 的記憶體、規格允許的最慢一層、在中斷裡睡覺、忘了還緩衝區；輸出超出緩衝區任何一端一個位元組都被 NPU 拒絕 |
| linux-uapi | 一般程式經 `/dev/bitexact-npu` 送出一層：[docs/npu-uapi.md](docs/npu-uapi.md) 的每一條各一項檢查（59 項，兩份核心都跑）、兩支程式同時各 1000 層、隨機參數 10 萬組、開到記憶體不夠、排隊時收到訊號 |
| linux-cnn | 一般的 Linux 程式跑完小 CNN：300 張的每層檢查碼、預測、週期和 NumPy、規格的公式相同；`--check` 時 2100 層和功能模型相同；模型檔壞掉、沒有 NPU、故意接錯時說得出原因 |
| linux-stress | 8 支程式同時用一個 NPU：每一層都對、先來先做；隨機的時刻殺掉 1000 支、NPU 卡住時，其他程式不受影響；一顆與四顆 CPU、兩份核心；另外 1000 個隨機層和 NumPy 相同。每晚換種子、殺四千多支 |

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
rtl/         NPU 的 RTL（SystemVerilog，Phase 6）
tlm/         SystemC／TLM 平台（Phase 10）
test/        GoogleTest 單元測試（test/rtl/ 是 RTL 的，test/tlm/ 是 SystemC 的）
fw/          RV32 韌體與啟動碼（Phase 2、5）
scripts/     環境、回歸、差分比對、向量產生、NumPy 參考實作、訓練與量化
tests/       scripts/ 自己的測試
qemu/        編進 QEMU 的裝置與板子（Phase 11；GPL-2.0-or-later）
syn/         合成用的檔案：記憶體的模型與量好的大小、網表的外殼（Phase 13）
linux/       RISC-V Linux 的核心設定、第一支程式 init、NPU 的驅動（Phase 12）
models/      入庫的小 CNN（浮點權重、int8 模型、測試影像，Step 13）
third_party/ riscv-tests（Step 6）、FreeRTOS-Kernel（Step 37）：都是 submodule
docs/        setup、planning-review、baseline、教學章
```

## 驗收紀錄

每一步的驗收數字與踩坑記在 [docs/baseline.md](docs/baseline.md)（append-only），
版本查證與決策記在 [docs/planning-review.md](docs/planning-review.md)。

## 授權

自己寫的部分是 [MIT](LICENSE)，下面四處例外：

| 哪裡 | 授權 |
|---|---|
| [qemu/](qemu/README.md) | GPL-2.0-or-later（全文在 [qemu/LICENSE](qemu/LICENSE)）：會和 QEMU 編成同一支程式 |
| [linux/driver/](linux/driver/npu_main.c) | GPL-2.0-only（全文在 [linux/driver/LICENSE](linux/driver/LICENSE)）：載入後是 Linux 核心的一部分 |
| [linux/uapi/](linux/uapi/bitexact_npu.h) | 二選一：GPL-2.0-only WITH Linux-syscall-note，或 MIT（同整個 repo）：一般程式 include 它，不會因此變成 GPL |
| `third_party/` 的兩個 submodule | 各照原本的：riscv-tests 是 BSD-3-Clause，FreeRTOS-Kernel 是 MIT。不修改，也沒有把原始碼複製進來 |
| `models/test_inputs.bin` 的影像 | 取自 UCI 的手寫數字資料集，CC BY 4.0，出處見 [models/README.md](models/README.md) |
