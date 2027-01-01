# 規劃查證：版本來源、決策記錄與後備方案

規則（ROADMAP 工作流程第 1 條）：寫進文件的版本號要標查證時點與來源；
訓練資料裡的版本知識一律當過期。每個 Step 開工當天重查，在這份文件追加。

## 2026-12-19 查證（Step 1）

查證機器：Claude 的雲端開發機（Ubuntu 24.04.5 LTS，x86_64）。
「來源」欄的 `apt-cache policy` 指 Ubuntu noble 官方套件庫當天的候選版本，
`git ls-remote`／`git log` 指上游 GitHub repo 當天的狀態。

| 項目 | 版本（2026-12 時點） | 來源 |
|---|---|---|
| Ubuntu | 24.04.5 LTS | `lsb_release -ds` |
| GCC / G++ | 13.3.0（`g++ 4:13.2.0-7ubuntu1` 套件） | `gcc --version`、`dpkg -l g++` |
| clang | 18.1.3 | `clang --version` |
| CMake | 3.28.3 | `cmake --version`、`dpkg -l cmake` |
| Ninja | 1.11.1 | `ninja --version` |
| GoogleTest | 1.14.0（`libgtest-dev 1.14.0-1`） | `apt-cache policy libgtest-dev`、`pkg-config --modversion gtest` |
| RISC-V 交叉編譯器 | GCC 13.2.0（`gcc-riscv64-unknown-elf 13.2.0-11ubuntu1+12`） | `apt-cache policy`、`riscv64-unknown-elf-gcc --version` |
| RISC-V binutils | 2.42（`binutils-riscv64-unknown-elf 2.42-1ubuntu1+6`） | `apt-cache policy` |
| picolibc（RV32 C 函式庫） | 1.8.6（`picolibc-riscv64-unknown-elf 1.8.6-2`） | `apt-cache policy` |
| device-tree-compiler | 1.7.0 | `dtc --version` |
| QEMU | 8.2.2（`qemu-system-misc 1:8.2.2+ds-0ubuntu1.20`） | `qemu-system-riscv32 --version` |
| Spike | `riscv-isa-sim` @ `54903acfd2d03341609eda9ceb103e01ccc0ec0b`（2026-12-18），自稱 1.1.1-dev | GitHub master 當天的最新 commit |
| riscv-tests | @ `d11abcf43810c3f3abcb3e033d4b7de165cd07e7`（2026-12-18） | GitHub master 當天的最新 commit；子模組 `env` @ `6de71edb` |
| Python | 本機 3.13.18（見下方「這台機器的偏差」）；apt 的 `python3` 是 3.12.3 | `python3 --version`、`dpkg -l python3` |
| NumPy | 本機 2.5.3（pip）；apt 的 `python3-numpy` 待 CI 實跑確認 | `python3 -c 'import numpy'` |

GitHub Actions `ubuntu-24.04` runner 的實際版本：Step 2 的 CI 會跑同一支
`check_host_env.sh`，以那次 CI 的輸出為準追加到這裡（比讀映像說明文件更直接）。

### 實測確認的事

- **交叉編譯器編得出 RV32**：`riscv64-unknown-elf-gcc -march=rv32im -mabi=ilp32 -nostdlib` 編一個 `.S`，
  `readelf -h` 顯示 `Class: ELF32`、`Machine: RISC-V`。`check_host_env.sh` 每次都實際編一次，不是只看指令在不在。
- **libgcc 有 rv32im/ilp32 版**：`-print-libgcc-file-name` → `/usr/lib/gcc/riscv64-unknown-elf/13.2.0/rv32im/ilp32/libgcc.a`。
- **RV32 的 C 函式庫**：`gcc-riscv64-unknown-elf` 本身**沒有** C 函式庫（`#include <string.h>` 找不到）。
  `picolibc-riscv64-unknown-elf` 有 `rv32im/ilp32` 的 multilib，用 `--specs=picolibc.specs` 可以連結，
  但 `printf` 要求程式自己定義 `stdout`。→ 對 Step 9 的影響見決策 D4。
- **Spike 的 `--log-commits` 格式**（`spike --isa=rv32im --log-commits rv32ui-p-add`，輸出在 stderr）：

  ```text
  core   0: 3 0x00001000 (0x00000297) x5  0x00001000
  core   0: 3 0x0000100c (0x0182a283) x5  0x80000000 mem 0x00001018
  core   0: 3 0x00001010 (0x00028067)
  core   0: 3 0x80000050 (0x00000093) x1  0x00000000
  ```

  欄位：hart 編號、特權模式（3 = M）、PC、指令字、寫入的暫存器與值、記憶體存取位址（載入只印位址，
  儲存另印值）。**Spike 先跑一段位於 `0x1000` 的 boot ROM**，才跳到 ELF 入口 `0x80000000`；
  Step 7 的比對要從入口點之後開始。寫入 `x0` 的指令也會印（例如 `x0 0x00000000`）。
- **riscv-tests 的 RV32 建置**：`make -C isa XLEN=32` 預設也會建 `-v-`（虛擬記憶體版）而失敗
  （需要 C 標頭）。Step 6 只建 `-p-` 的目標（`rv32ui-p-*`、`rv32mi-p-*`、`rv32um-p-*`）。
  rv32ui 用 `-march=rv32g -mabi=ilp32` 編譯（不含 C 擴充）。
- **Spike 的建置**：`configure` 預設要 Boost.Asio，Ubuntu 只裝 `libboost-regex-dev` 時會失敗
  （「Could not find a version of the Boost::Asio library!」）。加 `--without-boost --without-boost-asio
  --without-boost-regex` 可以建置，只失去遠端除錯（`--rbb-port`）。另外 `berkeley-softfloat-3`
  是 submodule，少了它 `make` 找不到 `softfloat.h`。兩件事都寫進 `scripts/build_spike.sh`。

### 這台機器的偏差

- 查證用的雲端機的 `python3` 是 3.13.18、NumPy 2.5.3（不是 apt 套件）。apt 的 `python3` 是 3.12.3。
  `check_host_env.sh` 的門檻是 Python ≥ 3.10、NumPy ≥ 1.24，兩邊都過。
  若之後 NumPy 版本差異影響結果（例如捨入函式的行為），在對應 Step 記下並以 CI 的 apt 版為準。

### 授權

- riscv-tests：BSD 3-Clause（Regents of the University of California）。只當作測試輸入，不修改。
- Spike：BSD 3-Clause。只建置成執行檔當參考答案，不複製程式碼進本 repo。

## 決策記錄

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D1 | 工具鏈全用 Ubuntu 24.04 apt 套件，不另裝 xPack | 新機器與 CI 都一行 `apt-get install`；版本由發行版釘住 | apt 版缺功能時改用 xPack 並釘版本 |
| D2 | GoogleTest 用 apt 的 `libgtest-dev`（1.14.0），CMake 以 `find_package(GTest)` 找 | 建置時不需要網路；CI runner 用同一個 apt 版本 | `FetchContent` 釘 tag `v1.14.0` |
| D3 | Spike 用 `scripts/build_spike.sh` 建置釘住的 commit；riscv-tests 用 git submodule（Step 6） | Spike 要編譯、裝到 prefix，submodule 解決不了安裝；riscv-tests 只是原始碼，submodule 最直接 | riscv-tests 也改成腳本抓 |
| D4 | Step 9 的 C 程式照 ROADMAP 用自寫的最小啟動碼與輸出函式，不用 picolibc | 交叉編譯器本身沒有 C 函式庫；自寫的部分少、行為完全掌握 | picolibc（已裝、有 rv32im 版） |
| D5 | Spike 建置不用 Boost | 只失去遠端除錯；少裝套件、configure 不會因 Boost 版本失敗 | 需要時裝 `libboost-system-dev` 並拿掉旗標 |
| D6 | QEMU 不在時只 WARN | ROADMAP 定位為第二參考；Step 7 明確不和 QEMU 逐指令比對 | — |

## 2026-12-19 查證（Step 2）

### GitHub Actions `ubuntu-24.04` runner 的實際版本

來源：PR #2 第一次 CI 的 `scripts/check_host_env.sh` 輸出（run 50509920371）。

| 項目 | runner | 這台開發機 | 備註 |
|---|---|---|---|
| Ubuntu | 24.04.5 LTS | 24.04.5 LTS | 相同 |
| GCC / clang | 13.3.0 / 18.1.3 | 13.3.0 / 18.1.3 | 相同（apt） |
| CMake | 3.31.6 | 3.28.3 | runner 映像預裝的較新版，排在 apt 之前 |
| Ninja | 1.13.2 | 1.11.1 | 同上 |
| git | 2.56.1 | 2.43.0 | 同上 |
| GoogleTest | 1.14.0 | 1.14.0 | 相同（apt） |
| RISC-V GCC / binutils | 13.2.0 / 2.42 | 13.2.0 / 2.42 | 相同（apt） |
| Spike | `54903acfd2` | `54903acfd2` | 相同（同一支建置腳本） |
| Python / NumPy | 3.12.3 / 1.26.4 | 3.13.18 / 2.5.3 | runner 是 apt 版；開發機的偏差見上一節 |

CMake、Ninja、git 版本不同不影響建置結果（`check_host_env.sh` 的門檻是 CMake ≥ 3.22、Ninja ≥ 1.10）。
若之後出現只在一邊重現的差異，先看這張表。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D7 | clang 的 sanitizer runtime 用 apt 的 `libclang-rt-18-dev` | Ubuntu 24.04 把它從 `clang` 拆出來；沒裝時 clang 的 Debug 建置在連結時失敗 | 不開 clang 的 sanitizer（不採用） |
| D8 | CI 的 checkout 用 `fetch-depth: 0` | 教學書的節錄用 `git show <commit>` 取釘住的版本；預設的淺層 clone 裡沒有那些 commit | 只在 CI 跳過教學書檢查（不採用：本機與 CI 要跑同一套） |
| D9 | `.clang-format` 設 `ReflowComments: false` | clang-format 以位元組算行寬，中文一字三位元組，中文註解會被拆行 | — |

## 2026-12-19 查證（Step 3）

同一天開工，工具版本與 Step 1、2 的查證相同（本機 `scripts/check_host_env.sh` 全過）。
這一步新依賴的是 binutils 的反組譯格式：`objdump -M numeric,no-aliases`（binutils 2.42）把暫存器印成 `xN`、
不用虛擬指令；分支與跳躍的目標印成絕對位址；認得的 CSR 印名稱（名稱 → 位址的表在 `scripts/gen_decode_vectors.py`，照特權規格的 CSR 表）。
升級 binutils 時要重產向量表；回歸的 `decode-vectors` 會在格式改變時紅。

## 2026-12-19 查證（Step 4）

同一天開工，工具版本與前幾步相同（本機 `scripts/check_host_env.sh` 全過）。
這一步新用到 `riscv64-unknown-elf-objcopy`（binutils 2.42）把 ELF 轉成純二進位，環境檢查與回歸腳本都加上它。

查證了一件規格允許兩種做法的事：未對齊的載入／儲存。非特權規格允許硬體自己處理，也允許回報例外；
Spike（`54903acfd2`）預設回報 `trap_load_address_misaligned`，`tval` 為出錯的位址。
本模型照 Spike：cause 4／6、tval = 位址，Step 6 跑官方測試、Step 7 和 Spike 逐指令比對時才對得上。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D10 | `.clang-format` 設 `AllowShortCaseLabelsOnASingleLine: true` | `Hart::step()` 的大 switch 一行一個 case，才能和指令表對照；Google 風格預設會把每個 case 拆成三行 | — |
| D11 | 未對齊的載入／儲存回報例外，不在模型裡拆成多次存取 | 和 Spike 預設一致，差分比對時不需要額外設定 | 之後若要支援，加一個選項並在 Spike 端用對應的設定 |

## 2026-12-19 查證（Step 5）

工具版本與前幾步相同。這一步的「規格」除了特權規格，還讀了兩份原始碼：

- riscv-tests 的 `env/p/riscv_test.h`（riscv-test-env `6de71edb14`）：開機程式碰 satp、PMP、mnstatus、medeleg、mideleg 之前都先把 mtvec 指到下一行，這些 CSR 不存在也沒關係；但 `DELEGATE_NO_TRAPS` 的 `csrwi mie, 0` 在改 mtvec 之前，所以 mie 一定要存在。ROADMAP 的清單沒有 mie，照原始碼補上。
- Spike `54903acfd2` 的 `riscv/execute.cc`：mcycle 與 minstret 都照退休的指令數加（「Model a hart whose CPI is 1」），被寫入的計數器那一次不加。本模型照做。

Spike 預設支援 S、U-mode；Step 7 逐指令比對時要用 `--priv=m`，mstatus 的 MPP 等欄位才會和本模型一致。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D12 | mtvec 只支援 direct 模式（寫入時低 2 位元清成 0） | 這一步只有例外，例外一律跳 BASE；riscv-tests 寫的 mtvec 都是對齊的位址 | Step 18 做中斷時若需要 vectored，再讓 MODE = 1 存得住 |
| D13 | tohost 只接受對齊的 32 位元讀寫，其他大小回報存取錯誤 | riscv-tests 只用 `sw`；不猜部分寫入的意思，出錯時馬上看得到 | 遇到用 `sd` 或 `sb` 寫 tohost 的程式再擴充 |

## 2026-12-20 查證（Step 6）

工具版本與前幾步相同。這一步新用到 `make`（4.0 以上）、`riscv64-unknown-elf-nm`、`riscv64-unknown-elf-strip`，環境檢查與回歸腳本都加上它們。

- riscv-tests 加成 submodule，釘在 `d11abcf`（env 子模組 `6de71edb14`）。`isa/Makefile` 用 `XLEN=32`、`RISCV_PREFIX=riscv64-unknown-elf-` 就能建 RV32；在 `build/riscv-tests` 用 `make -f <子模組>/isa/Makefile src_dir=…` 建，子模組目錄保持乾淨。
- 讀了 `isa/rv32ui/ma_data.S`：它檢查非對齊讀寫的**值**，只有硬體直接支援時會過。Spike 預設同樣失敗（tohost = 668），加 `zicclsm` 才過。所以 D11 不改，這一項在腳本裡列為略過。
- 讀了 `isa/rv64mi/zicntr.S`、`pmpaddr.S`、`breakpoint.S`（rv32mi 直接引用 rv64mi 的原始碼）：前兩個要求 CSR 存在，第三個會讀 tdata1 的 type 決定要不要跳過。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D14 | cycle、instret（含高半部）做成 mcycle、minstret 的唯讀別名；time 先不做 | `zicntr` 只讀這兩組；time 需要計時器，等 Step 18 的 CLINT | Step 18 加 mtime 時把 time／timeh 接上 |
| D15 | PMP 的 CSR（pmpcfg0–3、pmpaddr0–15）只儲存、不檢查權限；鎖定位元 L 固定 0；R = 0 時清掉 W | 只有 M-mode 而且沒有鎖定的項目時，PMP 不限制任何存取，存住值就符合規格；保留的 R=0／W=1 組合不能存 | 之後若加 U-mode 或要模擬鎖定，再做權限檢查 |
| D16 | debug trigger（Sdtrig）只做最小形式：tselect 只能是 0、tdata1／tdata2 讀 0、寫入忽略 | tdata1 的 type = 0 表示「沒有 trigger」，`breakpoint` 測試看到就跳過；不需要真正的斷點 | 需要硬體斷點時再實作 mcontrol |

## 2026-12-20 查證（Step 7）

工具版本與前幾步相同。這一步新用到 `riscv64-unknown-elf-readelf`（讀 ELF 的入口位址）與 `timeout`（coreutils），環境檢查與回歸腳本都加上。

- Spike `--log-commits` 的格式（讀 `riscv/execute.cc` 與實際輸出）：每條退休的指令一行，`core   0: <特權> 0x<pc> (0x<指令>)`，後面依序是暫存器寫入（`x%-2d 0x…`）、CSR 寫入（`c<十進位位址>_<名字> 0x…`）、記憶體（讀只印位址、寫印位址與照寬度的值）。發生例外的指令不印，寫 x0 不印。印到 stderr。
- 讀 `riscv/csr_init.cc`：`--triggers=0` 時 tdata1、tdata2 是常數 0、沒有 tcontrol；mcountinhibit 的遮罩是 counteren 遮罩去掉 TM，沒有 Zihpm 時只剩 CY、IR；RV32 一定有 mstatush。讀 `riscv/processor.cc`、`insns/mret.h`：mret 會寫 mstatush（所以紀錄裡會印）。
- Spike 的 marchid 是 5：RISC-V 國際組織的 marchid 登記表裡 5 是 Spike。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D17 | 和 Spike 比對時用 `--isa=rv32i_zicsr_zicntr --priv=m --triggers=0` | 和本模型實作的範圍一致：只有 M-mode、有 cycle／instret、沒有 debug trigger（D16）。Step 8 加 M 擴充時改成 `rv32im_…` | 之後要做 trigger 時拿掉 `--triggers=0`，實作 mcontrol 與 tcontrol |
| D18 | 補上 mstatush（欄位全部固定 0）與 mcountinhibit（CY、IR；一條指令開始時取樣） | 第一次比對發現 Spike 有、我們沒有；mstatush 是 RV32 規格要求的，mcountinhibit 是特權規格的標準 CSR | — |
| D19 | 比對時不比兩種 CSR 的讀值：計數器（cycle、instret、mcycle、minstret 與高半部）、實作的身分（mvendorid、marchid、mimpid）；`csrw`／`csrwi` 寫進去的值照樣比，`csrs`／`csrc` 由舊值算出、不比 | 計數器差在 Spike 的開機 ROM，和指令對錯無關；ID 是各實作自己的編號，模型不能冒用 Spike 的。計數規則由單元測試負責 | 若之後要比計數器，讓本模型也從一樣的開機 ROM 開始 |

## 2026-12-20 查證（Step 8）

工具版本與前幾步相同。

- 讀非特權規格 M 擴充一章：8 條指令都是 OP、funct7 = 0000001；除以 0 與有號溢位不例外，結果照「Semantics for division by zero and division overflow」那張表；DIV／REM 向 0 取整。
- 交叉組譯器 `-march=rv32im_zicsr_zifencei` 認得 8 條指令，objdump `-M numeric,no-aliases` 印的助憶符和規格相同，解碼向量照舊從組譯器產生。
- Spike 用 `--isa=rv32im_zicsr_zicntr`（D17 的後半）；官方 rv32um-p 的 8 個測試在 Spike 上都通過。
- 這一步沒有新的決策：特殊情形是規格定義，不是選擇。

## 2026-12-20 查證（Step 9）

工具版本與前幾步相同（交叉編譯器 riscv64-unknown-elf-gcc 13.2.0）。

- 讀 Spike 的 `riscv/ns16550.cc` 與它產生的裝置樹：預設有一個 ns16550 UART 在 0x10000000，`reg-shift` = 0、`reg-io-width` = 1；寫 THR（位移 0）的位元組直接印到 stdout，LSR（位移 5）讀到 0x60（THRE | TEMT）。寬度不是 1 的存取回報存取錯誤；位址只看低 3 位元，一整頁都是這 8 個暫存器。初值：IIR 0xc1（讀值 OR 0xc0）、MCR 0x08、MSR 0xb0、DLL 0x0c。Spike 會讀 stdin 放進接收佇列。
- 交叉編譯器沒有 C 函式庫（D4）：`-nostdlib -nostartfiles` 下 gcc 仍會為結構複製、區域陣列清零產生 memcpy／memset 呼叫，`-O2` 還會把「看起來像 memset 的迴圈」換成 memset 呼叫（tree-loop-distribute-patterns），所以函式庫自己的 memset 必須關掉這個轉換。
- GNU ld：段定義在 MEMORY 區域裡時，段外面的 `. = ALIGN(0x1000)` 沒有讓下一段對齊（實測 `.tohost` 落在 0x800005c0）；把對齊寫在段的位址上（`.tohost ALIGN(0x1000) :`）才生效。
- `-march=rv32im_zicsr` 編出的 6 個 ELF：靜態指令統計裡沒有壓縮指令、沒有 CSR 指令，全部在 RV32IM 之內。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D20 | console 照 Spike 的 UART（`riscv/ns16550.cc`）：位址 0x10000000、佔一整頁、只看位址的低 3 位元，只接受 1 位元組的存取；8 個暫存器的讀寫與初值都照 Spike（含除數 DLL／DLM、loopback），只少了鍵盤輸入與中斷線；`bitexact run` 的狀態（PASS／FAIL、trap）改印到 stderr，stdout 只留程式的輸出 | 同一個 ELF 不用改就能在兩個模擬器上跑、逐指令比對連 console 的存取也一樣；stdout 只有程式的輸出，才能直接和 x86 版比 | 之後要輸入時，讓接收佇列也接 stdin；要中斷時接到中斷控制器 |
| D21 | 韌體一律加 `-fno-tree-loop-distribute-patterns`，自己提供 memcpy、memmove、memset、memcmp | 不加的話函式庫自己的 memset 會被換成呼叫自己；四個函式是 gcc 文件說 freestanding 環境也必須提供的 | 改用 picolibc（D4 的後備） |

## 2026-12-20 查證（Step 10）

工具版本與前幾步相同。新裝 perf：Ubuntu 的 `linux-tools-generic`（perf 6.8.12）。

- 雲端開發機的核心是 6.18，套件的 perf 是 6.8：`/usr/bin/perf` 是一支檢查核心版本的包裝程式，版本對不上就拒絕執行；直接執行 `/usr/lib/linux-tools/<版本>/perf` 可以用。`perf_event_paranoid` = 2，可以取樣自己的程式；虛擬機沒有硬體計數器，用軟體事件 `cpu-clock`。
- 量測的雜訊（RelWithDebInfo、本機）：同一組 5 次的最快與最慢差 1–4 %，組與組之間的中位數差約 1 %。
- RISC-V 非特權規格 Zifencei 一章：FENCE.I 讓之後的取指令看到之前對指令記憶體的寫入；沒有 FENCE.I 時看到新的或舊的都算對。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D22 | 第一項優化是解碼快取：4096 格、用 PC 找格子、用指令字判斷命中；每一步照樣取指令；預設開著，`--no-decode-cache` 可關 | perf 顯示解碼佔 28 %，是最大的熱點；用指令字判斷命中，程式改寫自己（之後的 DMA 也一樣）不必另外作廢，行為和沒有快取時完全相同 | 想連取指令一起省掉時，改成寫入時作廢：RAM 的每一次寫入都要通知快取（包括 DMA） |
| D23 | 速度只在 Release（RelWithDebInfo）建置、本機量；回歸與 CI 只測量測工具本身，不設速度門檻 | Debug 開了 sanitizer，慢約 30 倍；CI 的機器不固定，速度門檻會隨機失敗 | 之後若要防止速度倒退，在固定的機器上定期跑 bench.sh 並記錄 |

## 2026-12-20 查證（Step 11）

工具版本與前幾步相同（NumPy 本機 2.5.3）。

- 讀 TensorFlow Lite **v2.16.1** 的原始碼（GitHub tag，raw 檔案）：`tensorflow/lite/kernels/internal/common.cc` 的 `MultiplyByQuantizedMultiplier(int32_t, int32_t, int)`：沒定義 `TFLITE_SINGLE_ROUNDING` 時（預設）是 `RoundingDivideByPOT(SaturatingRoundingDoublingHighMul(x × 2^left, m), right)`；`quantization_util.cc` 的 `QuantizeMultiplier`：`frexp`、`TfLiteRound(q × 2^31)`、進位到 2^31 時改 2^30 並把位移加 1、位移 < −31 當成 0（雙次捨入版本沒有「位移 > 30 時夾住」那一段）。
- 讀 gemmlowp `fixedpoint/fixedpoint.h`（master）：`SaturatingRoundingDoublingHighMul` 的 nudge 是 2^30 或 1 − 2^30，再做向 0 截斷的除法：剛好 .5 時往 +∞（−1.5 → −1）；`RoundingDivideByPOT` 的 threshold 是 `(mask >> 1) + (x < 0)`：剛好 .5 時遠離 0。把這兩個函式另外編譯（不入庫）算出手算例子的期待值，和規格文件的推導一致。
- TFLite 的量化規格頁（tensorflow.org/lite/performance/quantization_spec）：活化值 int8 非對稱、零點 ∈ [−128, 127]；權重 int8 對稱（零點 0）、值在 [−127, 127]、卷積 per-channel；bias int32、scale = 輸入 × 權重。
- Python：`//` 向下取整、內建 `round` 是銀行家捨入（`round(2.5)` = 2）；NumPy 的 `>>` 對負的 int64 是算術右移。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D24 | 量化規格採用 TFLite v2.16.1 的參考實作、雙次捨入版本（gemmlowp 的 SRDHM + RDBPOT）；寫成 `docs/quant-spec.md` | 嵌入式 int8 推論的事實標準；CMSIS-NN 預設也是雙次捨入，選修主題可以直接和 STM32 比對 | 換成單次捨入（`TFLITE_SINGLE_ROUNDING`）：只改 MBQM 一個函式與文件、重產向量 |
| D25 | MBQM 左移時 `x × 2^left` 超出 int32：先夾到 int32 再相乘（TFLite 在這裡是未定義行為） | 功能模型的每一個輸入都要有確定的輸出；不溢位時和 TFLite 完全相同 | — |
| D26 | 測試向量入庫（1.6 MB），亂數用自己寫的 splitmix64；回歸重新產生並逐位元組比較 | NumPy 不保證不同版本的亂數相同；入庫讓 C++ 測試不依賴 Python；重新產生能抓到參考實作被改動卻沒重產 | 向量改成建置時產生（C++ 測試就要依賴 Python） |

## 2026-12-20 查證（Step 12）

工具版本與前幾步相同。

- 讀 TFLite v2.16.1 的 `reference/integer_ops/conv.h`（`ConvPerChannel`）與 `depthwise_conv.h`（`DepthwiseConvPerChannel`）：累加是 `filter × (input + input_offset)`，`input_offset` = −輸入 zero point；圖外的點用 `continue` 跳過（註解寫 zero padding，因為跳過等於減掉 zero point 之後的 0）；int32 累加不檢查溢位（註解：看過的模型都沒超過 2^16 項）；depthwise 的輸出通道 `m + in_channel × depth_multiplier`。
- 讀 `tensorflow/lite/kernels/padding.h`：SAME 的輸出 = `(in + stride − 1) / stride`、VALID = `(in + stride − filter) / stride`；`ComputePaddingWithOffset` 的總 padding `(out − 1) × stride + filter − in`（小於 0 當成 0），前面取 `total / 2`，奇數時多的一格（offset）在後面。
- 濾波器的排列：卷積 OHWI `[C_out, FH, FW, C_in]`、depthwise `[1, FH, FW, C_in × M]`（TFLite 的格式）。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D27 | 功能模型的卷積用 int64 累加，最後的值超出 int32 時丟錯（NumPy 同樣丟錯），條件寫進規格 7.4 | TFLite 用 int32 且不檢查，溢位時結果沒有定義；功能模型的每一個輸入都要有確定的結果或明確的錯誤；沒有溢位時和 TFLite 完全相同 | — |
| D28 | NumPy 參考實作刻意用和 C++ 不同的做法（真的填 zero point、取窗口、einsum；C++ 照 TFLite 跳過圖外的點） | 寫法一樣，同一個誤解會在兩邊同時出現；做法不同、結果相同，才證明兩邊都照規格 | — |

## 2026-12-20 查證（Step 13）

工具版本與前幾步相同；另外裝了 scikit-learn（本機 pip 1.10.0；CI 與 `docs/setup.md` 用 apt 的 `python3-sklearn`）。

- 讀 TFLite v2.16.1 的 `reference/integer_ops/pooling.h`：`AveragePool` 只加窗口裡圖內的點（`filter_count` 只數圖內的點），平均是 `acc > 0 ? (acc + filter_count / 2) / filter_count : (acc − filter_count / 2) / filter_count`（C++ 的 `/` 向 0 截斷，所以等於 .5 遠離 0），再夾到活化範圍；`MaxPool` 取圖內的最大值再夾。兩者都直接在 q 上做，不 requantize（輸入輸出的 scale、zero point 相同）。
- `fully_connected.h`（`FullyConnectedPerChannel`）：輸入照記憶體順序（NHWC）攤平成 K，累加 `filter × (input + input_offset)`、加 bias，每個輸出通道各自 `MultiplyByQuantizedMultiplier`，加輸出 zero point，夾值。
- scikit-learn 的 `load_digits`：8×8、像素 0–16、1797 張，資料檔附在套件裡（不用網路）。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D29 | 模型檔用自己定義的簡單二進位格式（`docs/model-format.md`），不讀 TFLite／ONNX；C++ 與 Python 各自照文件寫讀檔程式，不共用 | 格式解析不是重點（phase03 的「不做」）；兩份獨立的讀檔程式讀出同樣的每一層，同時驗證格式與推論 | 之後真的要接 TFLite：另寫一支轉換腳本 TFLite → BXNN，功能模型不動 |
| D30 | 入庫的是浮點權重（`models/tiny_cnn_float.npz`），量化每次都可以重做；校正範圍取 3 位有效數字；回歸的 `model-reproducible` 逐位元組比較 | 訓練的浮點運算在不同機器、不同 NumPy 上可能差最後幾位，重訓不保證同一組權重；量化只有少數除法與捨入，加上取 3 位有效數字就與機器無關 | CI 上重新產生不一樣時：把校正範圍也入庫 |
| D31 | C++ 讀檔時，每一層用全 0 的輸入真的跑一次，借各層自己的參數檢查來驗證形狀與參數，順便得到輸出形狀 | 不用在讀檔程式裡再寫一次各層的規則（兩份規則會分岔）；小模型只多花微秒 | 模型變大時：把各層的檢查抽成單獨的函式 |
| D32 | 測試影像放整個測試集（300 張），不是 phase03 寫的 100 張 | 檔案只有 19.5 KB，C++ 與 NumPy 跑完都不到 1 秒；多的 200 張免費 | — |
| D33 | 環境檢查與 CI 加上 scikit-learn（apt 的 `python3-sklearn`） | `model-reproducible` 要讀 digits 資料；端到端測試本身只要 NumPy 與入庫的檔案 | — |

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 準確率可以當成 C-Model 的健康指標 | 平均池化改成截斷，C++ 反而多對一張（288 對 287） | 驗收只看逐層逐位元相同；寫進第 13 章與常見錯誤 |
| 改了長度欄位，讀檔會說「位元組數不對」 | 全連接的 K 改錯時，大小也跟著錯，先報的是「位元組數」，看不出真正的原因 | 先比形狀（K、C_in）再比大小，訊息直接說 K 接不上 |

### Step 13 自審之後的決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D34 | 讀檔時先估每一層的輸出大小與運算量：每個張量最多 2^22 個值、每一層最多 2^28 次乘加，超過就拒收；池化的濾波器與 stride 也要在 1–1024 | D31 讀檔時真的跑一次，幾十個位元組的檔案就能宣告 1 GiB 的輸入或讓讀檔卡住；上限遠大於這個專案的模型 | 之後的模型真的比較大：調高上限（只改兩個常數） |
| D35 | 讀檔時的全 0 檢查擋不住「真的影像才溢位」：`npu-run` 遇到時說出第幾張影像，並刪掉寫到一半的傾印檔 | 靜態上限（Σ\|w\| × 255 + \|bias\|）會拒收 TFLite 接受的模型；寫到一半的傾印檔會被比對工具當成格式錯誤，看不出原因 | — |
| D36 | scikit-learn 不在時，環境檢查是 WARN 不是 FAIL | 只有重新產生 `models/` 時要用；建置、`npu-run`、端到端比對都不需要 | — |

## 2026-12-20 設計（Step 14：NPU 規格）

這一步沒有外部版本要查證：NPU 是本 repo 自己定義的玩具架構（phase04）。工具：Python 3.12 內建的 `tomllib`。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D37 | 暫存器描述檔用 TOML（`spec/npu_regs.toml`），不用 phase04 舉例的 YAML | Python 3.11 起內建 `tomllib`，不多一個套件（PyYAML 不在 CI 的預設環境）；格式一樣是人讀得懂的文字 | 之後要接真正的工具鏈：改成 SystemRDL 或 IP-XACT，產生器重寫 |
| D38 | 產生的標頭只有 `#define`，C 與 C++ 共用一個檔（`include/bitexact/npu/regs.h`），入庫；回歸用 `--check` 確認是最新的 | 韌體（C、RV32）與模擬器（C++）include 同一份，不可能各自抄錯；入庫讓建置不依賴 Python | 改成建置時產生 |
| D39 | MAC 陣列 8×8、weight-stationary；載入權重、流過、再量化彼此不重疊；塊和塊之間不重疊 | 先有最簡單、每個週期都寫得清楚的基線；重疊（雙緩衝）是之後的改進項目，改進前後的數字可以比 | — |
| D40 | depthwise 每個輸入通道各做一次小矩陣乘法（只用到 M 行） | weight-stationary 陣列的真實限制；不為了好看的利用率另外設計專用單元，讓報告顯示這個弱點 | 之後加 depthwise 專用的 PPU 模式 |
| D41 | 池化與獨立的 ReLU 在 NPU 內的後處理單元（PPU，N 條通道）；合併的 ReLU 是再量化的活化範圍，不花週期 | 韌體只要逐層把層紀錄交給 NPU，整個 CNN 不必在 CPU 與 NPU 之間來回搬資料 | 池化改由韌體在 CPU 上做 |
| D42 | `LAYER_ADDR` 指向 RAM 裡的一筆層紀錄，格式就是模型檔的層（docs/model-format.md），NPU 用 DMA 讀 | 不用幾十個參數暫存器；韌體把整個模型檔連結進 ELF 就能逐層啟動；讀紀錄的時間也算進週期 | — |
| D43 | 啟動時的檢查照固定順序，第一個不合的就是錯誤碼（7 種） | 同一個壞參數，兩個模型要回報同一個錯誤碼，Step 17 的測試才有唯一的答案 | — |
| D44 | 核心退休一條指令，NPU 前進 1 個週期；DMA 不模擬匯流排仲裁；外部記憶體固定頻寬（每週期 8 位元組＋每次 16 週期） | 時間是確定的，「韌體第幾條指令看到 DONE」可以測；細節（仲裁、DRAM 時序）不是這個專案的重點 | 比例改成可設定 |
| D45 | 切塊的規則與流量公式留到 Step 16 補進規格第 8 節；在那之前放不進緩衝區的層回報 `ERR_TOO_LARGE` | phase04 把切塊排在 Step 16；先定好「放得進」時的行為，Step 15 的模型就有完整的規格 | — |

### 範圍說明

- 數值的標準答案永遠是 Phase 3 的功能模型；NPU 規格只定義時序、協定與暫存器。
- 這一步的驗收是設計審查：規格要經使用者讀過、同意（phase04）。

## 2026-12-20 設計（Step 15：MAC 陣列的週期模型）

這一步沒有外部版本要查證：照 Step 14 的 `docs/npu-spec.md` 實作。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D46 | 參數檢查從功能模型抽成共用的函式（`check_conv_args`、`check_pool_args`、`check_relu_args`、`check_fully_connected_args`），兩個模型都呼叫 | 同一個壞參數，兩個模型一定回報同一句話；不寫第二份規則（兩份規則會分岔） | — |
| D47 | PE 陣列用兩段式模擬：每個週期先從所有舊暫存器算出新值，再一起換上 | 和硬體的正反器在時脈邊緣同時更新一樣；邊算邊寫會讓部分和一個週期走兩格 | — |
| D48 | 每一層先把輸入排成 P × K 的矩陣 X（im2col，圖外填 0、已減 zero point）再交給陣列 | 陣列只需要一種運算（矩陣乘法）；排列的成本是記憶體，不影響週期數（規格把它算在輸入偏移單元裡） | 模型變大時改成邊讀邊算 |
| D49 | PPU（池化、ReLU）的數值由週期模型自己的迴圈算，不呼叫功能模型 | 呼叫功能模型等於拿答案比答案，數值的比較就失去意義 | — |
| D50 | 週期與流量只看形狀、不看資料；`npu-run` 印的是第一張影像的統計（每張都一樣） | 規格的時序本來就和資料無關（沒有跳過 0 的設計），印 300 次一樣的表沒有意義 | 之後加上看資料的優化（跳過 0）時，改印平均與最大值 |

## 2026-12-20 設計（Step 16：切塊、緩衝區與 DMA）

這一步沒有外部版本要查證：照 phase04 與規格 1.1（本步驟寫進 `docs/npu-spec.md` 第 8、9 節）實作。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D51 | 塊 = 一組輸出通道 × 一段輸出列，K 不切（累加器不跨塊）；先選最大的 c、再選最大的 r；通道組在外、列帶在內 | 規則簡單、寫得死，兩個模型一定切出同樣的塊；c 先大是因為換組要重搬權重，r 再大是因為每段要多搬 halo、多付陣列的固定成本 | 之後要比較別的切法：把選法做成規格裡的另一種模式，報告並列 |
| D52 | 只有一種「省」：conv2d 與全連接只有一段列帶時，下一組通道不重搬輸入 | 這是不用多一塊緩衝區就能做到的重用；更聰明的排法（例如列帶在外）留給之後比較 | — |
| D53 | 總週期拆成計算、搬運（Σ ceil(n ÷ 8)）、等待（C_START ＋ 16 × 搬運次數） | phase04 要報告「計算、搬運、等待」；不重疊的模型裡，「等待」最自然的定義是什麼都沒在搬的固定延遲 | 做雙緩衝之後，等待改成「陣列在等資料」的週期 |
| D54 | 架構模型裡有真的 IBUF（大小照設定），計算只從 IBUF 讀，塊之間不清掉 | halo 或搬運的範圍算錯時，結果會錯（讀到上一塊留下的資料），測試才抓得到；和硬體一樣「安靜地錯」 | — |
| D55 | 週期與流量的第二份實作用 Python（`scripts/report_npu.py`），照規格的文字寫，不看 C++ | 和第 12、13 章的 NumPy 參考實作同一個道理：兩份獨立寫的實作相同，才證明兩份都照規格 | — |
| D56 | 一批輸入時一張一張啟動、統計加總 | NPU 的暫存器沒有批次維度；Phase 3 的卷積向量有批次大於 1 的情形，照樣要能比 | — |
| D57 | `--npu-buffers` 與 `--csv` 只配 `--npu-model=cycle`，配功能模型是用法錯誤 | 功能模型沒有緩衝區，默默忽略會讓人以為改了大小卻沒有效果 | — |

## 2026-12-20 設計（Step 17：NPU 接上匯流排）

這一步沒有外部版本要查證：照 phase05 與規格 1.2（本步驟補進 `docs/npu-spec.md` 第 2、7、10 節）實作。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D58 | DMA 在啟動時讀（層紀錄、輸入）、在完成時寫（輸出）；規格升到 1.2 | 寫成裝置才需要決定讀的時刻；啟動時讀讓結果只看啟動那一刻的 RAM，測試有唯一的答案；完成時寫讓「完成之前讀輸出區」看到舊內容，和真的 DMA 一樣 | 之後要模擬 DMA 分段搬：把讀寫攤到各塊的時間點 |
| D59 | 一步 = 退休一條指令或一次 trap，每一步 NPU 走一個週期；寫 START 的那一步是第 1 個週期 | 「寫 START 之後第 T 條指令看得到」是韌體能量的定義；trap 也算，時間才不會因為例外停住 | 比例 k 改成可設定 |
| D60 | 暫存器的屬性完全由 `regs.h` 的遮罩決定，模型不為個別暫存器寫 if（CTRL 的動作位元除外） | 描述檔是唯一的來源（D38）；新增暫存器只改描述檔 | — |
| D61 | 層紀錄的解析抽成 `parse_layer_record`，模型檔與 NPU 共用；錯誤分成位元組數、形狀與參數、上限三類，NPU 依類別給錯誤碼 | 兩份解析會分岔，同一筆壞紀錄兩邊會一個收、一個拒；模型檔仍先報「C_in、K 接不上」（Step 13 的取捨），NPU 照 7.2 先報位元組數 | — |
| D62 | 解析層紀錄時不再試跑：用共用參數檢查的「只看形狀」版本拿輸出形狀（自審後）；NPU 算總週期的試跑用填滿輸入 zero point 的輸入 | 試跑會因為資料溢位（全 0 的輸入減掉 zero point 不是 0），也會讓參數錯誤藏在上限檢查之後；只看形狀的檢查兩個問題都沒有。模型檔的讀取器跟著改：原本會在讀檔時拒收的「全 0 輸入就溢位」的模型，改在推論時報（D35） | — |
| D63 | 總週期用形狀算（試跑一次架構模型），數值另外算一次 | 溢位時拿不到統計，但規格要求照常走完總週期；兩次都是同一個架構模型，不另外寫公式 | 之後加一個只算統計、不算數值的路徑 |
| D64 | 「在 RAM 裡」指 NPU 建立時給的 RAM 範圍（模擬器裡是 0x8000_0000 起的整塊 RAM），DMA 不會碰到其他裝置 | 規格 7.2 的檢查要有確定的範圍；console、NPU 自己的暫存器都不該被 DMA 讀寫 | — |

## 2026-12-20 設計（Step 18：韌體驅動與中斷）

這一步沒有外部版本要查證：中斷的時機照 RISC-V 特權規格（Machine-Level ISA 的 mip／mie、mcause 表、WFI），NPU 這一側照規格 1.2 的 7.4（本步驟補上核心那一側的說明，NPU 行為不變，版本不升）。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D65 | 只做機器模式外部中斷（MEIP）；每一步開始時檢查 MIE、MEIE、MEIP，三個都是 1 就不執行這條指令、直接進 trap；`mip` 寫入沒有作用 | phase05 只要一個外部來源；「下一條指令之前」是特權規格的時機，mepc 指向還沒執行的指令，mret 回去照常執行。MEIP 由裝置拉住，軟體寫不動 | 要計時器時加 CLINT 與 MTIP，檢查順序照規格的優先序（MEI 先於 MTI）。注意：Spike 有計時器而且 `mtimecmp` 預設 0，它的 `mip` 讀回 MTIP = 1，讀 `mip` 的程式不能和 Spike 逐指令比（自審時發現） |
| D66 | `wfi` 當成 nop | 特權規格允許；要「睡」就得定義「沒退休的步」，第 10 節的時間對齊（每一步 NPU 走一個週期）跟著改，等於在測試之外多一種步。nop 讓每一步都是一條指令 | 實作「停住」：那一步不退休、NPU 照走，MEIP 拉起才繼續；`minstret` 會因此變少 |
| D67 | 中斷線在每一步之後取樣：NPU 走完一個週期，System 把 `irq()` 交給核心，下一步開始時看到 | 和「寫 START 的那一步是第 1 個週期」同一套規則：第 T 個週期走完時設 DONE，store 之後的第 T 條指令被打斷；組語程式量得到 | — |
| D68 | 韌體用模擬器同一份產生的 `regs.h`（C 相容），不手抄位址與位元 | D38：描述檔是唯一的來源；規格改了，韌體與模型一起重新編譯，不會一邊忘了改 | — |
| D69 | 模型檔與測試影像用 `.incbin` 原封不動放進 ELF；層紀錄啟動時搬到 4 位元組對齊的位置 | 沒有檔案系統；NPU 要求 LAYER_ADDR 對齊（7.2），檔案裡的 B 不一定是 4 的倍數（入庫的模型剛好都是，不能靠它） | 放在固定位址、由載入器另外載入 |
| D70 | 每層的檢查碼 = 這一層的輸出跨張接續算的 CRC-32（和 zlib.crc32 相同）；標準答案由 Python 從 `npu-run --dump` 算 | 一層一行：不同時一眼看出從哪一層開始錯；標準答案是另一種語言、另一條路（功能模型的傾印），不是同一份 C | — |
| D71 | 「純 CPU 的部分和 Spike 比」用同一份 `npu_demo.c` 加 `-DNPU_DEMO_CPU_ONLY`：每一層只把輸入算進 CRC，不碰 NPU | Spike 沒有這顆 NPU；拿掉 NPU 之後剩下的解析、搬移、CRC、argmax、印字和中斷無關，逐指令比得起來 | — |
| D72 | 示範程式一律 -O2，不像 Step 9 的三支程式建 -O0 與 -O2 | 這裡驗的是驅動與中斷，不是編譯器；-O0 版本約慢 3 倍、多 4 個 ELF，對驗收沒有幫助 | — |

## 2026-12-20 設計（Step 19：一鍵回歸與問題定位）

這一步沒有外部版本要查證：照 phase05 實作。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D73 | 定位由一支獨立的 `scripts/locate_failure.py` 做，regress.sh 只在一項失敗之後呼叫它；每一種項目有自己的定位方法 | 回歸腳本保持「跑、記、報」；定位要讀 log、跑別的工具（Spike、NumPy、`--explain`），用 Python 寫得清楚，也能自己單獨跑 | — |
| D74 | 定位的第一行固定以「定位：」開頭，總表只收這一行 | 一眼看完所有失敗；細節留在下面幾行與 log | — |
| D75 | NPU 的定位分兩種對照：功能模型對 NumPy（e2e-cnn）、架構模型對功能模型（cycle-vs-functional、e2e-cycle，依序試預設與兩種縮小的緩衝區）；用累加器分類「錯在乘加」或「錯在再量化」 | 累加器是乘加與再量化的分界：同一個座標累加器相同、輸出不同，錯一定在再量化；累加器就不同，錯在再量化之前 | — |
| D76 | 模擬器加 `npu-run --explain I,L,Y,X,C`：照規格從這一層的輸入重算一個元素，每一步一行，旁邊附上模型實際算出的值 | 定位到座標之後，下一個問題一定是「這個數字怎麼來的」；照規格重算的值與模型的值並列，就看得出模型在哪一步之前錯了 | 之後要看架構模型內部：印每個週期的部分和 |
| D77 | `--quick`：只用 GCC 建一次，略過兩支「在副本裡重跑回歸」的慢測試；CI 的 push 與 PR 跑快速版，每晚與手動觸發跑完整版 | 兩支慢測試約佔完整版的一半時間，而且只在改回歸腳本本身時才可能變；clang 的建置在每晚抓 | 快速版也太久時，把 NPU 的 300 張改成抽樣 |
| D78 | `--only`：只跑列出的項目，依賴（例如 build-gcc）要自己列 | 給 tests/test_regress_locate.sh 與「只重跑失敗的那一項」用；自動推依賴會讓清單和腳本的順序綁在一起 | — |
| D79 | 四種突變共用一份副本，依序改壞、跑、改回來 | 後三種只要增量建置，整支測試約 1 分鐘；每種一份副本要從頭建置四次 | — |

## 2026-12-22 查證（規劃 Phase 6–10）

這次只做規劃，不寫產品程式。查證機器同前（Ubuntu 24.04.5 LTS，x86_64）。「實跑」表示在這台機器上真的跑過；
沒有實跑的，寫明是讀文件或原始碼得到的，留到對應的 Step 開工當天再確認。

| 項目 | 版本（2026-12 時點） | 來源 |
|---|---|---|
| Verilator（apt） | 5.020（2024-01-01 發行） | `apt-cache policy verilator`、`verilator --version`（實跑） |
| Verilator（上游） | v5.054（2026-11-01，`bbb60a4039`） | `git ls-remote --tags`、原始碼的 `Changes`（讀；沒有建置） |
| GTKWave（apt） | 3.3.116 | `apt-cache policy gtkwave` |
| gcovr（apt） | 7.0 | `apt-cache policy gcovr`、`gcovr --version` |
| SystemC（apt） | 2.3.4（`libsystemc-dev 2.3.4-3build1`） | `apt-cache policy`、實跑 |
| SystemC（上游） | 3.0.3（2026-11-17，`d06ac62dd3`） | `git ls-remote --tags`（沒有建置） |
| FreeRTOS-Kernel | V11.3.3（2026-10-30，`89592801dd`），MIT 授權 | `git ls-remote --tags`、`LICENSE.md` |
| riscv-dv | master `29bc7a389e`（2026-12-18） | `README.md`、`yaml/simulator.yaml`、`requirements.txt`（讀） |
| Ripes | v2.3.1（2026-10-28，`6b0a23d995`） | `docs/cli.md`、`rv5s` 的原始碼（讀；沒有執行） |

### 實測確認的事

- **apt 的 Verilator 5.020 不支援 covergroup**：一個最小的 `covergroup`／`coverpoint` 直接報 `%Error-UNSUPPORTED: … Unsupported: covergroup`。
  上游的 `Changes` 寫 5.050（2026-07-01）加入 covergroup、coverpoint、bins，5.052（2026-09-05）宣稱支援 UVM 2020-3.2（限制見上游 issue 1538）。
- **5.020 可以用的**：`always_ff`、`always_comb`、`-Wall` 的寬度檢查、`assert property`（含 `\|=>` 與 `disable iff`）、`cover property`、
  `--coverage` 加 `verilator_coverage --annotate`。用 `-std=c++20` 編譯產生的 C++ 沒有問題。所以 Phase 6 用哪一版都行，Phase 7 的 covergroup 需要 5.050 以上。
- **Verilator 產生的 C++ 過不了本 repo 的警告設定**：加上 `-Wconversion -Wsign-conversion -Werror` 編 5.020 產生的檔案，報出兩百多行錯誤。要放在獨立的 target，不套這些旗標。
- **再量化寫成 RTL 是可行的**：約 45 行的組合邏輯原型，和 `test/vectors/requant.bin` 的 100,000 組、另外 2,000,000 組隨機輸入（比 C++ 的 `requantize`）逐位元相同，整批不到 1 秒。
  原型只用來確認切法與估行數，不入庫；Step 21 照規則先寫會紅的測試。
- **累加器要幾個位元**：`w × x'` 的絕對值不超過 128 × 255 = 32640。N = 8 的一行部分和不超過 261120，19 位元有號數放得下。
  WBUF 8 KiB 時 K ≤ 8192 − 12 = 8180，累加值不超過 266,995,200，加上 int32 的 bias 不超過 2^32，33 位元有號數放得下。
- **SystemC 的連結檢查**：apt 的函式庫用 C++17 編。用 `-std=c++20` 連結會失敗（找不到 `sc_api_version_2_3_4_cxx202002L`）；
  加 `-DSC_CPLUSPLUS=201703L` 之後，GCC 與 clang 都能編、連、跑。本 repo 的標頭不能退回 C++17（`tensor.h`、`quant.h` 用了 `operator== = default`）。
- **SystemC 的 `SC_THREAD` 與 AddressSanitizer**：預設設定下一跑就 SEGV（C++17 編的同樣會）；
  `ASAN_OPTIONS=detect_stack_use_after_return=0:detect_leaks=0` 之後正常。
- **FreeRTOS 的六個檔案編得過**：`tasks.c`、`queue.c`、`list.c`、`heap_4.c`、RISC-V 的 `port.c` 與 `portASM.S`，
  `-march=rv32im_zicsr -mabi=ilp32 -ffreestanding`，用 `RV32I_CLINT_no_extensions` 的設定，`.text` 約 14 KB。只編譯，還沒有執行。
  沒有自備 `<stdlib.h>`、`<string.h>` 時編不過（D4：交叉編譯器沒有 C 函式庫）；連結時外部只缺 `memcpy`、`memset`（`fw/lib/` 已有）與 `__clzsi2`（libgcc）。

### 讀原始碼確認的事

- **Spike（`54903acfd2`）的 CLINT**：基底 `0x02000000`，`msip` 在 `0x0`、`mtimecmp` 在 `0x4000`、`mtime` 在 `0xbff8`；`mtimecmp` 初值 0，所以開機時 MTIP 就是 1。
  `mtime` 每 5000 條指令才加 50（`sim.h` 的 INTERLEAVE、INSNS_PER_RTC_TICK），而且核心只在每一段開始時檢查中斷。因此有計時器中斷的程式不能逐指令比，只能比輸出。
- **FreeRTOS 的移植層**：tick 只認 `mcause` = 機器模式計時器中斷，其他中斷轉給 `freertos_risc_v_application_interrupt_handler`；`portYIELD` 是 `ecall`；
  啟動時把 `mie` 的 MTIE 與 MEIE 都打開；`mtvec` 用 direct 模式的單一入口（本模型的 D12 剛好符合）。
- **riscv-dv**：README 列的模擬器是 VCS、Incisive／Xcelium、Questa、Riviera-PRO，要 UVM 1.2；`simulator.yaml` 另有 Verilator 的設定，同樣要 UVM。Python 版要 pyvsc 等套件。
- **Ripes 的五級管線**：分支與跳躍在 EX 決定，跳的時候清掉 IF/ID 與 ID/EX（2 個週期）；load-use 停 1 個週期；另有沒有 forwarding 的版本；命令列可以印 `--cycles`、`--cpi`、`--pipeline`。
  它把所有 SYSTEM 指令當成 `ecall`，所以有 CSR 指令的程式不能拿去比。

### 規劃時在現有程式裡發現的事（排進後續 Step，這次不修）

| 發現 | 現在有沒有影響 | 排到 |
|---|---|---|
| `fw/drivers/npu.c` 的 `wait_done` 開著中斷查旗標、再 `wfi`。中斷落在兩者之間時，處理程式已經清掉 DONE、放開中斷線，之後的 `wfi` 等不到人。註解寫的「wfi 看到待決的中斷不會睡」在這種情況不成立 | 沒有：`wfi` 現在是 nop（D66） | Step 35：先寫會卡住的測試，再改成「關中斷 → 查旗標 → wfi → 開中斷」 |
| 規格 7.2 要求啟動時的檢查在 4 個週期後回報，但檢查要先用 DMA 讀層紀錄（每次搬運至少 16 個週期） | 沒有：模型裡檢查是瞬間完成的 | Step 26：檢查留在 C++，規格寫明 |
| 規格沒說 IBUF、WBUF 每個週期能讀幾個位址，也沒說 DMA 的起點沒對齊時要不要多一筆 | 沒有：架構模型一次把輸入排成矩陣（D48） | Step 24、25：補進規格 1.3 |

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D80 | Verilator 從原始碼建置釘住的版本（預計 v5.054），腳本照 `build_spike.sh` 的做法；從 Step 20 就用，不先用 apt 版 | covergroup 要 5.050 以上；中途換版本，同一份 RTL 的警告與行為可能不同，前面幾步要重驗 | 建不起來時：Phase 6 用 apt 的 5.020；Step 29 的功能覆蓋率改在 C++ 測試裡收集 |
| D81 | 隨機指令產生器自己用 Python 寫，不用 riscv-dv | riscv-dv 要 UVM；讀者從零開始學驗證，自己寫的每一個約束都看得懂；和其他向量產生器用同一套可重現的亂數（D26） | 列為選修：在 Verilator 上試跑 riscv-dv |
| D82 | RTL 只做資料通路、控制、PPU 與 DMA；暫存器、啟動檢查、層紀錄標頭的解析、切塊留在 C++ | 週期數與數值的標準答案集中在資料通路；其餘已經有測試，寫成 RTL 會多兩三個 Step，學到的東西和前面重複 | 列為選修；從 `npu_regs.toml` 產生暫存器方塊 |
| D83 | CPU 週期模型的標準答案是照自己的規格另外寫的 Python 遞迴公式，C++ 逐週期走；Ripes 只當選用的對照 | 和 D28、D55 同一個做法：兩份寫法不同、結果相同；Ripes 的規則不完全等於本 repo 的規格，而且是圖形程式，不適合放進 CI | — |
| D84 | SystemC 用 apt 的 2.3.4，`tlm/` 的 target 加 `-DSC_CPLUSPLUS=201703L`；sanitizer 建置跑它時設 `detect_stack_use_after_return=0:detect_leaks=0` | 一行 `apt-get install`，和 D1 一致；巨集在標頭裡本來就允許外部定義，讓標頭和函式庫用同一個版本 | 從原始碼用 C++20 建 3.0.3（IEEE 1666-2023 的參考實作） |
| D85 | FreeRTOS-Kernel 用 submodule 釘 V11.3.3，不修改；`<string.h>`、`<stdlib.h>` 自備最小版本 | 和 riscv-tests 同樣的管理方式（D3）；不為了兩個標頭引進整套 C 函式庫 | 改用 picolibc 的標頭（D4 的後備） |
| D86 | Phase 9 先自己寫最小的工作切換（Step 36），再上 FreeRTOS（Step 37） | 移植層的 `portASM.S` 對沒寫過 RTOS 的人是黑盒子；先寫過 100 多行的版本，才看得懂它每一段在做什麼 | 趕進度時跳過 Step 36，不影響後面 |
| D87 | 五個主題的順序：RTL → 隨機與覆蓋率 → CPU 管線 → FreeRTOS → SystemC | 照提給使用者的清單順序（使用者決定五個都排入）；RTL 與驗證最接近目標領域，而且最用得上現有的回歸。Phase 8、9 不依賴 6、7，可以對調 | — |

## 2026-12-22 查證（Step 20：SystemVerilog 與 Verilator 起步）

| 項目 | 版本（2026-12-22） | 來源 |
|---|---|---|
| Verilator | v5.054，commit `bbb60a403932a9f695cb6ff001ceb73de6ad9234`（2026-11-01） | 從原始碼建置（實跑）：`verilator --version` → `Verilator 5.054 2026-11-01 …` |
| GTKWave | 3.3.116 | `apt-cache policy gtkwave` |

- **D80 成立**：v5.054 在 Ubuntu 24.04、GCC 13.3 上建得起來。4 核心 8 分 11 秒，同一時間 Spike 也在建，所以單獨建會更快。
  另外要裝的 apt 套件：`autoconf flex bison libfl-dev help2man zlib1g-dev liblz4-dev`。
- **5.054 比 5.020 多一種警告**：package 裡沒有被這個頂層用到的常數，`-Wall` 會報 `UNUSEDPARAM`（5.020 不報）。處理方式見 D91。

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D88 | RTL 的測試是另一個執行檔 `bitexact_rtl_tests`，ctest 標籤 `rtl`；回歸的 `unit-*` 跳過它，`rtl-unit` 只跑它 | 從紅掉的項目名就看得出是 C++ 模型還是 RTL 壞了；Verilator 的執行期函式庫也不必連進原本的單元測試 | — |
| D89 | `BITEXACT_RTL` 預設開，找不到 Verilator 就停在設定階段；要跳過得明說 `-DBITEXACT_RTL=OFF` | 和交叉編譯器同一個做法：默默略過的話，回歸綠燈不代表 RTL 驗過 | — |
| D90 | 波形由環境變數 `BITEXACT_WAVES=<目錄>` 打開，每個測試一個 FST 檔；平常不錄 | 同一個執行檔就能錄，不用重新建置；平常跑回歸不付寫檔的時間 | 測試多到檔案太大時，只錄出錯前後的週期 |
| D91 | 警告一律當錯誤，例外只有一個：`npu_pkg.sv` 這個檔案裡關掉 `UNUSEDPARAM` | 每個頂層只用到其中幾個常數，這個警告在共用的 package 上沒有意義；寬度與指定方式的警告全部留著 | — |

## 2026-12-24 設計（Step 21：再量化單元的 RTL）

沒有新的外部版本：工具同 Step 20。

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D92 | 再量化單元把三段中間值（左移夾值、SRDHM、RDBPOT）拉成輸出腳 | 分歧時從前面往後比，第一個不同的就是寫錯的那一段；上層不接它們時，合成工具會把多的線拿掉 | — |
| D93 | RTL 測試失敗時印一行「週期 t、…」或「第一個不同：…」，定位工具把它放到「定位：」那一行 | 之後每一步的 RTL 測試都照這個格式，定位工具不用再改 | — |
| D94 | Step 21 起，章裡的圖由 `docs/_src/figs/stepNN.py` 產生（模板寫 `@@fig`），實跑輸出由 `scripts/record_runs.py` 照模板裡的指令重錄 | 圖上的數字用公式算，不手填；字放不下方塊時建置就報錯；章裡的指令和錄輸出的指令只有一份 | — |

## 2026-12-24 設計（Step 22：PE 與 MAC 陣列的 RTL）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D95 | 權重用「列號 ＋ 一整列的匯流排」直接載進指定的那一列，不是從上面一列一列推下去 | 規格 4.1 寫的是「週期 i 載進第 i 列」；推的做法省線，但載入中每一列的內容會一直變，和規格的說法不同 | 之後要接近真的晶片時改成推的，週期數不變 |
| D96 | 部分和的寬度是 16 ＋ log₂N；陣列裡的舊值不清，只帶一條有效位元 | 寬度由最壞的乘積推出來；清空要多花週期，架構模型的 tag 也是同一個意思 | — |
| D97 | 架構模型的 `ArrayEvent` 多記部分和的值；RTL 的 `mac[N][N]` 是輸出腳，上層不接 | 兩邊都交出「每個 PE、每個週期」的值才能逐一比；只加欄位，時序與原本的測試不變 | — |
| D98 | 各章的突變示範共用 `docs/examples/rtl_mutate.sh`；一個突變沒被抓到，腳本就失敗 | 示範的輸出一定是真的抓到的；不用每章重寫複製、替換、建置 | — |

## 2026-12-24 設計（Step 23：矩陣乘法引擎的 RTL）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D99 | 引擎不碰位址：只送出「第 k_base ＋ cnt 列」「第 cnt 個向量」，外面在同一個週期把值放上來；超出 K、M 的部分由引擎自己換成 0 | 控制與「資料在哪裡」分開，Step 24 換上緩衝區與位址產生器時引擎不用改；補 0 只在一個地方做 | — |
| D100 | 記憶體（累加器，之後的緩衝區）寫成組合邏輯讀、上升緣寫 | 規格的時序就是「這個週期要、這個週期用」；真的 SRAM 多半晚一個週期才有值，控制要提早一個週期給位址，總週期不變但狀態機複雜很多 | 之後要合成時改成同步讀，位址提早一個週期 |
| D101 | 累加器每行一塊記憶體、33 位元、不重置；位址由每行自己的計數器數 | 出口是斜的，同一個週期 N 行寫的列都不同；K ≤ 8180 時 33 位元一定放得下，最後再判斷溢位（和 D27 一致） | — |
| D102 | `rtl/CMakeLists.txt` 自己看 .sv 的內容，一變就讓 `verilate()` 重新列出產生的 C++ 檔 | Verilator 5.054 的 CMake 函式只在參數改變時重列；RTL 改了之後多產生一個檔案時，增量建置會連結失敗 | 上游修好之後拿掉 |

## 2026-12-24 設計（Step 24：緩衝區與位址產生）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D103 | 緩衝區照「一個週期要幾個就開幾個埠」：IBUF N 個讀取埠，WBUF N ＋ 12，寫進規格 1.3 | 架構模型的時序就是這樣假設的（只是沒寫出來）；分塊或行緩衝會讓位址產生複雜好幾倍，不是這一步要學的 | 之後要合成時改成分塊 |
| D104 | 位址只用計數器與加法；每一種步長（W × C、stride × W × C…）由 C++ 的 `layer_config()` 算好給 RTL | 一層只要算一次的乘法不值得在資料通路上放乘法器；真的晶片也是驅動程式或前端控制器做 | — |
| D105 | 用座標判斷圖外，不用位址；位址只留 13 位元，中途可以繞圈 | 圖外的位址常常落在合法範圍裡（別列的像素），看不出來 | — |
| D106 | `npu_core.sv` 提早到這一步：先裝三塊緩衝區與 `npu_compute`，Step 25 再換成 DMA、加 PPU。phase06 寫的 `buffers.sv` 改叫 `byte_buffer.sv` | 測試要真的經過緩衝區；檔名和模組名相同，Verilator 才找得到 | — |
| D107 | 讀卷積向量的程式抽成 `test/conv_vectors.h`，C++ 模型與 RTL 的測試共用 | 同一份向量兩邊用，格式只寫一次 | — |

## 2026-12-24 設計（Step 25：PPU、DMA 與一整層）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D108 | DMA 的交握只有兩條：`mem_req` 從頭舉到最後一筆，`mem_ack` 一個週期代表一筆；等 16 個週期由外部記憶體決定，兩邊各自數位元組 | 夠表達規格第 9 節的時間，又不必把 AXI 搬進來；換一塊快慢不同的記憶體時 RTL 不用改 | 之後想學 AXI 時在外面包一層 |
| D109 | ReLU 用 1×1 的最大池化做，下限設成 zero point；換算在 C++ 的 `layer_config()` | 數值與週期數都和規格第 5 節相同，RTL 少一種狀態 | — |
| D110 | 層紀錄的標頭照樣搬、照樣花週期，但不存；設定由 C++ 解析好送進來 | 規格的時間算整筆紀錄；解析留在 C++ 是 phase06 定的範圍（選修清單） | — |
| D111 | 平均池化的除法寫成 `/`，在最後一格的同一個週期做完 | 規格第 5 節就是這樣定的；真的晶片用倒數查表或多個週期 | 要合成時再換 |
| D112 | Debug 建置只替 Verilator 標成「每個週期都跑」的檔案開 -O1 | `conv.bin` 那一個測試從 15.8 秒變 1.5 秒；全部都開的話，整個重編從 54 秒變 2 分 18 秒 | — |

## 2026-12-24 設計（Step 26：RTL 接上模擬器）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D113 | `bitexact_core` 只認得抽象的 `LayerEngine`；`RtlEngine` 在另一個函式庫，Verilator 的型別藏在 `.cpp` 裡 | 不建 RTL 時（`-DBITEXACT_RTL=OFF`）模擬器照樣建得起來；`--npu-model=rtl` 會說明沒有編進去 | — |
| D114 | RTL 模式的 DMA 在搬運的那個週期讀寫 RAM，不模仿架構模型的「一次讀完」；約定寫進規格第 10 節 | 真的硬體就是這樣；兩邊各有一個測試守住自己的時刻，其他裝置測試同一份編兩次 | — |
| D115 | 要切塊的層由裝置在啟動檢查時擋下（`ERR_TOO_LARGE`）；`npu-run` 也一樣拒絕 | 不算出錯的答案，比做一半好 | 切塊的 RTL 在選修清單 |
| D116 | `--wave` 只配 `--explain`：錄的就是它指的那一層 | 先用回歸找到第一個不同的座標，再錄那一層；不會不小心錄 300 張 | — |
| D117 | `rtl-e2e`、`rtl-fw` 都放進 `--quick` | 兩項共約 25 秒；RTL 的錯在 PR 上就看得到 | 變慢時移到每晚 |

## 2026-12-24 設計（Step 27：隨機指令產生器）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D118 | 往回跳只有「保留的 gp 倒數、最多 6 圈」一種；迴圈的邊界前放掉所有還沒放的標籤，迴圈不套迴圈 | 讀程式就能證明會結束，1,000 個種子的測試不必真的跑 | — |
| D119 | sp、gp、tp 保留給外框；載入與儲存的位址只有「sp + 位移」與「先 addi、再加位移」兩種寫法，永遠落在 256 個位元組裡 | 不亂寫記憶體同樣讀得出來；第二種寫法順便製造位址的相依 | — |
| D120 | 每一支程式挑 5 個熱門暫存器，八成的運算元用它們 | 隔 2、3 條的相依多了將近 3 倍，Phase 8 的 hazard 要用（Step 27 的版本會重複挑到同一個，約三成的程式不到 5 個；Step 28 改成不重複） | 相依的距離在 Step 28 量 |
| D121 | `diff_spike.sh` 加 `--spike-insns`：Spike 的步數上限另外給 | Spike 每 5000 步算一批，例外讓這一批提早結束、上限照樣扣 5000；上限 100000 只容得下 20 個例外 | — |
| D122 | 種子 1–20 的程式取雜湊、寫死在測試裡 | 保證每台機器同一批程式；改產生器時會紅，要明確地更新 | — |

## 2026-12-24 設計（Step 28：指令集的覆蓋率）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D123 | 覆蓋率從 `--trace` 的紀錄算，工具自己記暫存器的值；不在模擬器裡加計數器 | 模擬器不用改；同一支工具之後能讀管線模型的紀錄；兩份紀錄合併就是次數相加 | — |
| D124 | 描述檔的條件只能用那種指令格式真的有的欄位；沒寫規格出處、名字重複也拒收 | 默默當成 0 的欄位會讓情況「永遠發生」 | — |
| D125 | 規格的出處寫節的名字，不寫節號 | 不同版本的節號不一樣 | — |
| D126 | 不會發生、或這個方法量不到的情況寫 `skip` 與理由，留在報告裡、不算進分母 | 刪掉就沒有人記得 | 理由消失時拿掉（`mip` 在 Step 35） |
| D127 | 程式碼覆蓋率只看 `hart`、`decode`、`csr`、`trap` 四個檔，不進回歸，手動跑 | 要另外建一份；NPU 的部分在 Step 29 用別的方法量 | Step 30 決定每晚要不要跑 |
| D128 | `mcycle` 可以隨機讀寫，讀到的值立刻蓋掉 | 值和跑了幾條有關，兩邊本來就不同；寫入值得測 | — |

## 2026-12-24 設計（Step 29：NPU 的隨機測試、斷言與 RTL 覆蓋率）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D129 | 斷言一直開著（`--assert`），測試與 `--npu-model=rtl` 都一樣；測試裡叫了就算失敗，模擬器裡直接停 | Debug 慢約 15 %，換到「哪一個週期、哪一條」 | 慢到受不了再加選項 |
| D130 | 斷言與覆蓋率用 `bind` 掛上去，放在 `rtl/sva/`、`rtl/cov/`；檢查模組自己也各編一份，每一條故意違規一次 | 設計檔不用改；從來沒叫過的斷言分不出是對還是壞 | — |
| D131 | 寫轉換用 `!x ##1 x` 與 `\|=>`，不用 `$changed`、`$rose` 開頭；covergroup 在下降緣取樣 | 前者在重置放開時誤報，後者在 Verilator 5.054 讀到更新後的值 | — |
| D132 | 隨機層只產生一塊放得下的形狀，超過 20000 次窗口運算的重挑；各種上限另外寫 16 個固定的形狀 | RTL 不切塊；大窗口一層抵幾百層；剛好等於上限的機會太小 | — |
| D133 | RTL 的覆蓋率照「模組」合併：同一個模組好幾份，任何一份碰到就算 | 問的是「這段程式測過沒有」 | — |
| D134 | 不會發生的點寫在 `spec/rtl_coverage.toml`，和計數雙向對帳；有洞或理由過期都是紅的 | 理由沒有人檢查就會放到過期 | — |
| D135 | `rtl-coverage` 進完整回歸，`--quick` 略過 | 要另外編一份帶計數器的 RTL（約 2 分鐘） | Step 30 放進每晚 |
| D136 | 累加器會寫超出 M 的行，斷言只要求不寫 OBUF；phase07.md 照這個改 | 多寫的值沒有人讀，擋它要多一排及閘 | — |

## 2026-12-24 設計（Step 30：縮小失敗的案例、每晚隨機與覆蓋率門檻）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D137 | 「同一種錯」= 第一條不同的指令種類，加上「值不同」或「走到不同的地方」 | 不然會縮到不相干的錯；再嚴（同一個 PC）就刪不動，位址會變 | — |
| D138 | 縮短的程式先把 x1、x5–x31 清成 0（`RANDOM_ZERO`） | 兩邊開機後的殘值本來就不同 | — |
| D139 | 隨機的層用 C++ 縮（`test/shrink_layer.h`），不是 `scripts/shrink.py` | 產生與比對都在 C++，來回呼叫只會變慢 | — |
| D140 | 每晚的種子 = 日期、兩位數的第幾次（CI 用工作流程的編號）、六位數的流水號；PR 用固定的種子 | 同一晚在別的機器上能重跑；PR 紅了一定是這次改的。排程常晚幾個小時才開始，兩晚會落在同一個 UTC 日期，所以要加第幾次 | — |
| D141 | 每晚的隨機測試放在完整回歸後面，10 分鐘，用 Release 建 | 不另外開一個 CI 工作，工具的快取共用 | 不夠再加時間 |
| D142 | 下限記「碰到幾個」，不記百分比；只比固定的種子 | 縮小分母不能過關；新種子每天不同，會亂紅 | — |
| D143 | 縮短後的案例目前來自故意改壞的版本，照樣入庫 | 證明那條路走得通；真的抓到錯時放同一個地方 | — |

## 2026-12-24 設計（Step 31：CPU 的時序規格）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D144 | 暫存器檔前半個週期寫、後半個週期讀 | 和課本相同；相隔 3 條就不用等 | — |
| D145 | 儲存的資料也在 EX 開始時要，沒有往 MEM 的 forwarding | 規則少一條；代價是 `lw` 接 `sw` 多 1 個週期 | 之後當成選項加上 |
| D146 | 乘法 3、除法 34 個週期，寫成參數，和數值無關 | 需要一個固定的數字才能逐週期比；這是選的，不是量的 | 改參數 |
| D147 | CSR 指令、`mret`、`wfi`、`fence.i`、例外、中斷一律「排空」：等前面寫回，後面等它寫回才抓 | 一條規則涵蓋全部；這些指令很少，對總週期影響小 | — |
| D148 | 停頓的原因分四種，先算重抓的，剩下的才算等值；發生例外的指令自己那 1 個週期算在排空 | 加得回總週期，也不會算兩次 | — |
| D149 | 例子檔是唯一的來源，規格裡的圖由腳本畫；公式另外算一次 | 圖和數字不會分開改；手畫也會錯 | — |
| D150 | 使用者還沒逐條看過這份規格；照「一路做」先往下，Phase 8 結束時提出來 | phase08.md 寫了「使用者讀過、同意」 | 有意見就改規格、重跑 Step 32–34 |

## 2026-12-24 設計（Step 32：管線模型與資料 hazard）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D151 | 模型跟著已經執行過的指令走（trace-driven），看下一條的 PC 知道跳了沒有 | 不用再算一次條件；執行的結果不可能被它改到 | — |
| D152 | 公式只有一份（`scripts/golden/pipeline.py`），`scripts/pipeline_cases.py` 改成用它 | 手畫的例子驗公式，公式驗 C++ | — |
| D153 | Python 從逐指令紀錄自己找 trap，不要求模擬器多印東西 | 兩邊拿到指令的路也不同；紀錄的格式不用動 | — |
| D154 | 管線的時間不接回 `mcycle` 與 NPU；NPU 照樣一步一個週期 | ROADMAP 已列為不做：會動到 NPU 規格第 10 節與既有的基線 | — |
| D155 | 管線空了而 IF 還關著就丟例外 | 第一版的錯會變成無窮迴圈，測試不是紅而是不動 | — |

## 2026-12-24 設計（Step 33：forwarding、load-use 與多週期運算）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D156 | forwarding 預設開，`--no-forwarding` 才關 | 規格第 6 節的預設；關掉是拿來對照的 | — |
| D157 | 乘除法的週期只當成 C++ 的參數，命令列不開選項 | 規格的預設值就夠比對；選項越少越好 | 要做「乘法改快一個週期」的實驗時再加 |
| D158 | 多週期的停頓在進 EX 時一次記完，不是每個週期加一 | 最後一條是除法時也不會漏 | — |
| D159 | 沒有拿 Ripes 對照（phase08.md 列為選用） | 兩邊的規則本來就有差（CSR、除法的週期），對到的只是小段組語；已經有兩份獨立的算法 | 之後想看圖形介面時再做 |

## 2026-12-24 設計（Step 34：分支預測與 CPI 報告）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D160 | 只有 BHT 時，猜跳的在 ID 算出目標、最多丟 1 個週期 | phase08.md 只寫「BHT、BHT 加 BTB」；沒有目標就完全沒有好處的話，看不出 BTB 省在哪裡 | — |
| D161 | 有 BTB 時不再用 ID 算目標：查不到就照猜錯算 | phase08.md 的測試這樣寫；規則少一條 | 兩個都用，能再省第一次見到的那幾次 |
| D162 | 表在 EX 結束時更新，作廢的指令不查表也不改表 | 模型跟著真的發生過的指令走，看不到作廢的是什麼 | — |
| D163 | 預設不預測，和 Step 32、33 的數字相同 | 既有的基線不變；要用再開 | — |
| D164 | IF 關著時認「哪一條」關的（流水號），不認種類 | 兩條同類的跳躍可以同時在管線裡 | — |

## 2026-12-24 設計（Step 35：CLINT、三種中斷與真的會停的 wfi）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D165 | `mtime` 每一步加 1，和 NPU 的週期同一個時間 | 第 10 節只有一種時間；Spike 是每 5000 條才加 50，所以有計時器的程式不和它逐指令比，只比結果 | — |
| D166 | `mtimecmp` 從 0 開始，開機時 MTIP 就是 1 | 和 Spike 相同；規格沒有規定初值，程式本來就要先設好再打開 MTIE | — |
| D167 | CLINT 只接受對齊的 4 位元組存取；沒有暫存器的位移是存取錯誤 | 寫錯位址馬上看得出來；RV32 的程式只用 `lw`、`sw` | 需要時放寬 |
| D168 | `wfi` 停住時 `minstret`、`mcycle` 都不加（取代 D66） | 這個模型的 `mcycle` 一直是「退休幾條」，發生例外的那一步也不加；停住的時間看 `mtime` | — |
| D169 | 醒來時先讓 `wfi` 退休，下一步才進 trap，`mepc` 是 `wfi` 的下一條 | 特權規格這樣寫：停住之後才來的中斷，在下一條指令之前進 trap | — |
| D170 | 等中斷一律「關中斷 → 查旗標 → `wfi` → 開中斷」 | 中斷落在任何位置都醒得來；`wfi_race.S` 逐一試，`wfi_race_bad.S` 是會睡死的寫法 | — |
| D171 | `time`、`timeh` 接到 `mtime`（D14 留到現在的那一項） | 有計時器了 | — |

## 2026-12-24 設計（Step 36：最小的工作切換）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D172 | 存檔放在工作自己的堆疊，32 個字；`x0`、`x2` 的空位放 `mepc`、`mstatus` | 排程器只要記一個 `sp`；和 FreeRTOS 的做法相同，下一步好對照 | — |
| D173 | 呼叫 `sched_run` 的程式也是一個被存起來的工作，其他人都做完才輪到它 | 不用另外寫「開始第一個工作」與「全部結束」的組合語言 | — |
| D174 | 主動讓出 CPU 用 CLINT 的 `msip` | Step 35 剛好有軟體中斷；走同一個入口，不用另一條路。FreeRTOS 用 `ecall`，下一步再看 | — |
| D175 | 進入點重設 `gp` | 被打斷的工作可以拿 `gp` 做別的事，排程器的 C 程式才讀得到全域變數 | — |
| D176 | 檢查暫存器的迴圈，準備與收尾都關中斷；有錯當場結束 | 錯的只會是迴圈裡被弄壞的那一個，才說得出是誰；切換本身壞了，`main` 的暫存器也不能信 | — |

## 2026-12-24 設計（Step 37：FreeRTOS 移植）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D177 | tick 當成 10 MHz 的 1000 Hz：10000 步一次 | 每個 tick 134 條、換工作約 260 條，佔不到 3 %；100 張影像的推論也有幾百個 tick，看得出換手 | — |
| D178 | 核心先合成一個 `.o`，不開 `-Werror`；自己寫的照樣開 | 第三方程式的警告不歸這個 repo 管（D3 的做法） | — |
| D179 | 子模組是空的時候，CMake 警告並略過 FreeRTOS 的韌體；`regress.sh` 仍然要求它 | 只想用模擬器的人不用多抓一個 repo；回歸不能默默少跑 | — |
| D180 | CI 不再用 `submodules: recursive`，兩個子模組分開抓 | FreeRTOS-Kernel 裡還有兩個別家移植層的子模組，用不到 | — |
| D181 | 出錯一律印一行原因、以非 0 結束：堆疊 91、assert 90、配置失敗 92、例外 93 | 預設是停在無窮迴圈，測試只會看到逾時 | — |

## 2026-12-24 設計（Step 38：FreeRTOS 上的 NPU 推論）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D182 | 逐層推論從 `npu_demo.c` 搬到 `tiny_cnn.c`，怎麼等由參數傳進去；`npu.c` 拆成 `npu_start`、`npu_finish` | 兩支韌體跑同一份流程，差別只有「等」 | — |
| D183 | 等 NPU 的逾時是 20 個 tick（200000 步），逾時先重設 NPU、清空號誌再回報 | 最長的一層不到 1000 步；遲到的號誌不能被當成下一層的 | — |
| D184 | 各工作的時間用 FreeRTOS 的 run-time stats，時鐘是 `mtime` | 核心本來就有的功能，換手時記一次 | — |
| D185 | 不做「短的層用輪詢、長的層去睡」 | 量出來這樣最好，但是這一步的目的是示範與量測；規劃裡沒有 | 之後有大模型時再做 |

## 2026-12-24 設計（Step 39：SystemC 起步）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D186 | 找不到 SystemC 時 CMake 警告並略過 `tlm/`；環境檢查與回歸仍然要求它 | 和 FreeRTOS 的子模組同一個做法（D179） | — |
| D187 | 延遲線的每一格各自一個 `SC_METHOD`（`sc_spawn`），登記的順序由參數決定 | 一格一個程序，才看得到執行順序的影響；寫成一個程序就示範不出來 | — |
| D188 | sanitizer 要關的兩個檢查寫在執行檔裡（`__asan_default_options`），不靠環境變數 | 直接執行、ctest、回歸都不會忘記設（D84 的補充） | — |
| D189 | 測試執行檔直接跑時，每個測試 fork 一個行程 | 模擬開始之後不能再建模組，一個行程只有一個排程器 | — |

## 2026-12-24 設計（Step 40：TLM 匯流排）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D190 | 找不到裝置、跨越邊界回 ADDRESS_ERROR；裝置拒絕回 GENERIC_ERROR；大小不支援回 BURST_ERROR。核心一律當成 access fault | 標準的意思就是這樣分；Hart 本來就只有一種 `AccessFault` | — |
| D191 | 載入 ELF、記錄結果、印訊息搬到兩個執行檔共用（`load_image`、`RunLog`、`cli.h`） | 要逐位元組相同，最可靠的是同一份程式 | — |
| D192 | 平台在建構時就要 ELF | 模組與接線要在模擬開始之前完成，而 RAM 切成幾塊由 tohost 的位址決定 | — |
| D193 | 匯流排與裝置的延遲參數預設是 0，一步固定 10 ns | 這一步的目標是和原本的模擬器相同；Step 42 才談匯流排的時間 | — |

## 2026-12-24 設計（Step 41：NPU、CLINT 與 quantum）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D194 | 核心在每個週期的開頭走一步，裝置的事件排在兩步的正中間 | 兩邊不會在同一個時刻動作，不用依賴 SystemC 先叫誰；也和原本「每一步之後 `tick()`」的意思相同 | — |
| D195 | 讀寫 NPU、CLINT 的暫存器一定先對時；RAM、console、tohost 不用 | 會自己隨時間改變的只有前兩個。輪詢因此永遠準，quantum 只影響被動等中斷的時機 | — |
| D196 | 停在 `wfi` 時先對時，再直接睡到中斷線改變；跳過的步數補記進統計 | 沒有東西可以先跑；步數要和原本相同 | — |
| D197 | 驗收用新的 `tests/test_tlm_fw.sh`，不是在 `test_npu_fw.sh`、`test_freertos.sh` 加參數（和規劃不同） | 直接比 stdout、stderr、逐指令紀錄，比「檢查碼、週期、中斷次數」更嚴格，一支腳本就涵蓋全部韌體 | — |
| D198 | NPU 用 RTL 時每次只排下一個時脈；`bitexact-tlm` 也收 `--npu-model=` | RTL 說不出還要幾個時脈；RTL 接進 SystemC 平台是業界常見的用法，只多幾行 | — |

## 2026-12-24 設計（Step 42：匯流排仲裁）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D199 | 取指令不經過仲裁（假設核心有自己的指令記憶體）；`Bus` 介面多一個 `fetch()` | 不然核心每個週期都佔著匯流排，固定優先權時 DMA 完全搬不動，和真的 SoC 差太遠 | — |
| D200 | 核心的一筆資料讀寫佔 1 個週期，就是那條指令本來的那一步 | 沒有人搶時 AT 和 LT 逐指令相同，兩邊才有共同的答案可以比 | — |
| D201 | 仲裁在週期過了 1/4 才決定，回應在最後一個週期的 3/4 送出 | 同一個週期的要求都看得到，結果和 SystemC 先執行誰無關；和 D194 同一個想法 | — |
| D202 | DMA 的突發用 `TLM_IGNORE_COMMAND`：只佔時間，內容仍由 NPU 模型在啟動、完成時讀寫 | 不用改 NPU 的數值部分；軟體約定（BUSY 時不碰那塊記憶體）讓兩種做法看不出差別 | 內容也跟著突發搬 |
| D203 | 一筆突發最多 16 個週期，一次搬運固定的 16 週期不佔匯流排 | 突發太長核心等太久；固定的那段是設定位址，不是搬資料 | — |
| D204 | `--bus=at` 不收 `--quantum`，NPU 只能用架構模型 | 每一筆都要排隊，核心不能先跑；RTL 的 DMA 自己照時脈走；功能模型沒有搬運的時間，量出來會像是沒有人搶 | — |
| D205 | 送出的要求不能收回：重設時那一筆照樣做完 | 真的協定（例如 AXI 的 VALID）也不准收回；自審抓到的錯就是這時候封包被下一筆蓋掉 | — |

## 2026-12-30 查證（規劃 Phase 11–12：QEMU 與 Linux 驅動）

這次只做規劃，不寫產品程式。查證機器同前（Ubuntu 24.04，x86_64，4 核心）。「實跑」表示用原型真的跑過；原型不入庫，之後的 Step 照規則先寫會紅的測試。

| 項目 | 版本（2026-12 時點） | 來源 |
|---|---|---|
| QEMU（上游） | v11.2.0（2026-12-16，`88504569ca`），整體授權 GPL-2.0 | `git ls-remote --tags https://github.com/qemu/qemu`（官方鏡像）、`VERSION`、`LICENSE`；實跑 |
| QEMU（apt） | 8.2.2 | 同 Step 1；只有現成的板子，不能加自己的裝置 |
| Linux 長期版 | 6.18.71（2026-12-23，`68322516d3`）；6.18 維護到 2028-12 | `https://github.com/gregkh/linux` 的 tag；kernel.org 的 releases 頁；實跑 |
| Linux 其他版本 | 主線 7.4；較新的長期版 7.3（維護到 2028-10） | 同上（沒有建置） |
| RISC-V Linux 編譯器（apt） | GCC 13.3.0（`gcc-riscv64-linux-gnu`） | `riscv64-linux-gnu-gcc --version`；核心 6.18 要求 8.1 以上（`Documentation/process/changes.rst`） |
| OpenSBI | v1.8.1，QEMU 內附 | 開機時印出的版本；實跑 |

這台機器的網路連不到 download.qemu.org、cdn.kernel.org、gitlab.com，所以原始碼都從 GitHub 的鏡像抓。QEMU 建置時要的子專案（`keycodemapdb` 等）預設從 gitlab.com 抓，改從 `github.com/qemu/` 抓 `.wrap` 檔寫的同一個 commit。GitHub Actions 的網路限制不同，Step 43 當天在 CI 上再確認一次。

### 實測確認的事

- **QEMU 建得起來也不慢**：只建 `riscv32-softmmu`、`riscv64-softmmu`，加 `--without-default-features`，設定 15 秒、編譯 1 分 41 秒（4 核心），執行檔去掉除錯資訊後一個 15 MB。
- **現成的板子跑不了我們的韌體**：`spike` 直接拒絕（「HTIF tohost must be 8 bytes」，因為 `crt0.S` 的符號沒有大小）；補上大小之後會印出正確的輸出，但不會結束，因為 HTIF 要等高的那 32 位元也寫了才動作，韌體只寫低的。`virt` 沒有 tohost。
- **換成自己的板子之後，韌體不改一行就能跑**：三支 C 程式的輸出相同；`npu_demo` 的輪詢、中斷、錯誤三種，與 FreeRTOS 的 `npu_rtos` 三種、`rtos_queue` 四種，除了統計行，輸出與結束碼都和 `bitexact run` 相同；100 張的 NPU 週期是 245300。
- **外殼可以直接用現有的 C++ 模型**：經過一層 C 介面，外殼的原型約 50 行；函式庫是 176 KB 的 `.so`，換掉它不用重建 QEMU。
- **官方測試**：CPU 選 `rv32i,m=on,zicsr=on,zifencei=on,zicntr=on,pmp=on` 時 67 支過 65 支。`ma_data` 是規格允許的差別（D11）；`instret_overflow` 不過，加 `-icount` 也一樣。
- **`tohost` 拖慢整頁**：`tohost` 在 0x80001000，`.data`、`.bss` 緊跟在後面。QEMU 一頁裡只要有裝置，整頁都走慢的路：`bench-O2.elf` 3.3 秒，把 `.data` 移到下一頁之後 0.11 秒（`bitexact run` 是 1.2 秒）。
- **`-icount shift=3` 加上一個週期 8 奈秒**，等於一條指令一個 NPU 週期：中斷版的指令數 7660333（模擬器 7660332），輪詢版 7864733（模擬器 7864432）。
- **寬度不對的存取**：在板子上對 NPU 讀 1 個位元組，核心收到 `mcause` = 5。但是經 qtest 做同一件事只會讀到 0、看不到錯誤，所以這一項要用指令測。
- **Linux**：從 `tinyconfig` 加一份小設定，核心 64 秒建好，映像 2.7 MB。原型驅動（約 50 行，沒有檢查參數）加上一般程式，開機到跑完 300 張、關機共 1.3 秒：2100 層和功能模型逐位元相同，答對 287 張，NPU 週期 735900。
- **除錯核心**（KASAN、lockdep、DMA 除錯）：2 分鐘建好，同一套跑 10.6 秒，沒有警告。KASAN 要先把 `tinyconfig` 的 `SLUB_TINY` 關掉，否則選項會被默默拿掉。
- **只建 `Image` 不夠**：沒有跑過 `make modules` 就沒有 `Module.symvers`，外部模組連結時每個核心函式都找不到。

### 讀原始碼確認的事

- `virt` 的位址表（QEMU 11.2 的 `hw/riscv/virt.c`）：UART 在 0x1000_0000（和我們的 console 相同）、virtio 到 0x1000_8FFF、第二個 UART 在 0x1000_A000、fw_cfg 在 0x1010_0000。NPU 的 0x1001_0000 是空的。PLIC 的中斷用掉 1–8、10–12、32–39、64–95，13 是空的。
- `CONFIG_KASAN` 在 RISC-V 只支援 64 位元核心（`arch/riscv/Kconfig`：`select HAVE_ARCH_KASAN if MMU && 64BIT`）。
- RISC-V 核心預設裝置的 DMA 和快取一致（`ARCH_DMA_DEFAULT_COHERENT`），裝置樹寫 `dma-noncoherent` 才例外。
- 寫驅動會用到的函式有些只給 GPL 模組用（例如 `__platform_driver_register`、`devm_platform_ioremap_resource` 是 `EXPORT_SYMBOL_GPL`），所以模組一定要標 GPL。

### 規劃時在現有程式裡發現的事（排進後續 Step，這次不修）

| 發現 | 現在有沒有影響 | 排到 |
|---|---|---|
| NPU 只檢查位址「在 RAM 裡」，輸出多長由層紀錄決定。Linux 上的程式把輸出放在緩衝區尾端，就會蓋到別人的記憶體：實測緩衝區外面有 495 個位元組被改掉 | 沒有：韌體自己先算過上限（`tiny_cnn.c` 的 `out_bound`），而且整台機器只有它一支程式 | Step 50：規格 1.4 加 DMA 視窗 |
| `fw/link.ld` 讓 `tohost` 和 `.data` 在同一頁 | 沒有：只在 QEMU 上變慢，答案不變 | Step 44：獨立一個 commit |
| `scripts/npu_fw_reference.py` 是把 C++ 功能模型的輸出排版，不是 NumPy 算的 | 沒有：功能模型另外由 `e2e-cnn` 和 NumPy 比。但 QEMU 裡裝的就是同一份 C++，只和它比等於自己比自己 | Step 46：加 `--numpy` |
| 每晚的 CI 要 39–55 分鐘（最近 6 次），上限設 60 分鐘 | 快碰到了 | Step 43：新項目放另一個 job |
| 這個 repo 是公開的，但沒有 `LICENSE` 檔 | 沒有寫授權，別人原則上不能用；和 GPL 的程式編在一起時，授權要相容才能發佈執行檔 | Step 43 之前由使用者決定（D217） |

### 決策

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D206 | QEMU 用腳本從原始碼建，釘 v11.2.0；自己的檔案放 `qemu/`，建置時放進去、套 patch；不 fork、不用 submodule | 和 Spike、Verilator 同樣的做法（D3、D80）；只有自己寫的部分進這個 repo，看得出改了什麼 | patch 變多到難維護時，改成自己的 fork |
| D207 | QEMU 裡只寫外殼，NPU 的暫存器與運算用現有的 C++ 模型，經一層 C 介面呼叫 | 同一個模型不寫兩份：用 C 重寫一次要多兩三個 Step，學到的和 Phase 3、4 重複，之後改規格還要改兩邊。答案對不對由 NumPy（`scripts/golden/`）判定，它本來就是另外寫的；Step 46 讓韌體與 Linux 的比對直接用它 | 想練習純 C 的裝置時，另外寫一個只有功能模型的版本，和這個互比 |
| D208 | 模型編成共享函式庫，QEMU 執行時才載入 | 改模型不用重建 QEMU；CI 的快取鍵是 `qemu/`、建置腳本與 `c_api.h` 三者的內容；介面帶版本號，載入時檢查，新舊混用會停下來而不是亂跑。這份函式庫固定不開 sanitizer：開了的話，沒開的 QEMU 載不進來 | 載入路徑造成麻煩時改成靜態連結 |
| D209 | 韌體用自己的板子 `-M bitexact`，Linux 用 `virt` 加一個 NPU；同一個外殼裝在兩塊板子上 | 韌體不改一行的前提是中斷直接接 MEIP、有 tohost；Linux 要的 PLIC、裝置樹、關機，`virt` 都有。同一個 IP 放進兩顆 SoC，外殼不該知道自己在哪裡 | 只做 `virt`，韌體另外改一版 |
| D210 | NPU 的一個週期預設 10 奈秒，用 QEMU 的虛擬時鐘；要可重現時用 `-icount` | 和 TLM 平台同一個數字（D193）；平常不需要 `-icount` 的代價 | — |
| D211 | Linux 用 64 位元（rv64），NPU 照舊是 32 位元的裝置 | KASAN 只支援 64 位元；apt 的編譯器與 C 函式庫只有 rv64 版，rv32 要自己建工具鏈；32 位元裝置配 64 位元核心是真實會遇到的情況，順便學 DMA 遮罩 | rv32 核心（一般程式的工具鏈用 Buildroot 建） |
| D212 | NPU 是平台裝置，用裝置樹描述，位址固定；不做成 PCI | SoC 裡的 IP 就是這樣接的；位址和規格相同；PCI 還要學組態空間與 MSI | — |
| D213 | 不用 Buildroot 與發行版：小設定的核心，加上自己寫的 `init` | 每一個檔案都看得懂；1.3 秒就跑完一次，回歸跑得起。Buildroot 會多一層要學的東西 | 需要很多現成的套件時再換 Buildroot |
| D214 | 驅動提供一個 misc 字元裝置，`ioctl` 加 `mmap` | 最少的核心概念就能做到正確。UIO 把暫存器整個交給一般程式，等於讓它能叫 NPU 寫任何記憶體；`drivers/accel` 是主線的正式位置，但要先學 DRM 的緩衝區管理 | 做完之後把 accel 當選修 |
| D215 | 每次 `open` 配一塊固定大小、連續、一致的緩衝區，程式只給位移 | NPU 沒有分散與聚集的能力，要連續的記憶體；程式看不到位址就不會給錯 | 要多塊時加上配置的 `ioctl` |
| D216 | 由硬體檢查 DMA 的範圍（規格 1.4 的兩個暫存器），不在驅動裡解析層紀錄 | 解析要在核心裡再寫一份，而且程式可以在檢查之後改掉內容；硬體檢查的是它自己讀到的那一份。也示範了模型的用途：做晶片之前就發現規格缺東西 | 驅動把層紀錄複製到程式改不到的地方，再自己算上限 |
| D217 | `qemu/` 用 `GPL-2.0-or-later`、核心模組用 `GPL-2.0-only`、共用標頭加 `Linux-syscall-note`；`regs.h` 與模型要用和 GPL-2.0 相容的授權；建出的 QEMU、核心映像不當成 CI 的產物上傳。其餘部分的授權由使用者在 Step 43 之前決定，建議 MIT 或 BSD-3-Clause | 編在一起的程式要發佈時，整體要能照 GPL 發佈；不發佈執行檔就先避開這個問題。這是工程上的整理，不是法律意見 | 整個 repo 都用 GPL-2.0-or-later |
| D218 | Phase 11、12 的回歸放在 CI 的另一個 job，跑的仍是同一支 `scripts/regress.sh`，用新的 `--group` 選（Step 43） | 現在的 job 快碰到 60 分鐘；兩個 job 同時跑，互不拖慢。只靠 `--only` 分不開：不加參數時會跑全部，而且不管跑哪一項都先要求 Spike 與 Verilator | 每晚版再拆 |

## 2026-12-30 查證（Step 43：從原始碼建 QEMU）

| 項目 | 版本（2026-12 時點） | 來源 |
|---|---|---|
| QEMU | v11.2.0 仍是最新的穩定版（`88504569ca`） | 開工當天重跑 `git ls-remote --tags https://github.com/qemu/qemu` |
| 建置要的套件（apt） | `libglib2.0-dev` 2.80.0、`libfdt-dev` 1.7.0、`python3-venv` 3.12.3 | `dpkg -l`；QEMU 的 `docs/about/build-platforms.rst` |
| 建置要的子專案 | 只有 `keycodemapdb`；其他用系統的或沒開 | `--disable-download` 建得起來 |

寫裝置時從 11.2.0 的原始碼確認的事（以 `include/` 與 `system/` 為準，網路上的舊教學常是舊介面）：

- 重設用 `ResettableClass` 的 `phases.hold`；`dc->reset` 那一種已經標成舊的（`include/hw/core/resettable.h`）。
- 標頭搬過家：`hw/core/sysbus.h`、`hw/core/boards.h`、`system/address-spaces.h`，舊名字找不到。
- 加屬性的函式多了一個型別參數（`QAPITypeInfo`）；單純的整數用 `object_class_property_add_uint64_ptr`，給欄位的位移就好，不用自己寫讀與寫。
- qtest 的讀寫從「第一個核心」的位址空間看出去（`system/qtest.c`）：板子上沒有核心時，QEMU 自己當掉。
- qtest 沒有「重設」這個命令，要走 QMP 的 `system_reset`；`RESET` 事件可能排在命令的回答前面。
- `libfdt-dev` 沒有 pkg-config 檔，檢查有沒有裝要真的編一個 `#include <libfdt.h>`。

### 決策記錄（Step 43）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D219 | 板子 `-M bitexact` 的骨架（RAM、一個核心、tohost）提早到 Step 43，位址用命令列給 | 接在固定位址上的裝置沒有板子就沒有位址，測不到；借 QEMU 現成的板子要改它既有的檔案。CLINT、UART、載入 ELF 照舊是 Step 44 | — |
| D220 | `--group` 只有 `core`、`qemu`、`all`；`linux` 到 Step 47 有項目時才加。`--only` 沒給組時由項目決定 | 空的一組永遠是綠的，會讓人以為驗過了 | — |
| D221 | 裝好的 QEMU 旁邊記一行「commit＋`qemu/` 與建置腳本的雜湊」；不一樣就重建。CI 的快取鍵也是這兩樣 | 只看 QEMU 的版本，改了自己的裝置卻測到舊的那一份 | — |
| D222 | 測試自己帶時限：一台 QEMU 最多活 60 秒 | QEMU 不回答時讀取會永遠等下去，回歸就停在那裡，沒有人知道卡在哪一項 | — |
| D223 | 整個 repo 是 MIT，`qemu/` 是 GPL-2.0-or-later（使用者 2026-12-30 決定 MIT）；著作權人寫 GitHub 帳號。補上影像資料集的出處（UCI，CC BY 4.0） | MIT 可以和 GPL 的程式編在一起；影像不是我們的，要寫出處 | — |

### 決策記錄（Step 44）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D224 | 韌體用 `-bios` 給；不跑開機 ROM，核心的 `resetvec` 直接設成 ELF 的入口 | RISC-V 的慣例是機器模式的程式用 `-bios`；少一段 ROM，重設後的暫存器就和模擬器相同 | — |
| D225 | 核心的選項寫死在板子裡（`rv32i` 加 `m`、`zicsr`、`zifencei`、`zicntr`、`pmp`），不靠命令列 | 忘了打選項就會測到另一台機器 | 要試別的組合時用 `-cpu` 加選項 |
| D226 | 和模擬器不同的官方測試寫成一張表，附理由；不同變成相同時也算沒過 | 例外表不會越來越舊，也不會拿來蓋掉新的錯 | — |
| D227 | 不需要 `qemu/patches/0002`：板子只用 QEMU 公開的函式，放在自己的目錄就好 | 少改一個 QEMU 的檔案，換版本時少一個衝突 | — |

### 決策記錄（Step 45）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D228 | 函式庫只露出一個函式，回傳一張帶版本號的函式指標表 | 只要查一次名字、不會撞名；版本是第一格，不同就停 | — |
| D229 | 函式庫的路徑由命令列給（`-M bitexact,npu-lib=…`）；沒給就是沒有 NPU 的板子，`run_qemu.sh` 會自己找並且說一聲 | 沒用到 NPU 的程式不必先建模型；路徑不寫死在執行檔裡，CI 的快取換了目錄也能用 | — |
| D230 | 模型丟例外時 QEMU 停機、結束碼 2，不當成存取錯誤 | 那是模型的錯，不是韌體的；之後的結果都不能信 | — |
| D231 | qtest 看不到的（存取錯誤、線有沒有接到核心）用組語程式測，模擬器與 QEMU 跑同一支 | 突變證明只有 qtest 會漏掉這三種錯 | — |

### 決策記錄（Step 46）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D232 | 啟動時一次算完，用 QEMU 的定時器排完成的時刻；忙的時候不重排、重設時取消 | 和規格第 10 節一致：軟體看得到的時刻都對，不必每個週期叫一次模型 | — |
| D233 | 週期長度是裝置的屬性 `ns-per-cycle`，預設 10 奈秒（和 TLM 平台相同） | `-icount` 時設成 1，就是「一條指令、一個週期」，核心的指令數能和模擬器比 | — |
| D234 | 隨機層的題目由 C++ 產生、答案由 NumPy 算，寫成一種檔案（BXRL） | 答案不能來自要測的那份程式；Phase 12 的驅動測試用同一批 | — |
| D235 | DMA 一次一個位元組，不改模型去成塊搬 | 54 萬次約 0.03 秒，不值得為它改規格與 `Bus` 的介面 | Phase 12 真的太慢再改 |

## 2026-12-30 查證（Step 47：RISC-V Linux）

| 項目 | 版本（2026-12 時點） | 來源 |
|---|---|---|
| Linux 長期版 | v6.18.71 仍是 6.18 最新的（`68322516d3`） | 開工當天重跑 `git ls-remote --tags https://github.com/gregkh/linux` |
| 編譯器（apt） | `gcc-riscv64-linux-gnu` 13.3.0，附的 C 函式庫是 lp64d | 實跑 |
| initramfs 的格式 | cpio newc | 核心的 `Documentation/driver-api/early-userspace/buffer-format.rst` |

### 決策記錄（Step 47）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D236 | 合併設定之後逐行檢查，少一項就不建 | 核心的設定工具會默默拿掉相依沒滿足的選項；加 `CONFIG_KASAN=y` 實測就是這樣。除錯工具沒開卻以為開著，比沒有更糟 | — |
| D237 | 成功要同時滿足三件事：init 印出 `result 0`、QEMU 正常結束、沒有 panic | 關機與 panic 的結束碼都是 0，單看哪一個都不夠 | — |
| D238 | init 由 `run_linux.sh` 每次現編（約 0.1 秒），initramfs 用自己的 Python 打包 | 沒有放舊的問題；少一個 `cpio` 套件，內容每次相同 | 客體的程式變多時改用 CMake 建 |
| D239 | 給程式的參數經核心命令列傳，不能有空白與引號，先擋下來說清楚 | 核心用空白切開參數；默默切錯比不支援更難查 | 要傳複雜的參數時放進檔案 |
| D240 | 回歸新增 `--group linux`，CI 多一個 job；`qemu-build` 兩組都有 | 三個 job 同時跑，互不拖慢；用同一份 QEMU 的快取 | — |

## 2026-12-31 查證（Step 48：核心模組）

| 項目 | 版本（2026-12 時點） | 來源 |
|---|---|---|
| Linux、QEMU | v6.18.71、v11.2.0 都仍是最新的 | 開工當天重跑 `git ls-remote --tags` |
| `virt` 板子的 `0x1001_0000`、中斷 13 | QEMU 11.2.0 都沒有用到 | `hw/riscv/virt.c` 的位址表、`include/hw/riscv/virt.h` |
| sparse（apt） | 0.6.4；不認得核心給的 `-march=…_zicsr_zifencei`，包一層把它拿掉 | 實跑 |

### 決策記錄（Step 48）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D241 | `virt` 的 NPU 用板子的選項 `npu-lib=` 打開，沒給就和原本完全相同；`0002` 這個 patch 只有接線 | 和 `-M bitexact` 同一個寫法；沒有 NPU 的測試（驅動不該被叫）也要能跑 | — |
| D242 | 測試專用的行為（假的 ID）是裝置的 `x-test-…` 屬性，用 `-global` 給 | QEMU 用 `x-` 表示不保證的選項；不必改板子 | — |
| D243 | 會抓錯的核心是另外一份，模組各配各的編；回歸兩份都跑 | 只測除錯的那一份，會漏掉只在正常時序出現的錯；設定不同，結構的排列就不同 | — |
| D244 | 核心印出 WARNING、BUG、Oops 就算沒過，由 `run_linux.sh` 判斷，不靠每支測試自己記得檢查 | 一般程式看不到核心的抱怨；忘了檢查的那一支會一直是綠的 | — |
| D245 | 核心模組不進 CMake，用核心自己的建置系統，由 `scripts/build_driver.sh` 包起來 | 模組的編譯選項由核心的設定決定，自己抄一份遲早會不一樣 | — |
| D246 | CMake 加 `BITEXACT_TESTS`，Linux 那一組關掉它 | 那一組只要 NPU 的模型，不該要求裸機的編譯器與 GoogleTest | — |
| D247 | sparse 與 checkpatch 進回歸 | 有一種錯只有靜態檢查看得出來（見 baseline）；檢查一般程式的位址有沒有用錯，第 51 步更需要 | — |

### 決策記錄（Step 49）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D248 | 模組分成 `npu_main.c`（找裝置）、`npu_hw.c`（暫存器、記憶體、中斷）、`selftest.c`；只有 `npu_hw.c` 碰暫存器 | 核心規定模組的名字不能和它的其中一個檔案相同，本來就要改名；之後的介面（Step 51）只叫 `bitexact_npu_run()` | — |
| D249 | 自我測試的題目與答案用 `request_firmware` 從檔案讀，格式沿用 Step 46 的 BXRL | 不必把資料編進模組；隨機層的檔案也能直接用 | KUnit |
| D250 | 小 CNN 的題目由 Python 產生（`scripts/cnn_layers.py`），週期用 `report_npu.py` 的公式 | 整條標準答案都沒有用到 C++ 的模型 | — |
| D251 | 時限預設 10 秒，可以用模組參數改 | 規格允許的最慢一層要 2.7 秒，見 baseline | — |
| D252 | 讓 NPU 不回應的參數是「第 N 次啟動」（`x-test-hang=N`），不是從頭到尾都不回應 | 才測得到「放棄之後，下一層照樣成功」 | — |
| D253 | `DMA_LIMIT` 是最後一個可以碰的位元組（含），重置值 0xFFFFFFFF | 32 位元放得下「全部都可以」，舊的韌體不受影響；寫成「下一個」就要 33 個位元，或者讓 0 有特別的意思 | 基底加大小：大小同樣放不下 2^32 |
| D254 | 不在視窗裡和不在 RAM 裡用同一個錯誤碼 | 對軟體來說都是「這個位址不能碰」，修法也相同；規格的檢查順序不必多一步 | 需要分辨時再加一個錯誤碼 |
| D255 | 驅動要求 NPU 的版本是 1.x 而且不比 1.4 舊 | 更早的 NPU 沒有視窗，寫進去也不會報錯：驅動會以為有保護，其實沒有 | 讀回 `DMA_LIMIT` 看寫不寫得進去 |
| D256 | 自我測試自己試著寫出緩衝區，用另外借的一塊（前後各留一塊填滿固定的值） | 這道門壞掉時，正常的層照樣全對；一定要特地去闖才知道。真的緩衝區外面是別人的，不能拿來試 | 只在主機的單元測試裡試：驅動漏設視窗就看不到 |
| D257 | 驅動只檢查「寫進暫存器會變成別的意思」的參數（位移、邊長、zero point、保留欄位），其餘交給 NPU 回答 | 規則只有一份，不會兩邊不一樣；NPU 的範圍檢查（規格 7.5）保證傷不到別人 | 驅動全部檢查：要在核心裡解析層紀錄 |
| D258 | 兩種錯誤分開：`errno` 是沒有送成功，`error` 欄位是 NPU 自己說的 | 程式要知道是「重送有用」還是「內容錯了」 | 全部轉成 `errno`：NPU 的七種錯誤會擠成同一個 EINVAL |
| D259 | 私有的對應（`MAP_PRIVATE`）直接拒絕 | 寫下去會變成程式自己的一份，NPU 看不到，錯誤看起來像層紀錄壞了 | 放行、寫在文件裡 |
| D260 | 裝置檔維持預設的權限（只有 root 能開），不限制開幾塊緩衝區 | 每開一次就佔 256 KiB 不能換出的記憶體；開放給所有人之前要先有上限 | 每個使用者一個額度 |
| D261 | 關掉「從 /sys 單獨拿掉驅動」 | 那條路不管有沒有人開著檔案；卸載模組則會先數 | 自己數人頭、把裝置標成「已經不在」：每個操作都要多檢查一次 |
| D262 | `linux/uapi/` 的標頭用 GPL-2.0-only WITH Linux-syscall-note 或 MIT | 核心的介面標頭慣例；一般程式 include 它不該被迫用 GPL | — |
| D263 | 核心設定加上 `FUTEX` 與 `MULTIUSER` | 沒有前者，C++ 的程式一開始就被中止；沒有後者，每一支程式都是 root，權限測不出來 | — |
| D264 | `NpuSession` 只認得「一層」，網路怎麼接由應用程式決定 | 別的模型格式、別的網路也能用同一個函式庫 | 直接收模型檔：綁死在這一種格式 |
| D265 | 送不進去丟 `std::system_error`，NPU 說不行丟 `NpuLayerError` | 兩種錯誤的處理方式不同；用例外就不會有人忘了看 `error` | 回傳錯誤碼 |
| D266 | `EINTR` 不在函式庫裡自動重送 | 應用程式可能就是要用訊號停下來；要自動重送的，把處理函式設成 `SA_RESTART` | 函式庫裡用迴圈重送 |
| D267 | 自己排隊（串列加上每人一個 completion），不用核心的 mutex | mutex 為了整體快，讓剛放開的人可以馬上再拿：量到一半的層插隊，另一半大多等兩倍久 | ticket lock：等的時候不能睡 |
| D268 | 做到一半只理會要殺掉程式的訊號；被殺掉時重設 NPU，這一層作廢 | 一層最多幾秒，為了一般的訊號重做不划算；完全不理的話，NPU 卡住時 `kill -9` 要等到逾時 | 等它做完再還緩衝區：不必重設，但卡住時一樣要等 |
| D269 | 離開隊伍一律叫醒最前面的人，不分是誰離開 | 多叫一次沒有作用，少叫一次就全部停住；少一種情況就少一種寫錯的機會 | 只有最前面的人離開時才叫 |
| D270 | 平常的核心就打開 `SMP`，要幾顆由 QEMU 的 `-smp` 決定 | 同一份核心，一顆與四顆都能測；核心映像多 230 KB | 另外建一份 |
| D271 | 每晚的壓力測試放在 Linux 的 job，不放進 `scripts/nightly_random.sh` | 那支腳本要 Spike 與 RTL，Linux 的 job 兩樣都沒有 | — |
| D272 | DMA 視窗的檢查做進 RTL（使用者 2026-12-31 要求）；D82 的其他部分照舊：暫存器、層紀錄的解析、其他啟動檢查留在 C++ | 這一項是保護，寫在外殼裡的話，做成晶片就沒有了；其他幾項是「說清楚哪裡錯」，錯了不會寫壞別人的記憶體 | 把前端整個寫成 RTL：另開一個 Step |
| D273 | 用 C_START 的 4 個週期輪流查 4 段，共用一個加法器；全部查完才開始搬 | 週期數不變（規格 7.5）；視窗外連讀都不讀。每一段搬之前才查的話，發現輸出不行時已經讀了層紀錄與輸入 | 時脈太高、一個週期算不完時，C_START 加 1 |
| D274 | 「要搬的輸入」與「整個輸入」都查 | 規格 7.2 查的是整個張量；只查它的話，保護就靠 C++ 沒有把長度算小 | 規格改成只查用得到的列：會改到既有的行為 |
| D275 | RTL 模式時 `NpuDevice` 不查輸入與輸出的視窗，也不去試讀視窗外的位元組；層紀錄照查 | 外殼先攔掉的話，整個裝置的測試就測不到電路。層紀錄是外殼自己要讀的，誰讀誰先查 | — |
| D276 | 位址、長度與視窗在 start 時記進電路自己的正反器，檢查與搬運都用這一份 | 「檢查的」和「使用的」不是同一份就有空隙（Step 50 的同一個道理）；原本只靠「忙的時候接腳不能變」的約定，斷言盯得住模擬，盯不住晶片 | 只寫在規格裡當約定：省 225 個正反器 |

## 2026-12-31 查證（Step 55：合成）

| 項目 | 版本（2026-12 時點） | 來源 |
|---|---|---|
| Yosys | 0.72（`fef57373cb`，ISC） | `git ls-remote --tags`；0.67 起內建 slang，可以直接讀這個 repo 的 SystemVerilog |
| OpenSTA | 3.2.0（`a8e96b3dc3`，GPL-3，不打 tag） | GitHub master 當天的最新 commit、`sta -version` |
| CUDD | 3.0.0（`f54f533303`，BSD） | OpenSTA 需要的函式庫 |
| 元件庫 `sky130_fd_sc_hd` | `ac7fb61f06`（Apache 2.0） | google/skywater-pdk-libs-sky130_fd_sc_hd；428 種元件，沒有拉線的統計模型 |
| 組 `.lib` 的腳本 | `7198cf6471`（Apache 2.0） | google/skywater-pdk 的 `scripts/python-skywater-pdk` |
| 現成的 SRAM | `ebfbf5775c`（Apache 2.0） | efabless/sky130_sram_macros：一個週期最多一讀一寫加一讀；2 KB 的一塊 683.1 × 416.54 µm |

### 決策記錄（Step 55）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D277 | 用 Yosys 直接讀 `rtl/`，不先轉成 Verilog、不改 RTL | 使用者要的是「現在的 RTL」有多大；改了才讀得進去的話，量的就不是同一份 | 內建的 slang 讀不了時，用 sv2v 轉。Yosys 建不起來時，PyPI 的 `yowasp-yosys` 是同一個版本，幾秒就裝好，但是慢三倍以上 |
| D278 | 元件庫用 SkyWater 130 奈米，典型與最慢兩個條件 | 有公開授權、官方來源、完整時序資料的製程很少；130 奈米很舊，但是比例與瓶頸的排名一樣看得出來 | ASAP7（7 奈米，學術用） |
| D279 | 記憶體和運算邏輯分開合成、分開列；時序分析時記憶體用量到的延遲 | 混在一起時，記憶體會蓋掉其他全部的數字；每次重跑也要多等很久 | — |
| D280 | 每個模組保留界線再合成 | 打散之後分不出誰多大；代價是跨模組的化簡做不到，會稍微大一點、慢一點 | 另外跑一次打散的，只看總和 |
| D281 | 網表要跑原本給 RTL 的測試 | 工具讀錯一行，量的就是別的電路；測試現成，只要換掉裡面 | Yosys 的等價檢查（沒有試；很寬的乘法器通常證不出來） |
| D282 | 合成不放進 CI；回歸只測腳本怎麼讀、怎麼算 | 建工具要半小時，RTL 不變數字就不變。改 RTL 時照 `docs/setup.md` 重跑一次 | 每週跑一次，工具用快取 |
| D283 | 這一步只量、不改 RTL，瓶頸列成建議 | 使用者只要求看；改除法或再量化會動到規格的週期，要先決定 | — |

D100（組合邏輯讀記憶體）、D103（緩衝區開很多讀取埠）、D111（除法一個週期做完）原本都寫「要合成時再換」。這一步合成了但沒有換（D283；D111 在 Step 56 換了，見 D285）；各自的代價現在有數字，在 `docs/baseline.md` 的 Step 55 與 `phase13.md` 的建議。

### 決策記錄（Step 56：把除法與再量化切成好幾個週期）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D284 | 再量化切成 4 段、3 排正反器，每個週期照樣收一個新的位置 | 切完 13.8 ns，已經排在池化（15.7 ns）後面，再切時脈不會變快；乘法與捨入各自一段是因為它們最長 | 改了池化與輸入之後再切一段 |
| D285 | 平均池化的除法一個週期算商的一個位元，共 8 個週期；取代 D111 | 一張影像只除 8 次，省面積比省週期划算；平均的絕對值最多 128，8 個位元剛好 | 乘以倒數：要一張表，還要證明每一種個數都不差 1 |
| D286 | 除的時候池化停住，管線清空之前下一塊不載入 | 控制只多一個計數器與一個狀態。重疊的話，除法省 32 個週期（1.3%）、再量化最多省 39 個（1.5%），但「哪個值屬於誰」要另外記 | 週期比時脈重要的時候再做 |
| D287 | 規格升到 1.5，`VERSION` 跟著改成 0x105 | 軟體讀得到 `CYCLES`，週期變了就是看得到的改變；驅動接受 1.4 以上的 1.x，不用改 | — |
| D288 | 累加器有沒有溢位照舊在讀出來的那個週期判斷；累加值與它的位址在那個週期也接出來給測試 | 溢位的時間不變；測試比對累加值的方式不用跟著管線改 | — |
| D289 | 除法獨立成 `rtl/avg_div.sv` | 單獨測得到每一個總和；合成時面積與路徑也分得開，不必再叫工具把它拆出來 | — |
| D290 | 以前的教學章不改，從第 56 章起用新的數字 | 每一章釘在當時的 commit，裡面的指令與輸出要對得起來；目錄上註明 | — |

### 決策記錄（Step 57：池化、讀輸入、再量化一起切）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D291 | 切到和讀權重（WBUF）那條一樣長就停 | 使用者指定這三條；它們切到 11 ns 以下時，沒有在範圍裡的讀權重（10.83 ns）就成了天花板，再切只會多花週期 | 要再快：權重的位址也先記進正反器，或把緩衝區改成 SRAM 的讀法 |
| D292 | 讀輸入只提早第 0 列一個週期，其他列不動 | 只有第 0 列讀出來就直接進 PE；其他列本來就先進斜切的延遲線。這樣不多花任何週期，也不用讓載入與流過重疊 | 每一列都多一排正反器：每一塊 K 多 1 個週期，小 CNN 多 36 個（1.4%） |
| D293 | PPU 分成「讀」與「比較、寫」兩段；下一格的位址在前一個週期先算好 | 位址、IBUF、比較、寫入各佔一份，在中間切一刀最平均；位址先算好，正反器的個數和以前一樣 | — |
| D294 | 再量化在「右移並捨入」之後再切一刀，每個輸出塊多 1 個週期 | 合成試過兩種不多花週期的改法都沒有變短：右移的遮罩先算好存起來（14.05 ns），捨入改成先加再移（16.14 ns）；原本是 13.81 ns | 把乘法拆成兩段：現在它是 10.0 ns，還不是瓶頸 |
| D295 | 驅動的測試從 `regs.h` 讀現在的規格版本，不再寫死 | Step 56 改版本時漏了它，CI 才抓到 | — |

### 決策記錄（Step 58：緩衝區與累加器換成 SRAM）

| 編號 | 決策 | 理由 | 後備 |
|---|---|---|---|
| D296 | 用 efabless/sky130_sram_macros 的兩塊現成 SRAM（2 KB、1 KB，一讀寫埠加一讀埠），只釘版本、不入庫 | 和標準元件同一個製程，版圖畫好了，面積可信；Apache 2.0。照元件庫的作法：官方有完整的來源 | 用 OpenRAM 自己產生剛好的大小：要整套 PDK 與版圖工具 |
| D297 | SRAM 的延遲不用附的 `.lib`，改成假設下降緣之後 3 ns（最慢的條件 6.3 ns），並報告錯多少會翻盤 | `.lib` 的 0.4–0.5 ns 是公式估的（產生它的紀錄寫 Analytical model enabled）；3 ns 是同一包 Verilog 模型寫的。查到的實測只到 34 MHz，而且含了晶片上的長線，分不出 SRAM 自己的極限 | 用 SPICE 模擬關鍵路徑；`scripts/synth.py --access` 可以換別的假設 |
| D298 | IBUF 存 4 份，一列陣列一個專用的埠 | 第 (p, k) 的 8 個點在記憶體裡不一定相鄰（depthwise 一個都不相鄰）。1 份要多等約 450 個週期（17%）、2 份約 128 個（5%）；判斷標準是一張影像的時間。4 份沒有仲裁，週期公式最簡單 | 面積優先時改成 1 份：一個埠一個週期讀一段相鄰的位元組，段數多就多等 |
| D299 | 卷積與全連接的權重改成一個週期載入陣列的一行 | 檔案裡同一個通道的權重排在一起，一行的 8 個剛好相鄰，WBUF 一份就夠；週期數不變，只多一組 2 選 1。depthwise 反過來排，照舊一列 | 改模型檔的排法：韌體、功能模型、NumPy 全部要跟著改 |
| D300 | 累加器只存乘積和，讀出來才加 bias | 乘積和不超過 29 位元，32 位元寬的 SRAM 就放得下；溢位照舊看加完 bias 的值，答案與 `ERR_OVERFLOW` 都不變 | 第 33 個位元另外用正反器存 |
| D301 | 給位址的控制比資料通路早 2 個週期（前面、後面兩份控制訊號），不在每一塊等 | 一塊只多 2 個週期，不是每一小塊都多。只有「再量化讀累加器」不能提早：P = 1 時上一筆才剛寫進去 | — |
| D302 | SRAM 的值先選好位元組再存進正反器 | IBUF 的 8 個埠少存 960 個位元；選擇器約 1 ns，在半個週期裡放得下（SRAM 3.5 ns 以內出值） | SRAM 更慢時先存再選：可以多讓出約 1.3 ns |
| D303 | 往外搬多一個 `mem_wvalid`：資料沒準備好，外部記憶體不能收 | 值要從 SRAM 先讀出來。規格第 9 節的記憶體先等 16 個週期，不會遇到；測試裡快慢不定的記憶體會 | 規定外部記憶體至少等 2 個週期：又多一條要記得的約定 |
| D304 | 合成腳本不再量「用正反器堆的記憶體」，`syn/memories.json` 刪掉 | 新的 RTL 沒有那種記憶體了；舊的數字留在 baseline 與 `docs/_src/runs/` | 量 Step 57 以前的版本時，用當時的腳本 |
