# 驗收基線與踩坑紀錄（append-only）

規則：只往後追加，不回頭改舊數字。數字錯了就追加一筆更正，寫明「那次不算數」與原因。
踩坑寫成「原本以為什麼 → 實際上」。下一個 Step 開工前先讀這份。

---

## Step 1 — 環境盤點與版本查證（2026-12-19）

### 環境檢查（本機：Claude 的雲端開發機）

指令：`scripts/check_host_env.sh`，結束碼 0。

```text
PASS  os                           Ubuntu 24.04.5 LTS
PASS  gcc                          13.3.0
PASS  g++                          13.3.0
PASS  clang                        18.1.3
PASS  clang++                      18.1.3
PASS  cmake                        3.28.3
PASS  ninja                        1.11.1
PASS  git                          2.43.0
PASS  gtest                        1.14.0
PASS  riscv64-unknown-elf-gcc      13.2.0（rv32im/ilp32 → ELF32 RISC-V）
PASS  riscv64-unknown-elf-objdump  2.42
PASS  spike                        Spike RISC-V ISA Simulator 1.1.1-dev
PASS  dtc                          1.7.0
PASS  qemu-system-riscv32          8.2.2
PASS  python3                      3.13.18
PASS  numpy                        2.5.3

FAIL 0、WARN 0
```

### 腳本測試

指令：`tests/test_check_host_env.sh`，11 個情境全過（結束碼 0）。
每個情境在 `scripts/check_host_env.sh` 寫好之前都先跑過一次，全部失敗（結束碼 127，腳本不存在）。

```text
PASS  全部工具都在 → 結束碼 0
PASS  少了交叉編譯器 → FAIL、結束碼 1
PASS  交叉編譯器編不出 ELF32 → FAIL
PASS  交叉編譯器編譯失敗 → FAIL
PASS  Spike 不在 → FAIL、指向 setup.md
PASS  CMake 太舊 → FAIL、印出實際版本
PASS  GoogleTest 不在 → FAIL
PASS  QEMU 不在 → WARN、結束碼 0
PASS  Ubuntu 版本不同 → WARN
PASS  NumPy 不在 → FAIL
PASS  未知參數 → 結束碼 2
通過 11、失敗 0
```

### 踩坑

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| Spike 的 `configure` 只要 Boost regex 就夠 | 預設也要 Boost.Asio，只裝 `libboost-regex-dev` 時 configure 直接失敗 | `--without-boost --without-boost-asio --without-boost-regex`，寫進 `scripts/build_spike.sh` |
| `git clone` Spike 就能建置 | `berkeley-softfloat-3` 是 submodule，沒拉下來 `make` 會找不到 `softfloat.h` | 腳本裡 `git submodule update --init` |
| `make -C isa XLEN=32` 就能建出 RV32 測試 | 預設也建 `-v-`（虛擬記憶體）版，需要 C 標頭而失敗 | Step 6 只建 `-p-` 目標 |
| `gcc-riscv64-unknown-elf` 自帶 C 函式庫 | 沒有：`#include <string.h>` 找不到；picolibc 要另裝，且 `printf` 要程式自己提供 `stdout` | Step 9 照 ROADMAP 自寫最小函式庫（決策 D4） |
| 測試的假 PATH 用 `command -v` 找真的 coreutils 就好 | 開發機的 shell 可能把 `rm` 之類包一層 wrapper；`env -i` 之後 wrapper 失效，`rm: command not found` | 測試只從 `/usr/bin:/bin` 取基本工具 |
| 用 `-Ttext=0x80000000` 就能讓程式放在 Spike 的 RAM | 連結器把第一個段落對齊到 4 KB 分頁，往前推到 `0x7ffff000`，Spike 回報「Memory address 0x7ffff000 is invalid」 | 教學用的小程式加 `-Wl,-N`（與 `-Wl,--no-warn-rwx-segments`）；riscv-tests 有自己的 link.ld，不受影響 |

### Spike 建置腳本

- `scripts/build_spike.sh /tmp/spike-test-prefix`：結束碼 0，耗時 3 分 45 秒（real；4 核心）。
- 同一個 prefix 再跑一次：印「spike 已建好」，結束碼 0（冪等）。

### Spike 行為（之後 Step 5–7 的對照）

- 寫 `tohost = 1`：Spike 結束碼 0。寫 `tohost = 7`：印 `*** FAILED *** (tohost = 3)`，結束碼 3。
- `--log-commits` 先印開機 ROM 在 `0x1000` 的 5 條指令，再跳到 ELF 入口。

### 教學書的讀者（2026-12-19，使用者回答）

| 項目 | 回答 |
|---|---|
| C++ | 用過，大多是經典 C++（C++11 以前），寫應用程式（例如 Qt App），很少往底層做 |
| RISC-V | 沒碰過 |
| 相關技術 | 懂皮毛：用 vibe coding 做過 STM32 專案、用過 VS Code + PlatformIO；沒聽過 CMSIS-NN |
| 目的 | 轉領域：C-Model 或晶片驗證，目前都不懂 |
| 計算機結構 | 學校念過（經典 5 級管線），快忘光了 → 從原理講起 |
| 寫法偏好 | 盡量多畫圖解釋，文字只是輔助 |

### 教學書工具

- `scripts/build_book.py`：從 `docs/_src/*.html` 模板產生 `docs/*.html`；節錄、行號引用從原始檔逐字取（釘版本後用 `git show <commit>:<path>`）。
- `scripts/check_book.py`：死鏈與錨點、章節鏈互連、節錄逐字比對、行號引用、SVG 結構契約、模板重建一致。
  （incremental-html-textbook skill 提到的 `check_book.py` 不在手邊，這是本 repo 自己寫的等價版本。）
- 第一章 `check_book.py`：檢查 2 頁、節錄 81 行，全過。故意改壞一行節錄、拿掉一個 SVG 文字的 class、改壞一個錨點，三者都被抓到（結束碼 1）。
- 渲染：開發機沒有可用的瀏覽器（Playwright 下載瀏覽器被網路擋下），7 張 SVG 用 `rsvg-convert` 套上解析後的 CSS 轉成 PNG 看過；整頁版面沒有在瀏覽器裡看過。

### Step 1 自審之後（同一個 PR）

- `tests/test_check_host_env.sh`：15 個情境全過（新增 4 個，都先紅過：版本指令失敗、spike 沒有釘版本紀錄、spike 是釘住的 commit、objdump 讀不出版本）。
- 本機 `check_host_env.sh` 多了 `spike-commit` 一項：`54903acfd2`，PASS。

---

## Step 2 — 專案骨架、建置、CI（2026-12-19）

### 回歸（本機）

指令：`scripts/regress.sh`，結束碼 0。

```text
PASS  env-check-tests          2s
PASS  line-endings             2s
PASS  book                     1s
PASS  build-gcc                0s
PASS  unit-gcc                 0s
PASS  build-clang              0s
PASS  unit-clang               0s
PASS  regress-self-test        26s

通過 8、失敗 0
```

### 回歸（CI，GitHub Actions `ubuntu-24.04`）

- run 50509920371：環境檢查全過；回歸 `book` 與 `regress-self-test` FAIL（淺層 clone 裡沒有第一章釘住的 commit）。
- run 50510892348（加 `fetch-depth: 0` 之後）：環境檢查全過、回歸 8 項全過，和本機相同。runner 的版本表在 planning-review。

### 先紅的證據

| 測試 | 怎麼紅的 |
|---|---|
| `test/test_smoke.cpp` | 先寫成期待 `"9.9.9"`，ctest 1 項 Failed，再改成 `"0.1.0"` |
| `tests/test_regress.sh` 5 個情境 | `regress.sh` 寫好之前全部失敗（結束碼 127） |
| `tests/test_line_endings.sh` | 故意加一個 CRLF 的 `crlf_demo.txt` → 結束碼 1 並列出檔名 |
| `tests/test_check_host_env.sh`「clang 連不到 sanitizer runtime」 | sanitizer 檢查寫好之前 FAIL |

`tests/test_check_host_env.sh` 目前 16 個情境全過（Step 1 的 15 個＋sanitizer 一個）。

### 踩坑

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 裝了 `clang` 就能用 `-fsanitize` | Ubuntu 24.04 的 sanitizer runtime 在 `libclang-rt-18-dev`；GCC 過、clang 在連結時找不到 `libclang_rt.asan-x86_64.a` | setup.md、CI 加套件；環境檢查加 `sanitizer-gcc`、`sanitizer-clang` |
| CI 的 checkout 和本機的 clone 一樣 | `actions/checkout` 預設淺層 clone，只有最新 commit；第一章釘住的 commit 不在 | `fetch-depth: 0`（決策 D8） |
| CI 失敗也會存快取 | `actions/cache` 只在 job 成功時存；第一次綠燈之前每次都重建 Spike（約 4 分鐘） | 不用處理，記下來 |
| 錄實跑輸出不會有 CR | bash 的錯誤訊息原樣帶著 CR，換行檢查抓到錄下的檔案 | 錄之前經過 `cat -v` |
| `cp --parents` 能把工作目錄蓋到 clone 上 | clone 裡已有的 dotfile 報「File exists」 | 改用 `tar` 搬 |
| clang-format 的行寬照字數算 | 照位元組算，中文註解被拆行 | `ReflowComments: false`（決策 D9） |
| UBSan 會把每個 UB 都回報 | 加了 `-fno-sanitize-recover=all` 時只回報第一個就中止，而且 `-O2` 下哪個先被回報不一定照原始碼順序 | 教學章的示範用預設（回報後繼續）；專案維持第一個錯就中止 |

### 其他

- 第一章 `docs/step01.html` 的整頁版面：使用者 2026-12-19 在瀏覽器裡看過，回覆「還不錯」。
- 第二章的 9 張 SVG 用 `scripts/render_svgs.py` 轉成 PNG 看過；整頁版面待使用者看。

### Step 2 自審之後（同一個 PR）

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| `{ scripts/regress.sh; } > regress.txt` 能錄下完整回歸 | shell 先清空 `regress.txt`，回歸裡的 `book` 讀到空檔而 FAIL；錯誤訊息又引用了標記文字，標記「剛好」對上，教學書檢查沒抓到 | 先寫暫存檔再 `mv`；輸出塊的標記支援 `^` 比對行首，第二章改用行首標記 |
| ctest 沒找到測試會失敗 | 預設回 0（「No tests were found」） | `--no-tests=error`；`test_regress.sh` 加「拿掉 gtest_discover_tests」情境，先紅過 |

- `tests/test_regress.sh`：6 個情境全過。
- `regress.sh` 的「量不到」檢查多了 python3 與各編譯器。

---

## Step 3 — 指令解碼器（2026-12-19）

### 驗收

- 向量表：`scripts/gen_decode_vectors.py` 產生 `test/vectors/decode.txt`，462 筆、47 種指令（RV32I 40＋Zicsr 6＋`fence.i`），資料檔 15,611 位元組。
  兩次產生的 md5 相同（`0fb3810af34dbd29da8c1658110ae365`）。標準答案來自 `riscv64-unknown-elf-as`／`objdump -M numeric,no-aliases`（binutils 2.42）。
- 解碼測試 13 個全過（Debug + ASan/UBSan，GCC 與 clang）：向量表逐筆、每個 Op 至少一筆、I/S/B/J/U 立即數邊界（每個位元單獨為 1）、暫存器欄位兩端、14 種保留編碼、ECALL/EBREAK 的保留欄位。
- 回歸 9 項全過（新增 `decode-vectors`：重產向量表並逐位元組比對）。

### 先紅的證據

- 解碼器先寫成永遠回傳 `ILLEGAL` 的空殼：14 個測試中 10 個失敗（剩下的 4 個是「非法編碼要被拒絕」類、煙霧測試）。
- 「非法編碼」那 4 個另外用突變證明會紅：讓 OP 的 funct7 = 0000001 也被當成基本指令，`DecodeIllegal.ReservedEncodings` 失敗並印出「2000033：……卻解成 add」。突變沒有入庫。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| include/bitexact/decode.h | 65 |
| src/decode.cpp | 184 |
| CMakeLists.txt（修改） | 3 |
| 合計 | 252（預估約 250） |

### 踩坑

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| objdump 的運算元欄只有運算元 | x0 為基底時多一段註解 `# 0 <.text>`，產生腳本解析失敗 | 解析前去掉 `#` 之後的文字 |
| CSR 立即數版本的 rs1 欄位保留原始位元比較方便 | 向量表（objdump）沒有 rs1，兩邊對不上；那 5 個位元不是暫存器編號 | rs1 留 0、zimm 放 imm（介面寫在 decode.h） |
| 測試裡的常數表沒用完沒關係 | clang 的 `-Wunused-const-variable` 在 `-Werror` 下失敗，GCC 不報 | 刪掉沒用到的常數 |

### 範圍說明

- `fence.i`（Zifencei）不在 ROADMAP 列的 40＋6 條裡，但 `rv32ui-p-fence_i` 會用到，這一步一起解碼。
- MRET、WFI 先當非法（Step 5、18）；MUL 等 M 擴充先當非法（Step 8）。

### Step 3 自審之後（同一個 PR）

- 解碼測試從 13 個增為 15 個：J 格式補齊每一個位移位元（原本只測 5 個），新增 I／S 與 U 格式的「每個位元單獨為 1」。
  上面「I/S/B/J/U 立即數邊界（每個位元單獨為 1）」那一句，在自審之前只有 B 格式成立；現在五種都成立。
- 新測試的先紅證據（突變，沒有入庫）：J 的 imm[11] 改從 bit 21 取 → `JFormatEachBitAlone` 失敗；U 的遮罩少了 bit 31 → `UFormatEachBitAlone`、`UFormatKeepsUpperBits` 失敗；S 的 imm[4:0] 少取一位 → `SFormatJoinsTwoPieces`、`IAndSFormatEachBitAlone` 失敗。
- `regress.sh` 把 RISC-V 的 as／objdump 列入「量不到就回 2」的工具；產生腳本在組譯或反組譯失敗時回 2，不再丟出 Python 的 traceback。

## Step 4 — 執行核心、匯流排與記憶體（2026-12-19）

### 驗收

- 單元測試 54 個全過（Debug + ASan/UBSan，GCC 與 clang）；這一步新增 38 個：`HartTest` 28、`HartProgram` 1、`Ram` 4、`SystemBus` 5。
- 驗收程式 `test/asm/sum_1_to_10.S`（7 條指令、28 位元組）由 CMake 用 `riscv64-unknown-elf-gcc -march=rv32i -nostdlib -Wl,-Ttext=0x80000000` 組譯、`objcopy -O binary` 轉成純二進位，載進 RAM 執行：33 步停在 `done`，`x10 = 55`。
- 回歸 9 項全過（項目不變；`regress.sh` 與 `check_host_env.sh` 多檢查 `riscv64-unknown-elf-gcc`／`objcopy`）。
- 未對齊的載入／儲存回報例外（cause 4／6，tval = 位址），和 Spike `54903acfd2` 預設一致：在 Spike 上跑 `lw a0, 1(t1)` 得到 `trap_load_address_misaligned`、`tval` 為該位址。

### 先紅的證據

- 先接上空殼實作（`step()` 什麼都不做、`SystemBus` 一律回 AccessFault、`Ram` 讀回 0）：38 個新測試中 37 個失敗。
- 剩下的 `HartTest.ResetState` 在空殼下就會過（建構子是骨架的一部分），另外用突變證明會紅：重置 PC 改成 `reset_pc + 4` → 失敗。
- 實作完成後的突變（沒有入庫），每個都至少讓一個測試紅：x0 不丟、JALR 不清最低位、JALR 先寫 rd、SRA 當 SRL、BLT 當無號、LB／LH 不延伸、儲存不查對齊、AUIPC 不加 PC、SLL／SRL 不遮移位量（UBSan 報 `shift exponent 33 is too large`，測試程式中止）。
- 「SLTIU 當有號比較」的突變第一次沒有任何測試紅：原本的測試值在有號、無號下答案一樣。補上四組答案不同的值後才紅（見踩坑）。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| include/bitexact/device.h、bus.h、ram.h、hart.h | 12 + 26 + 16 + 37 = 91 |
| src/bus.cpp、ram.cpp、hart.cpp | 36 + 28 + 141 = 205 |
| 合計 | 296（預估約 350） |

測試另計：`test_hart.cpp`、`test_bus.cpp`、`encode.h`、`fake_bus.h`。

### 踩坑

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 分支測試的「最遠往前」用 B 型立即數的上限 +4094 | 目標必須 4 位元組對齊（沒有 C 擴充），+4094 會觸發指令位址未對齊例外；實作對，測試錯 | 測試改成 +4092，註解寫明原因 |
| SLTIU 的測試挑幾個一般值就夠 | 測試值在有號、無號下答案相同，「SLTIU 當有號比較」的錯誤抓不到 | 每一對有號／無號指令都補上答案不同的值 |
| 少寫 `& 31` 會被一般的測試抓到 | x86 的移位指令本身只看低 5 位元，不開 sanitizer 時 `1u << 33` 碰巧得到 2 | 單元測試一律在 UBSan 下跑；章裡用 `shift_demo.cpp` 示範 |
| 空殼建構子用不到參數沒關係 | `-Wunused-parameter` 在 `-Werror` 下編譯失敗，跑到的是舊的執行檔 | 突變時看清楚建置有沒有成功再看測試結果 |

### 範圍說明

- CSR 指令在 Step 5 之前一律當非法指令（cause 2），ECALL／EBREAK 只回報 cause 11／3，不跳 `mtvec`。
- `FENCE`、`FENCE.I` 當成 nop：單一 hart、沒有快取。
- `.clang-format` 加了 `AllowShortCaseLabelsOnASingleLine`（決策 D10），`src/decode.cpp` 跟著重新排版（只有空白與換行，行為不變；第 3 章節錄釘在舊 commit，不受影響）。

### Step 4 自審之後（同一個 PR）

- 單元測試從 54 個增為 55 個：新增 `HartTest.RegisterIndexOutOfRangeThrows`。`reg()` 改用 `x_.at(i)`、`set_reg()` 先檢查編號再轉 `uint8_t`，超過 31 都丟 `std::out_of_range`（原本 `set_reg(261, v)` 會被截成 5、寫到 x5）。
  新測試在修正前失敗。上面「新增 38 個」「54 個全過」是自審之前的數字；現在新增 39 個、共 55 個。
- `run_sum.cpp` 打不開檔案、檔案是空的或大於 RAM 時印出原因、回 2（原本會在空的 RAM 上跑出一個看不懂的非法指令例外）。
- `docs/_src/runs/step04/record.sh` 每一段先寫暫存檔，結束碼和預期一樣才換掉入庫的輸出；`mkdir` 移進第一段，和章裡的貼上執行塊逐字相同。
- 沒有採納：沒有交叉工具鏈時 CMake 設定直接失敗。測試是預設建置的一部分，驗收測試不能在少了工具時默默跳過；錯誤訊息指向 `scripts/check_host_env.sh`。

## Step 5 — CSR、M-mode trap 與 tohost（2026-12-19）

### 驗收

- 單元測試 87 個全過（Debug + ASan/UBSan，GCC 與 clang）。這一步新增 33 個：`CsrFile` 7、`CsrInsnTest` 8、`TrapTest` 7、`TrapProgram` 1、`ToHost` 9、`DecodeSystem` 1；刪掉 Step 4 的 `HartTest.CsrInstructionsAreIllegalUntilStep5`（CSR 指令現在合法）。
- Step 4 的例外測試改寫：例外不再「停在原地」，改成檢查 PC = mtvec、mepc = 出事的指令、mcause、mtval。
- 驗收程式 `test/asm/trap_mcause.S`：處理程式讀 mcause、寫 `(mcause << 1) | 1` 到 tohost（固定位址 0x80001000）；模擬器回報「失敗於第 2 項」，mepc = 0x8000000c（全 0 的字），9 步內結束、只 trap 一次。
- 解碼器認得 `mret`；向量表重產為 463 筆、48 種指令。
- 回歸 9 項全過。

### 先紅的證據

- 空殼實作（`CsrFile` 讀寫都失敗、trap 不改 PC、`ToHost` 什麼都不做）：新增的 32 個（不含解碼器那一個）中 28 個失敗，被改寫的 Step 4 例外測試 7 個也失敗。
- 在空殼下會過的 4 個另外用突變證明會紅：`ToHost.StartsRunning`（初始狀態改成 Passed）、`ToHost.ZeroAndTheHighWordDoNothing`（寫 0 也觸發；高半部也觸發）、`CsrFile.UnknownCsrsDoNotExist`（不存在的 CSR 讀成 0）、`CsrFile.ReadOnlyCsrsRejectWrites`（拿掉唯讀檢查**而且**讓 mhartid 可寫：兩者只做其中一個時另一個會擋住，屬於等價突變）。
- `DecodeSystem.MretAndItsReservedNeighbours` 與向量表在解碼器改之前失敗。
- 實作後另跑的突變，每個都至少讓一個測試紅：重置時 MPP = 0、「要不要寫」看值不看欄位、mret 不設 MPIE、例外的指令也退休、寫計數器不優先、tohost 結果不黏住。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| include/bitexact/csr.h、trap.h、tohost.h | 53 + 18 + 20 = 91 |
| src/csr.cpp、trap.cpp、tohost.cpp | 82 + 18 + 24 = 124 |
| hart、decode 的修改 | 約 +30 |
| 合計 | 約 245（預估約 250） |

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| ROADMAP 列的 CSR 清單就夠 riscv-tests 用 | `env/p/riscv_test.h` 的 `DELEGATE_NO_TRAPS` 在改 mtvec **之前**寫 mie；mie 不存在會 trap 回上一段，無窮迴圈 | 實作 mie（存 MSIE、MTIE、MEIE 三個位元，Step 18 才有作用） |
| 規格要求的唯讀 ID 只有 mhartid | 特權規格要求 mvendorid、marchid、mimpid、mhartid 都要有（可以讀成 0） | 四個都實作、都讀成 0 |
| mcycle 要另外想一套算法 | Spike 的 `execute.cc` 把 mcycle 和 minstret 都照退休的指令數加（註解：CPI = 1），寫入的那條指令不加 | 照做 |
| 測試檔的暫存器常數多宣告幾個沒關係 | clang 的 `-Wunused-const-variable` 在 `-Werror` 下失敗（第 3 章同一個坑） | 刪掉沒用到的 `t1`；回歸的 build-clang 抓到 |

### 範圍說明

- 只有 M-mode：MPP 固定 11；satp、medeleg、mideleg、PMP、mstatush、mip 不存在（非法指令）。
- mtvec 只支援 direct 模式（D12）；中斷（Step 18）若需要 vectored 模式再加。
- tohost 只接受對齊的 32 位元存取，其他大小回報存取錯誤（D13）；偶數非 0 的值（Spike 的系統呼叫）回報「不支援」並停下。
- `misa` 這一步只有 I；Step 8 加上 M 時要一起改成 0x40001100。

### Step 5 自審之後（同一個 PR）

- 單元測試從 87 個增為 88 個：新增 `CsrInsnTest.WriteFromOutsideAnInstructionDoesNotEatTheNextIncrement`（修正前失敗：minstret 讀到 100 而不是 101）。
  原因是「這條指令寫過計數器」的紀錄只在退休或例外時清掉，模擬器在兩步之間直接寫計數器也會被當成指令寫的。修正：`step()` 開頭呼叫 `CsrFile::begin_instruction()` 清掉紀錄。
  上面「新增 33 個」「87 個全過」是自審之前的數字；現在新增 34 個、共 88 個。
- `hart.h` 裡「唯一丟掉 x0 寫入」的註解被 clang-format 搬到 `exec_csr` 旁邊，放回 `write_rd`。
- 沒有採納：mtvec 還沒設定就出事時會跳到 0、一直取指令錯誤、蓋掉第一次的 mcause。硬體與 Spike 都是這樣；在 `trap.h` 註明執行器要記下第一次 trap 的原因（Step 6 的 `bitexact run` 會做）。

## Step 6 — ELF 載入與官方一致性測試（2026-12-20）

### 驗收

- 官方 riscv-tests（submodule 釘在 `d11abcf`，env `6de71edb14`）的 rv32ui-p 43 個、rv32mi-p 16 個，共 59 個：**58 個通過、0 個失敗、1 個略過**（`rv32ui-p-ma_data`，理由見下方「範圍說明」）。
  通過的清單：rv32ui-p 的 simple、add、addi、and、andi、auipc、beq、bge、bgeu、blt、bltu、bne、fence、fence_i、jal、jalr、lb、lbu、lh、lhu、lw、ld_st、lui、or、ori、sb、sh、sw、st_ld、sll、slli、slt、slti、sltiu、sltu、sra、srai、srl、srli、sub、xor、xori；
  rv32mi-p 的 breakpoint、csr、mcsr、illegal、ma_fetch、ma_addr、scall、sbreak、shamt、lw/lh/sh/sw-misaligned、zicntr、instret_overflow、pmpaddr。
- 單元測試 103 個全過（Debug + ASan/UBSan，GCC 與 clang）。這一步新增 15 個：`Elf` 7、`System` 5、`CsrFile` 3。
- `tests/test_run_riscv_tests.sh` 9 個情境全過（用 riscv-tests 的 env 自己寫的「通過」「第 3 項失敗」「無窮迴圈」三個測試）。
- 回歸 11 項全過（新增 `runner-tests`、`riscv-tests` 兩項）。
- 命令列：`bitexact run <elf> [--max-insns N]`，預設上限 1,000,000 步；腳本用 100,000 步（最長的測試約 600 步）。

### 先紅的證據

- **第一次跑整套官方測試**（實作完 ELF 載入與 `bitexact run`、還沒補任何 CSR）：59 個中 **55 個通過、4 個失敗**。
  失敗的是 `rv32ui-p-ma_data`（非對齊）、`rv32mi-p-breakpoint`（第 2 項）、`rv32mi-p-zicntr`（第 2 項）、`rv32mi-p-pmpaddr`（第 1 項）。後三個是第 5 章 CSR 清單的漏洞，見「踩坑與發現」。
- 空殼實作（`load_elf` 丟例外、`System::run` 回逾時）：新增的 12 個 Elf／System 測試 11 個失敗；剩下的 `Elf.MissingFile` 用突變證明會紅（檔案不存在時丟 `std::runtime_error` 而不是 `ElfError`）。
- 新增的 3 個 CSR 測試在補 CSR 之前失敗。
- 腳本測試的突變：假的 `bitexact` 一律回 0 → 4 個情境失敗；腳本忽略結束碼 → 1 個情境失敗。

### Spike 對照（`rv32ui-p-ma_data`）

同一個 ELF：

| 執行方式 | 結果 |
|---|---|
| `spike --isa=rv32i_zicsr --priv=m` | `*** FAILED *** (tohost = 668)`，結束碼 156 |
| `spike --isa=rv32i_zicsr_zicclsm --priv=m` | 結束碼 0 |

668 = 1337 >> 1，1337 是 riscv-tests 的「遇到無法處理的例外」；156 = 668 mod 256。也就是 Spike 預設和本模型一樣把非對齊讀寫當例外，這個測試只對支援 Zicclsm 的硬體有意義。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| include/bitexact/elf.h、system.h | 18 + 31 = 49 |
| src/elf.cpp、system.cpp | 103 + 74 = 177 |
| src/main.cpp（命令列） | 約 +55 |
| csr.h／csr.cpp（補 CSR） | 約 +50 |
| 合計（產品程式碼） | 約 330（預估約 200） |
| scripts/run_riscv_tests.sh | 73 |

超出預估的原因：ELF 的錯誤訊息逐項說明（7 種拒收原因）、`System` 這一層（RAM 的兩個視窗加 ToHost）原本沒算進 ROADMAP 的預估，以及官方測試逼出來的三組 CSR。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 第 5 章的 CSR 清單夠官方測試用 | `zicntr` 讀 cycle／instret（0xC00、0xC02 與高半部） | 加成 mcycle／minstret 的唯讀別名；time（0xC01）要有計時器，留到 Step 18（D14） |
| 沒有 PMP 的 CSR 也沒關係 | `pmpaddr` 寫 pmpaddr0 全 1、讀回來算粒度；CSR 不存在就失敗 | pmpcfg0–3、pmpaddr0–15 當 WARL 儲存，粒度 4 位元組，鎖定位元 L 固定 0（D15） |
| `breakpoint` 在 tselect 不存在時會自己跳過 | 它沒先設 mtvec 就寫 tselect（和第 5 章 mie 同一種情況），CSR 不存在就 trap 回上一段 | tselect 只能是 0、tdata1 讀 0（type = 0，「沒有 trigger」），測試看到就跳過那一段（D16） |
| `-Ttext=0x80000000` 就能把小 ELF 放進 RAM | ld 把第一個段對齊到 0x7ffff000（ELF 標頭也算進段），超出 RAM 下限 | 改用和 riscv-tests 相同寫法的連結腳本 `test/asm/elf_sample.ld` |
| 回歸自我測試複製整個 repo 沒問題 | `tests/test_regress.sh` 的 `fresh_copy` 連子模組一起複製，子模組裡有 CRLF 檔案，換行檢查失敗 | `fresh_copy` 排除 `third_party/`（換行檢查本來就只管自己的檔案） |
| 官方測試在原始碼目錄建就好 | 在 `third_party/` 底下建會改變子模組的狀態（`git status` 不乾淨） | `make -C build/riscv-tests -f <子模組>/isa/Makefile src_dir=…`，產物全在 `build/` |

### 範圍說明

- **`rv32ui-p-ma_data` 略過**：ROADMAP 寫「rv32ui-p 全部通過」，這一項沒做到，照實記錄。它期待硬體直接做非對齊讀寫（Zicclsm）；規格允許「直接做」或「回報例外」，本模型照 D11 選例外（和 Spike 預設一致，上表）。rv32mi 的四個 `*-misaligned` 測試走的就是例外路徑，全過。腳本每次都印出 SKIP 和理由，結束碼不受影響。
- 只建 `-p-` 的測試；`-v-`（虛擬記憶體）版不在範圍內。
- 沒有 tohost 符號的 ELF 載入器照常載入，但 `bitexact run` 拒絕執行（結束碼 2），因為沒辦法知道結果。
- time CSR（0xC01）讀取仍是非法指令，Step 18 加計時器時一起做（D14）。

### Step 6 自審之後（同一個 PR）

- 單元測試從 103 個增為 106 個（上面「新增 15 個」「103 個全過」是自審之前的數字；現在新增 18 個）：
  `Elf.SymbolTableMustLinkToAStringTable`（符號表的 sh_link 必須連到 SHT_STRTAB）、`Elf.NoProgramHeadersIgnoresTheirOffset`（e_phnum = 0 時不檢查 e_phoff）、`System.FailedLoadLeavesRamUntouched`（全部檢查完才寫 RAM）；`System.RecordsTheFirstTrap` 加上最後一次 trap 的檢查。四個在修正前都失敗。
- `bitexact run` 失敗或逾時時，除了第一次 trap，也印出最後一次 trap（兩者不同時）。riscv-tests 的第一次 trap 幾乎都是開機時試探 mnstatus，最後一次才是測試自己的處理程式接手之後的事。
- `--max-insns` 只收十進位數字：`strtoull` 會接受 `-1` 並變成 2^64 − 1。`tests/test_run_riscv_tests.sh` 加一個情境（共 10 個），修正前結束碼是 0。
- `scripts/regress.sh` 在子模組沒有初始化時回 2（量不到）並提示 `git submodule update --init --recursive`，原本會照常建置、最後把兩項記成失敗（回 1）。`tests/test_regress.sh` 加一個情境（共 7 個）；修正前的腳本沒有提早結束。
- `run_riscv_tests.sh` 替換路徑時把路徑加引號，避免 `[`、`*` 被當成萬用字元。
- 沒有採納：
  - 用 e_flags 拒收有 RVC 位元的 ELF。試做之後官方的 `rv32mi-p-ma_fetch` 被拒收：它的 e_flags 就有 RVC，程式先讀 misa 確認沒有 C 擴充再決定怎麼測。所以不看這個位元，遇到壓縮指令時照樣是非法指令例外。
  - 「超出檔案」的訊息一律寫 ELF 標頭：每張表在讀之前都先用 `need()` 整段檢查、訊息寫出是哪張表，所以讀單一整數時只有標頭可能超出。在 `Reader` 的註解寫明。

## Step 7 — 與 Spike 逐指令比對（2026-12-20）

### 驗收

- 官方 riscv-tests 59 個（rv32ui-p 43、rv32mi-p 16，含上一步略過的 `ma_data`）**全部和 Spike 逐指令相同**：從 ELF 入口到第一次寫 tohost，每一條退休指令的 PC、指令字、寫入的暫存器與值、CSR 寫入、記憶體位址與寫入值都一樣。最短 `rv32ui-p-simple` 80 條，最長 `rv32ui-p-and` 524 條。
- Spike 的設定（D17）：`--isa=rv32i_zicsr_zicntr --priv=m --triggers=0`。
- 單元測試 125 個全過（新增 19 個：`TraceFormat` 6、`CommitTest` 8、`System` 2、`CsrFile` 3；`CsrFile.UnknownCsrsDoNotExist` 拿掉 mstatush）。
- `tests/test_diff_trace.py` 19 個、`tests/test_diff_spike.sh` 10 個情境全過。
- 回歸 14 項全過（新增 `diff-trace-tests`、`diff-spike-tests`、`spike-diff`）。

### 先紅的證據

- **第一次比對**（模型只加了紀錄，還沒補任何 CSR；Spike 用 `--isa=rv32i_zicsr_zicntr --priv=m`，沒有 `--triggers=0`；比對工具暫時把 mstatush、tcontrol 當成「只有 Spike 有」不比）：**56 個相同、3 個不同**。
  - `rv32mi-p-breakpoint` 第 76 條：Spike 在 0x800001b0 寫 tcontrol，我們 trap 跳過（Spike 預設有 4 個 debug trigger）。
  - `rv32mi-p-instret_overflow` 第 74 條：Spike 在 0x800001a8 寫 mcountinhibit，我們 trap 跳過。
  - `rv32mi-p-mcsr` 第 81 條：讀 marchid，我們 0、Spike 5。
- 空殼實作（`format_commit` 回傳空字串、`csr_name` 一律 unknown、Hart 不填紀錄）：新增的 14 個格式與 Commit 測試 13 個失敗。剩下的一個 `CommitTest.WriteToX0IsNotRecorded` 用突變（寫 x0 也記）證明**紅不了**：`rd = 0` 本身就是「沒有寫」的表示法，記不記都一樣。這個測試沒有意義，刪掉；x0 不印由表示法保證，寫在 `Commit` 的註解。
- `System.TraceHasOneLinePerRetiredInstruction` 在空殼（不寫紀錄）下失敗；`System.TraceSkipsInstructionsThatTrap` 用突變（trap 的那一步也印）證明會紅。
- 新增的 3 個 CSR 測試與 2 個 Commit 測試（mret 印 mstatush、常數 CSR 不印）在實作前失敗。
- `tests/test_diff_trace.py` 在空殼（什麼都不做、結束碼 0）下 17 個中 15 個失敗（當時 17 個，之後改寫成 19 個）；在空殼下會過的兩個用突變證明會紅：解析器把所有行都當成指令 → `test_other_lines_are_not_commits` 失敗；計數器、ID 的讀值照樣比 → 3 個測試失敗。
- `tests/test_diff_spike.sh` 對空殼腳本（一律結束碼 0）6 個情境失敗；其餘 4 個是 `bitexact run --trace` 的命令列情境，實作前 `--trace` 是不認得的參數（用法錯誤）。另外這支測試抓到 `diff_spike.sh` 自己的 bug：不是 ELF 時 `readelf` 失敗，在 `pipefail` 下結束碼變成 1 而不是 2。

### 突變實驗（不入庫，`docs/examples/step07/mutate_sra.sh` 可重現）

把 `SRA` 改成邏輯右移，跑 `rv32ui-p-sra` 的差分比對：

```text
DIFF     rv32ui-p-sra
    不同：第 77 條（上一條 pc=0x800001ac）
      pc=0x800001b0（0x40c5d733）
      x14：本模型 0x40000000，Spike 0xc0000000
```

第 77 條是第 3 項的 `sra a4, a1, a2`（0x80000000 右移 1 位）。第 2 項的 `sra`（第 71 條）移 0 位，改壞的指令碰巧算對，所以沒有分歧。`bitexact run` 只說得出「第 3 項失敗（tohost = 7）」。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| include/bitexact/trace.h、src/trace.cpp | 25 + 49 = 74 |
| hart（填紀錄）、csr（mstatush、mcountinhibit、常數 CSR） | 約 +45 |
| system、main（`--trace`） | 約 +30 |
| 合計（產品程式碼） | 約 150（預估約 120） |
| scripts/diff_trace.py、diff_spike.sh（不計入預估） | 約 150 + 58 |

超出預估的原因：命令列改成順序不拘的選項解析、第一次比對逼出來的兩個 CSR。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 官方測試全過，比對應該也會全過 | 開機程式在 mtvec 保護下碰的 CSR（tcontrol、mcountinhibit），一邊有一邊沒有時兩邊都「通過」，但走的路不同 | 補上 mcountinhibit、mstatush；Spike 加 `--triggers=0`（D17、D18） |
| Spike 的 debug trigger 和我們的 D16 一樣 | Spike 預設 4 個 trigger：tdata1 存得住、有 tcontrol；`--triggers=0` 時 tdata1、tdata2 才是常數 0（讀 Spike 的 `csr_init.cc`） | 比對時用 `--triggers=0`；對常數 CSR 的寫入不印（Spike 也不印） |
| marchid 讀 0 是對的，比對會一樣 | Spike 的 marchid 是 5（登記給 Spike 的編號） | 模型不改；比對時 mvendorid、marchid、mimpid 的讀值不比（D19） |
| 計數器可以逐指令比 | Spike 先跑開機 ROM 的 5 條，minstret 永遠多 5 | 讀計數器的值不比，寫進去的值照樣比；計數規則由單元測試負責（D19） |
| `spike … 2>&1 >/dev/null \| head` 可以錄輸出 | head 讀夠就關掉管線，Spike 收到 SIGPIPE，結束碼 141 | 先寫到檔案再 head |
| 環境檢查的測試加一個假 readelf 就好 | 同一個 readelf 也被用來確認交叉編譯器編出 ELF32；新的假工具蓋掉舊的，「全部工具都在」的情境失敗 | 同一個假 readelf 兩種用法都支援（`--version` 印版本，其他印 ELF 標頭） |

### 範圍說明

- 離線比對：兩邊各跑完再比，紀錄檔放暫存目錄（`--keep` 可以留下）。邊跑邊比的 co-simulation 留到需要時（例如 Step 18 有中斷時）。
- 第 6 章圖 6.1 的「506 步」改成實際的 508 步（第 6 章定稿前補 CSR 讓 `rv32ui-p-add` 少了兩次 trap，圖裡的數字沒跟著改）。

### Step 7 自審之後（同一個 PR）

- `diff_trace.py`：
  - 計數器的 `csrw`／`csrwi` 寫進去的值改回照樣比（原本連寫入一起不比，和說明不符）；只有讀到的值、以及由舊值算出的 `csrs`／`csrc` 不比。改了之後 59 個仍然全部相同。
  - 兩邊都沒寫 tohost（都跑到步數上限）時只比到較短的一邊：Spike 的上限包含開機 ROM，本模型的包含發生例外的步數，行數本來就差幾條。
  - 新增 3 個測試（共 22 個）：`test_counter_writes_from_a_register_are_compared`、`test_both_hit_the_step_limit` 在修正前失敗；`test_both_hit_the_limit_but_differ_before_it` 是防護。
- `bitexact run --trace`：寫紀錄失敗時（`fprintf` 留下的錯誤旗標或 `fclose` 失敗）回 2；`tests/test_diff_spike.sh` 加「`--trace /dev/full` → 2」。這個情境在修正前就會過（緩衝區在 `fclose` 才寫出），屬於防護。
- `diff_spike.sh`：同名的 ELF（不同目錄）紀錄檔加編號，不會互相蓋掉；新情境在修正前失敗（共 12 個情境）。
- `run_riscv_tests.sh` 建置前先清空 `tests.list`：建置失敗時 `spike-diff` 讀到空清單回 2，不會拿舊的 ELF 去比。
- `format_commit` 改成一段一段接到 `std::string`，不再用固定 160 位元組的緩衝區（現在的行都放得下，但沒有防護）。
- `CsrFile.McountinhibitStopsTheCounters` 加上「寫 mcountinhibit 的那條指令自己照舊值計數」的檢查。
- 沒有採納：寫 mcountinhibit 的那條指令改用新值計數。Spike 的 `execute.cc` 在執行指令之前讀 mcountinhibit（第 229 行），和本模型一樣；加上測試把這個行為固定下來。

## Step 8 — RV32M（乘除法）（2026-12-20）

### 驗收

- 官方 rv32um-p 8 個（mul、mulh、mulhsu、mulhu、div、divu、rem、remu）全過；官方測試共 67 個：66 個通過、1 個照規格略過（`ma_data`，同 Step 6）。
- 67 個官方測試全部和 Spike 逐指令相同；Spike 改用 `--isa=rv32im_zicsr_zicntr --priv=m --triggers=0`（D17 預告的改法）。
- 掃描程式 `test/asm/muldiv_sweep.S`：18 個邊界值兩兩組合、8 條指令，2592 個結果；3896 條指令和 Spike 逐指令相同。
- 單元測試 135 個全過（新增 10 個：`MulDivTest` 9、`MulDivProgram` 1）；其中參考函式比對 80 個值兩兩組合 × 8 條指令 = 51200 組。
- 解碼向量改用 `-march=rv32im_zicsr_zifencei` 重產：495 筆、56 種指令（原本 463 筆、48 種）。
- `misa` = 0x40001100（I、M）。回歸 14 項全過；spike-diff 那一項現在比 67 個官方測試加上掃描程式。

### 先紅的證據

- 解碼器只加了 enum 與名稱、Hart 把 8 條指令當非法（空殼）：`DecodeVectors.EveryVectorDecodesLikeTheAssembler` 失敗；新增的 10 個 `MulDiv*` 測試 9 個失敗；`misa` 相關的 4 個測試（CsrFile 2、CsrInsn 1、Commit 1）失敗。
- 在空殼下會過的 `MulDivTest.WritesToX0AreDiscarded` 用突變證明會紅（MUL 直接寫 `x_[rd]`、不經過 `write_rd`）。
- **官方測試**：用 Step 7 的 bitexact（沒有 M）跑新加的 rv32um，8 個全部失敗：`tohost = 1339`（= 2 | 1337，第 2 項遇到無法處理的例外，也就是非法指令），`bitexact run` 把它當成 (n << 1) | 1 解讀而印出「第 669 項」。
- **未定義行為的突變**（`docs/examples/step08/mutate_overflow.sh` 只改 `/tmp` 裡的副本，repo 的程式碼不動）：拿掉 DIV 的溢位判斷，Debug 建置跑掃描程式，UBSan 停在 `src/hart.cpp:220:67: runtime error: division of -2147483648 by -1 cannot be represented in type 'int'`，結束碼 1。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| src/hart.cpp（8 條指令與兩個小函式） | 約 +35 |
| src/decode.cpp、include/bitexact/decode.h | 約 +15 |
| src/csr.cpp（misa） | 1 |
| 合計（產品程式碼） | 約 50（預估約 100） |

比預估少：乘法用 64 位元的乘積取高低半部，四條各一行；除法的特殊情形各兩個判斷。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 官方 rv32um 就夠了 | 除法 4 條各只有 9 組、乘法各 34–36 組；除以 0 與溢位各只有一兩組 | 自己寫規格表的單元測試、51200 組參考比對、2592 個結果交給 Spike |
| 失敗時印的「第 669 項」是測試編號 | riscv-tests 遇到無法處理的例外時寫 `TESTNUM | 1337`，不是 `(n << 1) | 1` | 記下來；第 8 章常見錯誤也寫了。之後若常見再讓 `bitexact run` 認得 1337 |
| 突變腳本用 sed 刪一行就好 | clang-format 把一行的 `if … else` 拆成多行，sed 的樣式對不上，突變沒發生 | 腳本刪完先 `grep` 確認真的刪掉，沒刪到就停下 |

### 範圍說明

- 沒有模擬乘除法的週期數：指令集模擬器一條指令一步（mcycle 跟 minstret 一樣加 1）。
- 不做 A、F／D、C 擴充。

### Step 8 自審之後（同一個 PR）

- `docs/examples/step08/mutate_overflow.sh` 確認突變有發生的那一行原本寫成 `! grep -q …`：bash 在 `set -e` 下不理會以 `!` 開頭的命令，sed 沒刪到時腳本照樣跑未改的程式、結束碼 0（把 sed 的樣式故意改成對不上，實際跑過：結束碼 0）。改成 `if grep -q …; then … exit 2; fi`，同樣情況現在印出「突變沒發生」、結束碼 2。
- 上面「未定義行為的突變」那一條的說明改成「只改 /tmp 裡的副本」（原本寫「不入庫」，但腳本本身有入庫）。
- 產品程式碼（解碼、乘除法、misa）自審沒有發現問題。

## Step 9 — 跑真正的 C 程式（2026-12-20）

### 驗收

- 三支 C 程式（`fw/apps/` 的 crc32、sort、matmul）各編 `-O0`、`-O2` 兩份 RV32IM 的 ELF：6 份在模擬器上的輸出、同一份 C 在 x86 上的輸出、在 Spike 上的輸出，三者逐位元組相同（`scripts/run_fw_apps.sh`）。每支程式也自己檢查答案：CRC-32 的標準檢查值 0xcbf43926、排序後遞增、A × I = A。
- 6 份 ELF 都和 Spike 逐指令相同（`scripts/diff_spike.sh`），共約 117 萬條指令；最長的是 sort -O0，376708 條。
- 步數：crc32 223636／88677、matmul 264566／76439、sort 376708／138992（-O0／-O2）。
- 靜態指令統計：6 份 ELF 只用到 RV32IM 的指令，沒有壓縮指令、沒有 CSR 指令。
- 單元測試 145 個全過（新增 `Console` 10 個）；`tests/test_fw_apps.sh` 10 個情境全過。回歸 16 項全過（新增 fw-apps-tests、fw-apps；spike-diff 加上 6 份韌體 ELF 與 `test/asm/console_regs.S`，步數上限改為 1000000）。
- x86 版也用 GCC 與 clang 各建一次（Debug 建置，開 ASan／UBSan、`-Werror`）。

### 先紅的證據

- `Console` 只有空殼（讀寫都回 Ok、什麼都不做）：新增的 5 個測試 4 個失敗；在空殼下會過的 `OtherRegistersReadZeroAndIgnoreWrites` 用突變證明會紅（任何位移的寫入都印出字元）。
- `tests/test_fw_apps.sh` 在 `scripts/run_fw_apps.sh` 只有空殼時 8 個情境全部失敗。
- 第一版測試期待「main 回傳 3 → 結束碼 1、說出回傳值」，但測試用的假 x86 版也回傳 3，先在 x86 那一關失敗，沒有測到模擬器那一關；拆成「x86 版回傳 0、模擬器的 main 回傳 3」與「x86 版回傳非 0」兩個情境。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| fw/crt0.S、fw/link.ld | 53 |
| fw/lib/（fwlib.h、print.c、rv_console.c、host.c） | 65 |
| src/console.cpp、include/bitexact/console.h | 29（自審後補齊暫存器：約 100） |
| src/system.cpp、src/main.cpp 的修改 | 約 10 |
| 合計（啟動碼、函式庫、console） | 約 157，自審後約 230（預估約 200） |
| fw/apps/ 三支程式（不算在預估裡） | 142 |

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 連結腳本寫 `. = ALIGN(0x1000)` 下一段就會對齊 | 段放在 MEMORY 區域裡時沒有生效，`.tohost` 落在 0x800005c0 | 對齊寫在段的位址上：`.tohost ALIGN(0x1000) :`（查證記在 planning-review 的 Step 9） |
| 程式裡沒寫 memset 就不需要 memset | 區域陣列清零（matmul -O0／-O2）、結構複製（sort -O0）都會產生呼叫；自己寫的 memset 迴圈在 -O2 會被換成呼叫自己 | 函式庫提供 memcpy、memmove、memset、memcmp，加 `-fno-tree-loop-distribute-patterns`（D21） |
| `bitexact run` 的 PASS 印在 stdout 沒關係 | 程式的輸出和 PASS 混在一起，永遠和 x86 版不同 | 狀態改印到 stderr（D20） |
| 註解裡寫檔案樣式沒關係 | 標頭檔註解裡的 `fw/apps/*.c` 有 `/*`，`-Wcomment` 在 `-Werror` 下變成錯誤 | 改寫說法 |
| 只有一塊 RAM 沒什麼好警告的 | 連結器警告 RWX 的 LOAD 段 | 刻意如此，加 `-Wl,--no-warn-rwx-segments` |
| ROADMAP 說啟動碼要「搬 .data」 | ELF 載入器直接把 .data 放在執行位址，沒有 flash 可以搬 | 不搬；第 9 章圖 9.3 和 STM32 的 Reset_Handler 對照 |

### 範圍說明

- console 沒有鍵盤輸入（接收端只有 loopback 會放東西）、沒有中斷線（模型沒有中斷控制器；IIR 的讀值照 Spike 算）。和 Spike 比對的腳本把 Spike 的 stdin 接到 /dev/null，兩邊的接收端才都是空的。
- 不模擬系統呼叫、不用 C 函式庫（D4）。

### Step 9 自審之後（同一個 PR）

`/code-review` 找到 7 個問題，全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| console 只做了 THR 和 LSR，其他暫存器讀 0；標準的鮑率設定（LCR.DLAB = 1 後寫偏移 0、1）會把除數當成字元印出來，探測 UART 的 SCR 讀回、IIR 也和 Spike 不同 | 照 Spike 的 `riscv/ns16550.cc` 補齊：DLL／DLM、IER（低 4 位元）、IIR（跟著中斷致能）、FCR 清接收佇列、LCR、MCR（含 loopback）、MSR、SCR，初值相同；佔一整頁、只看位址的低 3 位元 | 新的 `Console` 測試 7 個先紅；`test/asm/console_regs.S` 把 8 個暫存器各讀寫一遍，65 條指令和 Spike 逐指令相同；拿第一版 console 跑同一支程式，第 4 條（讀 IIR）就不同：本模型 0x00、Spike 0xc1 |
| `run_fw_apps.sh`：bitexact 沒印結果就當掉時，`grep` 找不到讓 `set -e` 直接結束腳本，什麼都沒印 | `|| true`，並印出「bitexact 結束碼 N，沒有印出結果」與 stderr 的第一行，其他程式照跑 | 新情境（假 bitexact 印 SEGV、結束碼 139）先紅 |
| `bitexact run` 的輸出寫不出去（磁碟滿）仍報 PASS | `fflush` 後看 `ferror(stdout)`，失敗回 2 | 新情境（`> /dev/full`）先紅：結束碼 0 |
| 連結腳本只把 `__bss_end` 對齊 4，`__bss_start` 沒有；crt0 用 `sw` 清 .bss | `.bss` 開頭先 `ALIGN(4)` | 三支程式的位址不變（.bss 本來就從 0x80001010 開始） |
| Spike 的 UART 會讀終端機的鍵盤：在互動終端機跑比對時打字，LSR 讀值多了 DR 位元 | `run_fw_apps.sh`、`diff_spike.sh` 跑 Spike 時 stdin 接 `/dev/null` | — |
| `rv_console.c` 的註解說要用 `-fno-builtin` 編 | 改成實際用的 `-fno-tree-loop-distribute-patterns` | — |

## Step 10 — 效能基線與優化（2026-12-20）

### 量測方法

- 程式：`fw/bench/bench.c`（查表 CRC、插入排序、12×12 矩陣乘法各 300 輪），-O2，47860413 條指令；輸出 `bench: 0x89479ce9`，和 x86 版相同。
- 建置：`build/rel`（RelWithDebInfo，`-O2 -g`，沒有 sanitizer）。機器：Claude 的雲端開發機（4 核心的虛擬機）。
- `scripts/bench.sh`：跑 5 次，取中位數；差距 = (最快 − 最慢) ÷ 中位數。計時只算 `System::run`（`steady_clock`）。
- 熱點：perf 6.8（`-e cpu-clock -F 2000`），只取樣使用者空間的函式名字。

### 基線（優化前）

| 量測 | 中位數 | 5 次的差距 |
|---|---|---|
| 第 1 組（開工前） | 44.30 MIPS | 3.3 % |
| 第 2 組 | 43.83 MIPS | 2.9 % |
| 第 3 組 | 43.57 MIPS | 3.9 % |
| 同一個執行檔加 `--no-decode-cache`（第 10 章錄下的那一次） | 42.26 MIPS | 2.6 % |

雜訊：同一組 5 次差 1–4 %；組與組之間中位數差約 1–2 %。門檻定為「改善要大於 5 %」。
Debug 建置（`build/dev`，ASan + UBSan）同一個程式只有 2.36 MIPS：量速度不能用 Debug。

perf 前五名（優化前）：`Hart::step` 47.7 %、`decode` 27.5 %、`Ram::read` 9.6 %、`SystemBus::read` 6.7 %、`CsrFile::retire` 3.4 %。

### 優化：解碼快取

- 4096 格，用 PC 的第 2–13 位元找格子，格子裡的指令字和這次取到的相同才算命中（D22）。
- 結果：中位數 70.26 MIPS（5 次差 3.3 %），比 42.26 快 66 %，遠大於 5 % 的門檻。另外三組量測：70.83、70.29、69.99 MIPS。
- 命中率：bench 4786 萬次取指令只有 277 次沒命中；三支韌體程式（-O2）99.67–99.78 %。
- perf 前五名（優化後）：`Hart::step` 55.0 %、`Ram::read` 15.7 %、`SystemBus::read` 10.1 %、`CsrFile::retire` 5.2 %、`cached_decode` 4.3 %。解碼約從 0.31 秒降到 0.03 秒。
- 行為：回歸 17 項全過（官方測試、韌體、console_regs、muldiv_sweep、selfmod 都和 Spike 逐指令相同）；單元測試讓 3 支程式快取開與關各跑一次，逐指令紀錄逐位元組相同。

### 先紅的證據

- `Stats` 3 個測試對著回傳空字串的空殼全部失敗；命中率的測試後加，同樣先對空殼失敗。
- `tests/test_bench.sh` 對著空殼 bench.sh（結束碼 3）與還沒有 `--stats` 的 bitexact：11 個情境 9 個失敗。在空殼下會過的「--stats 給兩次 → 2」「沒有 --stats 就不印」「--no-decode-cache 給兩次 → 2」（任何不認得的選項本來就是用法錯誤）用突變證明會紅：允許選項重複、永遠印 STATS，三個都失敗。
- **快取第一版故意用 PC 當鍵**：`DecodeCache.SelfModifyingCodeRunsTheNewInstruction`（a0 = 2，期待 101）與 `OnAndOffGiveTheSameTrace`（selfmod 的紀錄多一步、寫 tohost = 3）失敗；改成用指令字判斷命中後全過。`docs/examples/step10/pc_keyed_cache.sh` 重現：和 Spike 比，第 12 條就不同（本模型 x10 = 2，Spike 0x65）。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| src/stats.cpp、include/bitexact/stats.h | 36 |
| src/hart.cpp、include/bitexact/hart.h、src/main.cpp 的修改（快取、選項） | 約 58 |
| scripts/bench.sh | 46 |
| 合計 | 約 140（預估約 150） |
| fw/bench/bench.c（量測程式，不算在預估裡） | 61 |

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| `apt install linux-tools-generic` 之後就有 perf | `/usr/bin/perf` 檢查核心版本，雲端機器的核心（6.18）和套件（6.8）不同就拒絕執行 | 直接執行 `/usr/lib/linux-tools/*/perf`（setup.md 第 7 節） |
| 三方比對的腳本可以用 `host_*` 找出所有程式 | 量測程式只有 -O2，`run_fw_apps.sh` 找不到 bench-O0.elf 就停下來 | 程式清單改從 `*-O0.elf` 來 |
| 回歸的 spike-diff 用 `fw/*.elf` 就好 | 會把 4800 萬條指令的 bench 也拿去逐指令比 | 明列三支程式 |
| 量測工具的測試可以跑真的 bench | Debug 建置下 4800 萬條指令要 20 秒（測試總共 43 秒） | 測試改用「把 crc32 當成 bench」的小目錄，0.7 秒 |
| perf 的百分比變大就是變慢 | 百分比是佔比；Ram::read 9.6 % × 1.13 秒 ≈ 15.7 % × 0.68 秒 | 第 10 章圖 10.3 與自我測驗 |

### 範圍說明

- 只做了一項優化。下一個熱點是取指令與讀寫資料（`Ram::read` + `SystemBus::read` 約 26 %）：每一步經過虛擬函式與位址比對。
- 速度數字只代表這台機器；CI 不量速度（D23）。

### Step 10 自審之後（同一個 PR）

`/code-review` 找到 7 個問題，全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| 回歸的 spike-diff 把韌體寫死成三支程式的名字，之後新增的程式會被漏掉 | 清單和 `run_fw_apps.sh` 一樣從 `*-O0.elf` 來（bench 只有 -O2，不在內） | 回歸照樣比 6 個韌體 ELF |
| `set_decode_cache` 沒有把命中、沒命中次數歸零 | 開或關時歸零 | 新測試 `DecodeCache.TurningItOffOrOnResetsTheCounters` 先紅 |
| `--stats` 和 `--trace` 一起用時，時間包含寫紀錄 | 多印一行提醒「不代表模擬速度」 | 新情境先紅；第 10 章常見錯誤多一格 |
| `bench.sh` 在 `set -u` 下展開空陣列，bash 4.4 以前會報錯 | 改寫成 `${EXTRA[@]+"${EXTRA[@]}"}`；regress.sh 的新清單也一樣 | — |
| `pc_keyed_cache.sh` 用行數判斷「兩處都改到」，只改到一處也會過 | 兩行各自 grep | 腳本照樣在第 12 條和 Spike 分歧 |
| `record.sh` 的 perf 段落以 `head` 的結束碼為準，perf 失敗也算錄好；後面幾段用 build/dev 卻沒有建置 | 開頭先確認 perf 在、建好 build/dev；perf 的輸出要剛好 6 行 | — |
| `test_bench.sh` 優先用 build/dev 的 ELF，回歸跑 build/regress-<cc> 時可能用到舊的 | 改用受測建置裡的 ELF | — |

單元測試 153 個（Step 10 新增 8 個），`tests/test_bench.sh` 16 個情境。

## Step 11 — 張量與量化（2026-12-20）

### 驗收

- 量化規格寫成 `docs/quant-spec.md`：TFLite v2.16.1、雙次捨入（D24）；左移溢位的定義（D25）。
- C++（`src/npu/quant.cpp`）與 NumPy 參考實作（`scripts/golden/quant.py`，照文件獨立寫）在 10 萬組再量化向量、1 萬組比例換算向量上逐位元相同（`QuantVectors` 2 個測試）。
- 向量的組成：60 % 一般情形（右移量選成結果落在 int8 附近）、15 % 捨入邊界、10 % 極端值、15 % 任意；61626 組（62 %）沒有飽和。`requant.bin` 1500016 位元組、`qmult.bin` 160016 位元組（D26）。
- 單元測試 172 個全過（新增 19 個：手算的規格例子 13、`Tensor` 4、向量 2）；`tests/test_golden_quant.py` 15 個全過。回歸 18 項全過（新增 golden-quant）。

### 先紅的證據

- C++ 的 17 個手算測試對著空殼（每個函式回傳 0、`offset` 回傳 0）16 個失敗；在空殼下會過的 `Tensor.StartsAsZerosWithTheRightSize`（建構子不是空殼）用突變證明會紅：拿掉形狀的檢查就失敗。向量的 2 個測試對著空殼都失敗（第 0 筆：MBQM C++ 0、NumPy 37）。
- NumPy 參考實作的 12 個測試對著空殼 11 個失敗；剩下的一個是「Python 的 round 在這個例子會給 2^30」的提醒，本來就該過。`--check` 的 2 個測試在加這個選項之前失敗。
- **突變實驗**（`docs/examples/step11/truncate.sh`，只改 /tmp 的副本）：RDBPOT 拿掉捨入、只右移，向量比對第一個不同是第 1 筆（acc = −2135890119、m = 1858698790、shift = −24、zp = 101；MBQM C++ −111、NumPy −110；結果 −10 對 −9），共 44219 筆不同。原因：負數右移是向下取整，−110.19 變成 −111，不必剛好在 .5。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| src/npu/quant.cpp、include/bitexact/npu/quant.h | 74 |
| include/bitexact/npu/tensor.h | 42 |
| 合計（C++ 產品程式碼） | 116（預估約 200） |
| scripts/golden/quant.py（參考實作） | 46 |
| scripts/gen_quant_vectors.py（向量產生器） | 122 |

比預估少：每個函式照規格幾行就寫完；預估包含了參考實作，參考實作另外列。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| gemmlowp 的 SRDHM 是「四捨五入，.5 遠離 0」 | nudge 是 1 − 2^30 加上向 0 截斷：.5 一律往 +∞（−1.5 → −1）；RDBPOT 才是遠離 0 | 規格文件寫明兩種規則，手算例子各涵蓋正負的 .5；用上游原始碼另外編譯核對 |
| 隨機 10 萬組就夠 | 第一版 71 % 飽和：捨入的錯會被飽和蓋掉 | 分類造向量，控制右移量讓結果落在 int8 附近（62 % 不飽和） |
| NumPy 的亂數可以固定種子 | 不保證不同 NumPy 版本產生同樣的數列；CI 的 NumPy 和本機不同 | 自己寫 splitmix64 |
| 突變腳本的副本照樣能編譯 | 拿掉捨入後 `remainder`、`threshold` 沒人用，`-Werror` 讓建置失敗 | 副本加 `-Wno-unused-variable` |
| `--gtest_filter` 的標記可以兩個在同一行 | 書的工具一行只認一個標記 | 第二個標記改指 C++ 那一行 |

### 範圍說明

- 只做 int8；權重一律對稱；沒有浮點推論。量化（實數 → int8）的函式留到 Step 13 端到端時再做。
- `Tensor` 只存資料與排列；卷積怎麼走記憶體在 Step 12。

### Step 11 自審之後（同一個 PR）

`/code-review` 找到 4 個問題，都是「規格範圍之外的輸入沒有被拒絕」，全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| `quantize_multiplier` 對 M ≥ 2^30 回傳位移 ≥ 31，超出 MBQM 的範圍；位移 ≥ 33 時 C++ 的 int64 溢位（UB），NumPy 則繞回，兩邊不同 | 位移 > 30 時夾成 (2^31 − 1, 30)（TFLite 單次捨入版本的同一行），寫進規格第 4 節；qmult 向量多了這一類（226 組） | 新測試先紅（C++、NumPy 各一個） |
| RDBPOT 的 exponent、MBQM 的 shift、requantize 的活化範圍沒有檢查：exponent 32 是 `int >> 32`（UB），`act_max` 255 被 `static_cast<int8_t>` 繞回 | 超出範圍丟 `std::invalid_argument`（NumPy 丟 `ValueError`） | 新測試先紅：UBSan 在 `shift exponent 32 is too large` 停下 |
| `quantize_multiplier` 收負數、無限大、NaN：C++ 是 UB 的轉型，NumPy 對負數的捨入和 C++ 不同 | 兩邊都拒絕 | 新測試先紅 |
| `is_valid_weight({}, 0)` 回傳 true | 要至少一個通道、至少一個 scale | 新斷言先紅 |

單元測試 175 個（Step 11 新增 22 個）；`tests/test_golden_quant.py` 18 個；`qmult.bin` 重新產生（大小不變，`requant.bin` 不變）。

## Step 12 — 卷積與 depthwise 卷積（2026-12-20）

### 驗收

- 規格補上第 7 節：形狀、輸出大小與 padding、累加（padding 等於填輸入的 zero point）、累加器不會溢位的條件（每項最多 32385；bias = 0 時 K ≤ 66311）（D27）。
- C++（`src/npu/conv.cpp`）與 NumPy 參考實作（`scripts/golden/conv.py`，做法刻意不同，D28）：卷積 1000 組、depthwise 1000 組隨機形狀與參數，每一個輸出的累加器與 int8 都相同（`ConvVectors` 2 個測試）。輸出共 100238 個值，11.2 % 飽和。
- `scripts/compare_tensors.py`：比較兩份 .npz 傾印，指出第一個不同的 (n, y, x, c)、兩邊的輸出與累加器。
- 單元測試 188 個全過（新增 13 個：`Conv2d` 7、`Depthwise` 4、`ConvVectors` 2）；`tests/test_golden_conv.py` 9 個、`tests/test_compare_tensors.py` 5 個全過。回歸 20 項全過（新增 golden-conv、compare-tensors-tests）。

### 先紅的證據

- C++ 的 11 個手算測試對著空殼（輸出永遠是 1×1×1×1 的 0、尺寸公式回傳常數）全部失敗；向量的 2 個測試對著空殼失敗（第 0 組：輸出形狀不同）。
- NumPy 參考實作的 8 個手算測試對著空殼 7 個失敗；剩下的 `Depthwise.test_padding_contributes_the_zero_point`（期待全是 0）在空殼下剛好會過，用突變證明會紅：padding 改填 0 時它和卷積的 padding 測試、向量是最新的測試都失敗。
- `tests/test_compare_tensors.py` 5 個對著空殼（結束碼 3）全部失敗。
- **突變實驗**（`docs/examples/step12/pad_zero.sh`，只改 /tmp 的副本）：padding 改成填 0。卷積：第一個不同是第 0 組的 (n=0, y=3, x=0, c=0)（輸入 7×2×6、濾波器 2×1、stride 2×3、SAME、輸入 zero point −55），累加器 C++ −28881、NumPy −39551，輸出 −56 對 −70；430 組不同。depthwise：第 0 組 (0, 0, 0, 0)，累加器 4632 對 12367；422 組不同。第一個不同都在邊緣，而且累加器就不同：一看就知道是累加錯、不是再量化錯。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| src/npu/conv.cpp、include/bitexact/npu/conv.h | 106 |
| scripts/golden/conv.py（參考實作） | 61 |
| scripts/gen_conv_vectors.py（向量產生器） | 109 |
| scripts/compare_tensors.py（比對工具） | 48 |
| 合計 | 324（預估約 250） |

比預估多：預估沒算向量產生器；產品程式碼（C++）只有 106 行，卷積與 depthwise 共用一份迴圈與參數檢查。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| zero point 是 0 的測試也能抓到 padding 的錯 | zero point = 0 時填 0 和填 zero point 一樣：測試照樣過 | 手算例子與向量都用非 0 的 zero point；章裡寫成常見錯誤 |
| 突變後 430／1000 組不同，「少了一半」是向量不夠 | VALID 的組沒有 padding（約一半），這些組本來就不受影響 | 記在章裡；真的有 padding 的組幾乎都抓到 |
| 隨便選比例就好 | 比例要照累加器的大小（√K × 10^4）選，否則大多飽和 | 產生器照 K 選比例；11.2 % 飽和 |
| splitmix64 放在各自的產生器裡就好 | 第二支產生器也要用；複製一份會分岔 | 抽成 `scripts/golden/rng.py`；量化向量重新產生，逐位元組相同 |
| 錄書的 `python3 -c` 可以在 f-string 裡用 `\"` | Python 3.13 之前的 f-string 不能有反斜線，錄製失敗 | 先算好變數再 print |

### 範圍說明

- 不做 dilation、group convolution（depthwise 以外）；不做效能優化。
- 只收 NHWC；濾波器是 OHWI（卷積）與 [1, FH, FW, C_in × M]（depthwise），和 TFLite 相同。

### Step 12 自審之後（同一個 PR）

`/code-review` 找到 8 個問題（2 個重要），全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| `compare_tensors.py`：.npz 壞掉時丟出沒接住的 `BadZipFile`，結束碼 1，看起來像「不同」 | 讀檔（含成員）都在 try 裡，壞掉一律結束碼 2 | 新測試先紅 |
| `compare_tensors.py`：累加器形狀和輸出不同、或只有一邊有累加器時，不比也不說，可能印 SAME | 兩邊形狀不同 → DIFF；形狀和 out 不同但兩邊一樣 → 分開比；只有一邊有 → 註明「累加器沒有比」 | 2 個新測試先紅 |
| `compare_tensors.py`：非 4 維的張量把扁平索引印成 (n=0, y=0, x=0, c=…) | 印真正的索引 | 新測試先紅 |
| `conv.cpp`：act 範圍、shift 要等到 requantize 才檢查，累加器先溢位時丟的是 overflow_error；−128 的權重沒有拒絕（規格說對稱） | 迴圈之前一起檢查，都丟 invalid_argument | `Conv2d.RejectsInconsistentArguments` 加的 3 條先紅 |
| `golden/conv.py` 用 assert 檢查參數（`python -O` 會拿掉），沒查 stride、zero point | 改成 ValueError，和 C++ 檢查同樣的東西 | 新測試先紅 |
| `test_conv_vectors.cpp`：向量檔截斷時只檢查了標頭，之後的 memcpy 會讀過頭 | 每一塊讀之前照標頭算好的大小檢查 | — |
| `test_conv_vectors.cpp`：C++ 丟例外時整個測試中止、看不出是哪一組 | 接住，說出組號與訊息，繼續下一組 | — |
| `test/CMakeLists.txt` 的檔名順序 | 移到 test_decode.cpp 之後 | — |

`tests/test_golden_conv.py` 10 個、`tests/test_compare_tensors.py` 9 個；單元測試照樣 188 個（擴充既有的測試）。

## Step 13 — 其他層與一個小 CNN 端到端（2026-12-20）

### 驗收

- 規格補上第 8 節：池化（輸入輸出同一把尺；窗口只算圖內的點；avg_pool .5 遠離 0）、ReLU（max(q, zp)）、全連接（NHWC 攤平、per-channel requantize）。
- 小 CNN（手寫數字 digits，8×8×1）：conv 3×3 → maxpool → depthwise 3×3 → ReLU → conv 1×1 → avgpool → 全連接，7 層、六種層都用到，權重 912 個。NumPy 訓練（30 epoch），訓練後量化（D30）。
- **準確率（測試集 300 張）：浮點 288 張（96.0 %），int8 287 張（95.7 %），差 1 張（0.33 個百分點）**；C++ 與 NumPy 的 int8 結果相同。
- `bitexact npu-run` 跑完 300 張，逐層傾印和 NumPy 參考實作比：**300 張 × 7 層的輸出與累加器全部相同**（`tests/test_e2e_cnn.sh`）。
- 模型檔與測試影像從入庫的浮點權重重新產生，逐位元組相同（`scripts/export_model.py --check`）。
- 單元測試 206 個全過（新增 18 個：`MaxPool` 3、`AvgPool` 3、`Pool` 1、`Relu` 1、`FullyConnected` 3、`ModelFormat` 6、`TestImages` 1）；`tests/test_golden_layers.py` 8 個、`tests/test_golden_model.py` 6 個、`tests/test_npu_run.sh` 10 個情境、`tests/test_e2e_cnn.sh` 2 個情境全過；環境檢查的測試多 1 個情境（scikit-learn）。回歸 25 項全過（新增 golden-layers、golden-model、model-reproducible、npu-run-tests、e2e-cnn）。

### 先紅的證據

- C++ 三種層的 11 個手算測試對著空殼（輸出永遠是 1×1×1×1 的 0）全部失敗；模型檔的 7 個測試對著空殼（讀檔回傳空的模型）全部失敗。
- `tests/test_golden_layers.py` 8 個、`tests/test_golden_model.py` 6 個對著空殼全部失敗或錯誤。
- `tests/test_npu_run.sh`：命令列還不認得 `npu-run`、比對腳本是空殼時，「沒給檔案是用法錯誤」本來就會過，其餘 6 個失敗、最後 3 個因為沒有傾印檔而讓腳本中止（也算失敗）。
- 環境檢查的 scikit-learn 情境在加檢查之前失敗。
- **突變實驗**（`docs/examples/step13/avg_truncate.sh`，只改 /tmp 的副本）：avg_pool 改成 `sum / count`（截斷）。`tests/test_e2e_cnn.sh` 兩個情境都失敗；比對工具報第一個不同是影像 0、第 5 層 avg_pool、座標 (0, 0, 0, 0)，C++ −120、NumPy −121（−483 ÷ 4 = −120.75）；第 0–4 層 300 張全部相同，第 5、6 層 300 張全部不同。**改錯的版本答對 288 張，比正確的多一張。**

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| src/npu/layers.cpp、include/bitexact/npu/layers.h | 123 |
| src/npu/model.cpp、include/bitexact/npu/model.h | 295 |
| src/main.cpp 的 npu-run（新增） | 約 80 |
| scripts/golden/layers.py、scripts/golden/model.py（參考實作） | 254 |
| scripts/e2e_compare.py（比對） | 80 |
| scripts/digits.py、train_tiny_cnn.py、export_model.py（電腦端） | 234 |
| 合計 | 約 1066（預估約 250） |

比預估多很多：預估只算了層本身。產品程式碼裡最大的是讀檔（嚴格檢查每一個欄位、每一種錯誤都說出原因）；Python 端有一份獨立的讀檔程式（D29），還有訓練與量化。

### 資料檔

| 檔案 | 大小 | 怎麼產生 |
|---|---|---|
| models/tiny_cnn_float.npz | 9542 位元組 | `scripts/train_tiny_cnn.py`（splitmix64 的初值與洗牌） |
| models/tiny_cnn.bin | 1716 位元組 | `scripts/export_model.py` |
| models/test_inputs.bin | 19524 位元組 | `scripts/export_model.py`（300 張） |

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 準確率可以當成 C-Model 的健康指標 | 突變後準確率反而多一張 | 驗收只看逐層逐位元相同 |
| 長度欄位會先抓到 K 寫錯 | K 錯時大小也錯，先報「位元組數」，看不出原因 | 先比形狀再比大小 |
| 測試裡模型檔的偏移量用手算 | 第一層的種類在第 32 個位元組（標頭 32 位元組），手算寫成 28 | 測試裡用具名常數 |
| 錄書的 `python3 -c` 可以在 f-string 裡用 `\"` | 第 12 章踩過的坑又踩一次（Python 3.13 之前不行） | 先算好變數再 print |

### 範圍說明

- 不讀現成的模型格式（TFLite、ONNX）；不做週期與時間（Phase 4）。
- 網路故意很小（8×8 的輸入），重點是逐位元，不是準確率。

### Step 13 自審之後（同一個 PR）

`/code-review` 找到 7 個問題（2 個重要）。6 個修正，1 個不成立：

| 問題 | 處理 | 證據 |
|---|---|---|
| 池化的濾波器大小沒有檢查：FH = FW = 2^31 − 1 的檔案讓讀檔卡住（重要） | 濾波器與 stride 要在 1–1024（C++ 與 Python 都查） | `ModelFormat.RejectsModelsTooCostlyToRun` 修之前逾時；Python 新測試先紅 |
| 讀檔時真的跑一次（D31）：40 位元組的檔案可以宣告 1 GiB 的輸入；乘加次數也沒有上限（重要） | 先估輸出與運算量，超過 2^22 個值或 2^28 次乘加就拒收（D34） | 同一個測試的另外兩條 |
| 讀檔時用全 0 的輸入檢查，真的影像仍可能讓累加器溢位：中途結束、留下半個傾印檔 | 說出第幾張影像、刪掉傾印檔（D35） | `test_npu_run.sh` 新情境先紅 |
| `npu-run --count 0` 和比對工具不一致 | **不成立**：`--count 0` 本來就是用法錯誤（`parse_count` 不收 0）；加一個情境把它固定下來 | 新情境一開始就過 |
| 量化腳本：範圍是 0 時 scale = 0、除以 0；bias 超出 int32 時 `struct.error` | 說清楚原因的 ValueError | `tests/test_export_model.py` 3 個，修之前 2 個失敗 |
| Python 讀檔沒有檢查層數、形狀、池化參數 | 和 C++ 同樣的範圍檢查 | `test_golden_model.py` 新測試先紅 |
| scikit-learn 不在時環境檢查是 FAIL，但只有重新產生模型時要用 | 改成 WARN（D36） | 環境檢查的測試先改、先紅 |

單元測試 207 個（新增 1 個）；`tests/test_golden_model.py` 7 個、`tests/test_export_model.py` 3 個、`tests/test_npu_run.sh` 13 個情境；回歸 26 項（新增 export-model-tests）。

## Step 14 — NPU 規格（2026-12-20）

### 驗收

- `docs/npu-spec.md`：結構、運算的對應（im2col 的索引）、MAC 陣列逐週期的時序與週期公式、PPU、暫存器表、啟動與完成的協定（檢查順序、7 種錯誤碼）、中斷、上限、DMA 與一層的總週期、和核心的時間對齊。
- 手算的週期例子寫在規格裡（Step 15、16 的考題）：

| 例子 | 參數 | 計算週期 |
|---|---|---|
| A | N 2、P 3、K 2、M 2（附逐週期的表） | 10 |
| B | N 2、P 2、K 3、M 3（不整除） | 28 |
| C | 入庫的小 CNN，N 8，一張影像 | 計算 1562、總週期 2453（各層 388、201、848、101、255、129、531） |

- 暫存器表 `spec/npu_regs.toml`（18 個暫存器、2 組列舉）→ `scripts/gen_regs.py` → `include/bitexact/npu/regs.h`；gcc（C11）、g++（C++20）、RV32 交叉編譯器都編得過，`-Wall -Wextra -Wpedantic -Werror`。
- 單元測試 211 個全過（新增 `NpuRegs` 4 個）；`tests/test_gen_regs.py` 14 個全過。回歸 27 項全過（新增 gen-regs-tests）。
- **待使用者審查規格**（phase04 的驗收條件）。

### 先紅的證據

- `tests/test_gen_regs.py` 14 個對著空殼（結束碼 3、不寫檔）13 個失敗；剩下的「同一個輸入產生同一個輸出」在空殼下兩邊都是空字串而會過，加上「輸出不能是空的」之後也先紅。
- `test/test_npu_regs.cpp` 4 個：標頭換成空的時編譯失敗。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| scripts/gen_regs.py | 約 140 |
| spec/npu_regs.toml（資料） | 約 150 |
| test/test_npu_regs.cpp | 約 50 |

比預估的約 50 行多：預估只算了標頭裡的常數；檢查描述檔（9 種錯誤）是產生器的大半。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| `_Static_assert` C 與 C++ 都能用 | g++ 不認得 `_Static_assert`（C++ 是 `static_assert`） | 測試的原始檔用 `#ifdef __cplusplus` 轉換；產生的標頭本身只有 `#define`，不受影響 |
| 小 CNN 在 NPU 上主要是計算 | 搬資料（讀紀錄、輸入、寫輸出）863 週期，約三分之一；depthwise 一層佔一半的計算週期 | 寫進規格 9.1 的表與第 14 章；Step 16 的報告會量出同樣的數字 |

### Step 14 自審之後（同一個 PR）

`/code-review` 找到 8 個問題（4 個重要），全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| 產生器用 Python 3.11 的 `tomllib`，環境檢查卻只要求 3.10（重要） | `MIN_PYTHON` 改成 3.11，`docs/setup.md` 註明 | 環境檢查的新情境（3.10 → FAIL）先紅 |
| 編譯測試寫死 gcc、g++，只裝 clang 的回歸會失敗（重要） | 用找得到的主機編譯器（gcc 或 clang）；RV32 的一定要有 | — |
| 名字各自不重複，組成的巨集仍可能撞名（欄位叫 RW；列舉 CTRL 的值 OFFSET）（重要） | 照實際產生的 `#define` 檢查一次，撞名就拒收 | 新測試先紅 |
| desc 有換行或以反斜線結尾，會讓下一行變成程式碼或被吃進註解（重要） | 拒收 | 新測試先紅 |
| TOML 寫成別的形狀（`[registers]`、`fields = [1]`）時是 Python 的 traceback | 說出是哪一個、要什麼形狀 | 新測試先紅 |
| 區塊大小 2^32 時，標頭裡的數字放不進 32 位元 | 區塊最大 2^31 | 新測試先紅 |
| 規格沒寫出錯時的 `CYCLES`、`OUT_*`、溢位的完成時間、`ERR_BUSY` 時 DONE 與 ERROR 的組合 | 補進規格 7.1、7.2：出錯時 `CYCLES` = C_START、`OUT_*` 不變；溢位照常走完總週期才報錯；`ERR_BUSY` 立刻設 ERROR，正在算的層照樣設 DONE | — |
| 錄書腳本寫固定的 /tmp 路徑 | 改到 repo 裡的 `build/step14/`（不入庫） | — |

`tests/test_gen_regs.py` 18 個、環境檢查的測試 20 個情境；回歸照樣 27 項。

## Step 15 — MAC 陣列的週期模型（2026-12-20）

### 驗收

- `include/bitexact/npu/mac_array.h`、`src/npu/mac_array.cpp`：逐週期模擬 N×N 個 PE（每個 PE 有 x、部分和、向量編號三個暫存器；每個週期先全部用上一個週期的值算新值，再一起換上），加上載入權重、排空與再量化的週期；池化與 ReLU 走 PPU 的迴圈。
- 規格 4.3 的例子 A：每個 PE 在每個週期做的事（載入、乘加、輸出、再量化，共 23 件）和規格的表完全相同；例子 B 的週期數 28。
- 隨機 300 組 N、P、K、M：數出來的週期 == 規格的 G(P, K, M)，數值 == 直接的矩陣乘法。
- 隨機 40 組小的層 × 6 種：輸出與累加器和功能模型逐位元相同，錯誤訊息也一樣；Phase 3 的卷積、depthwise 向量各 1000 組和 NumPy 逐位元相同。
- 小 CNN 300 張 × 7 層：`--npu-model=cycle` 的傾印和 NumPy 逐位元相同；答對 287 張，和功能模型一樣。
- 各層的週期與流量和規格 9.1 的表一致（N = 8，一張影像）：

| 層 | 種類 | 計算 | 總週期 | 流量（位元組） | 整層利用率 |
|---|---|---|---|---|---|
| 0 | conv2d | 236 | 388 | 796 | 18.6% |
| 1 | max_pool | 64 | 201 | 676 | — |
| 2 | depthwise_conv2d | 736 | 848 | 476 | 2.1% |
| 3 | relu | 16 | 101 | 264 | — |
| 4 | conv2d | 108 | 255 | 756 | 12.5% |
| 5 | avg_pool | 32 | 129 | 356 | — |
| 6 | fully_connected | 370 | 531 | 866 | 1.9% |
| 合計 | | 1562 | 2453 | 4190 | |

- 放不進緩衝區的層（輸出超過 OBUF、P 超過 ACC_ROWS）回報 `ERR_TOO_LARGE`，訊息說出第幾層。
- 單元測試 220 個全過（新增 9 個）；`test_npu_run.sh` 17 個（新增 4 個）；新的 `test_cycle_vs_functional.sh` 3 個；回歸 28 項（新增 cycle-vs-functional）。自審之後是 221 個與 20 個（見下）。

### 先紅的證據

- 新的 9 個 C++ 測試對著空殼（每個函式都回傳 0 或空的張量）全部失敗。
- `test_npu_run.sh` 新增的 4 個情境對著空殼 3 個失敗。
- `test_cycle_vs_functional.sh` 3 個對著空殼 2 個失敗。

### 突變實驗

把第 r 列看到向量的時間少晚一個週期（`- (r > 0 ? r - 1 : 0)`，`docs/examples/step15/skew.sh`）：週期數不變，程式也不會當掉；例子 A 的輸出從 {5, 1, 11, 1, 17, 1} 變成 {4, 2, 9, 3, 15, 3}，卷積向量 977／1000 組不同（第 0 組 (0,0,0,0) 的累加器 C++ −289、NumPy 1186）。只看週期數的測試抓不到這種錯。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| src/npu/mac_array.cpp | 約 350 |
| include/bitexact/npu/mac_array.h | 約 65 |
| test/test_mac_array.cpp | 約 230 |

比預估的約 250 行多：一大半是每種層把張量排成矩陣、PPU 的迴圈與整個模型的流量統計；參數檢查從功能模型抽出來共用，沒有寫第二份。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 架構模型可以直接呼叫功能模型的參數檢查 | 檢查和計算寫在同一個函式裡 | 把檢查抽成 `check_conv_args` 等函式，兩個模型共用；功能模型的測試照樣全過 |
| 時序錯了，週期數會不對 | 少晚一個週期時週期數完全不變，只有數值錯 | 例子 A 用逐週期的事件比對；數值一律和功能模型比 |
| 整層利用率可以代表 PE 忙不忙 | depthwise 與全連接只有約 2%：前者每次只用到 M 行，後者 P = 1 | 寫進第 15 章「讀數字」的圖，留給之後的改進 |

### Step 15 自審之後（同一個 PR）

`/code-review` 找到 6 個小問題，全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| 整層先查放不放得進（ERR_TOO_LARGE），才查形狀與參數；規格 7.2 是形狀（第 4 步）在前；而且用的是讀檔時算好的輸出形狀，不是真正的輸入 | `check_fits` 改收輸入張量：先跑和功能模型同一組參數檢查、從真正的輸入算出輸出形狀，再看緩衝區 | 新測試 `ShapeErrorsComeBeforeTooLarge` 先紅（丟的是 NpuError） |
| 補的行（m ≥ M）不寫累加器，卻照樣發出「輸出」事件 | 只有 m < M 才發 | 例子 B 數輸出事件：先紅（16 個，應為 P × M × T_k = 12） |
| `--npu-model=cycle` 放不進 NPU 時，訊息沒有說是哪一張影像 | 和其他錯誤一樣加「影像 i：」 | 新的 npu-run 情境（96 × 96 的模型，功能模型跑得動、NPU 放不下）先紅 |
| 結束碼的說明沒寫「放不進 NPU 也是 2」 | 補進 `src/main.cpp` 開頭的說明 | — |
| 架構模型只收 1 張影像，功能模型收一批，說明沒寫 | 標頭寫明：NPU 的暫存器沒有批次維度，要一張一張呼叫 | — |
| 利用率欄的「—」用 `%10s` 補空白，按位元組算（「—」佔 3 個位元組），池化與 ReLU 那一列往左偏 2 格 | 手動補 9 格 | 新的 npu-run 情境先紅 |

單元測試 221 個、`test_npu_run.sh` 20 個；回歸照樣 28 項。


## Step 16 — 切塊、緩衝區與 DMA（2026-12-20）

### 驗收

- 規格 1.1（`docs/npu-spec.md`）：切塊的規則（第 8 節：一組輸出通道 × 一段輸出列；先選最大的 c、再選最大的 r；通道組在外、列帶在內；halo = min(H, (r − 1) × stride + FH) 列）、切塊時的總週期與流量（第 9 節：計算 ＋ 搬運 ＋ 等待）、手算例子 D；`VERSION` 的重置值改成 1.1。整層放得進時和 1.0 完全相同。
- 規格 9.2 的例子 D（第 0 層、WBUF 256、OBUF 256）：c 8、r 4、兩段的輸入列 0–4 與 3–7；計算 280、搬運 102、等待 84、466 週期、812 位元組，C++ 與 Python 的公式都相同。
- 隨機 150 組 × 6 種層 × 隨機緩衝區：選出的 c、r、結果、六個數字都和測試裡另外寫的規格相同（切塊 100 次以上、拒收 20 次以上）。
- 小 CNN 100 張 × 7 層，緩衝區各 256、各 128 位元組：和 NumPy 逐位元相同。
- 三種緩衝區大小（`scripts/report_npu.py`，Python 照規格另外寫的公式；C++ 每一層的塊數、計算、搬運、等待、總週期、流量都相同）：

| IBUF／WBUF／OBUF | 塊數 | 計算 | 搬運 | 等待 | 總週期 | 流量（位元組） |
|---|---|---|---|---|---|---|
| 8192／8192／8192 | 7 | 1562 | 527 | 364 | 2453 | 4190 |
| 256／256／256 | 13 | 2030 | 533 | 556 | 3119 | 4206 |
| 128／128／128 | 30 | 3596 | 562 | 1132 | 5290 | 4350 |
| 64／64／64 | 第 6 層（全連接）1 個通道的權重就放不下：ERR_TOO_LARGE | | | | | |

- 緩衝區各 256 位元組時每一層（N = 8，一張影像）：

| 層 | 種類 | 塊數 | 計算 | 搬運 | 等待 | 總週期 | 流量 | 整層利用率 |
|---|---|---|---|---|---|---|---|---|
| 0 | conv2d | 2 | 280 | 102 | 84 | 466 | 812 | 15.5% |
| 1 | max_pool | 2 | 64 | 85 | 84 | 233 | 676 | — |
| 2 | depthwise_conv2d | 1 | 736 | 60 | 52 | 848 | 476 | 2.1% |
| 3 | relu | 1 | 16 | 33 | 52 | 101 | 264 | — |
| 4 | conv2d | 2 | 162 | 95 | 84 | 341 | 756 | 9.4% |
| 5 | avg_pool | 1 | 32 | 45 | 52 | 129 | 356 | — |
| 6 | fully_connected | 4 | 740 | 113 | 148 | 1001 | 866 | 1.0% |

- `npu-run` 新增 `--npu-buffers=I,W,O` 與 `--csv FILE`（只配 `--npu-model=cycle`）；每層的表多了塊數、搬運、等待。
- 單元測試 227 個全過（新增 6 個）；`tests/test_report_npu.py` 4 個；`test_npu_run.sh` 25 個（新增 5 個）；新的 `tests/test_e2e_cycle.sh` 6 個；回歸 30 項（新增 report-npu-tests、e2e-cycle）。自審之後是 228、5、26 個（見下）。

### 先紅的證據

- `test/test_tiling.cpp` 6 個對著空殼（`plan_tiles` 回傳空的、`Dma::move` 回傳 0）5 個失敗；「放不下時拒收」在 Step 15 的程式就已經會過（整層放不下的檢查本來就在）。
- `tests/test_report_npu.py` 4 個對著空殼（每一層回傳 0）全部失敗。
- `tests/test_e2e_cycle.sh` 6 個對著 Step 15 的 bitexact 全部失敗（不認得 `--npu-buffers`）。
- `test_npu_run.sh` 新增的 5 個對著 Step 15 的 bitexact 2 個失敗；另外 3 個是用法錯誤的情境，Step 15 本來就把不認得的選項當成用法錯誤。
- Step 15 的兩個測試跟著規格改：`LayersThatDoNotFitAreRejected` 與 `ShapeErrorsComeBeforeTooLarge` 原本用 OBUF 256 製造「放不下」，現在 256 會切塊（先紅過），改成 OBUF 4、累加器 4 列。

### 突變實驗

每一段少搬一列輸入（`+ g.fh` → `+ g.fh - 1`，`docs/examples/step16/halo.sh`）：例子 D 第 0 段的 iy1 從 5 變 4，總週期 465、流量 804；小 CNN 緩衝區 256 時，第一個不同在影像 0、第 0 層、座標 (0, 3, 0, 0)（第 0 段的最後一列），累加器 C++ 18556、NumPy 6268；5 張的 7 層全部不同（只剩 1 張碰巧答對）。程式不當掉：模型的 IBUF 在塊之間不清掉，計算只從 IBUF 讀。第 1 段不受影響，因為它要的第 8 列本來就是 padding。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| src/npu/tiling.cpp ＋ tiling.h | 約 200 |
| src/npu/dma.cpp ＋ dma.h | 約 30 |
| src/npu/mac_array.cpp 的照塊計算（取代 Step 15 的逐層函式） | 約 250 |
| scripts/report_npu.py | 約 190 |
| test/test_tiling.cpp | 約 300 |

比預估的約 350 行多：預估沒算到另外寫一份公式的報告腳本；照塊計算取代了 Step 15 的逐層函式，mac_array.cpp 本身淨增約 70 行。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 切塊的代價主要是多搬資料 | 緩衝區縮小 64 倍，流量只多 4 %；多出來的週期幾乎都是計算（每塊各自填滿、排空陣列）與等待（每次 DMA 的 16 週期） | 報告把總週期拆成計算、搬運、等待；寫進第 16 章的圖 16.5 |
| 架構模型的每層函式只會收到 1 張 | Phase 3 的卷積向量有批次大於 1 的情形 | 一批時一張一張啟動、統計加總（NPU 的暫存器沒有批次維度） |
| 算的時候直接讀輸入張量比較簡單 | 那樣 halo 算錯也看不出來 | 模型裡有真的 IBUF，計算只從 IBUF 讀，塊之間不清掉 |

### Step 16 自審之後（同一個 PR）

`/code-review` 找到 4 個問題（1 個重要），全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| C++ 用「IBUF 裡已經是同樣的輸入列就不搬」決定要不要搬輸入，規格與 `report_npu.py` 是「conv2d、全連接且只有一段」；圖比濾波器矮時兩段被夾成同樣的輸入列，C++ 少算一次搬運（重要） | 改成照規格的規則 | 新測試 `InputReloadFollowsTheSpecRule`（2 × 2 的輸入、3 × 3 卷積、OBUF 16）先紅：等待 68，應為 84 |
| `report_npu.py` 配 `--bitexact` 時給了 `--n`、`--acc-rows`，只改了公式那邊，會報出假的不同 | 配 `--bitexact` 時只能用預設的 8、256 | 新測試先紅 |
| 影像檔是空的時候 `--csv` 不寫檔 | 照樣寫出標頭 | 新的 npu-run 情境先紅 |
| 每一層都配置整個 `--npu-buffers` 大小的 IBUF（最多 16 MiB） | 只配置最大的一塊要的大小；搬輸入時用有邊界檢查的寫法 | 突變實驗照樣抓到（只剩 1 張碰巧答對） |

單元測試 228 個、`tests/test_report_npu.py` 5 個、`test_npu_run.sh` 26 個；回歸照樣 30 項。


## Step 17 — NPU 接上匯流排（2026-12-20）

### 驗收

- `NpuDevice`（`include/bitexact/npu/device.h`、`src/npu/device.cpp`）：暫存器照 `spec/npu_regs.toml` 產生的遮罩反應（ro、rw、w1c、w1p；保留位元與沒有列出的位址讀 0；只接受對齊的 4 位元組）；寫 START 時照規格 7.2 的順序檢查；DMA 經系統匯流排在啟動時讀層紀錄與輸入、完成時寫輸出；`tick()` 一次一個週期。
- `System` 把 NPU 接在 0x1001_0000，主迴圈每一步（退休或 trap）呼叫一次 `tick()`。
- 規格 1.2：DMA 讀寫的時刻、一步的定義（第 10 節）；不在 BUSY 時 START 先清 DONE、ERROR；同一次寫入 SOFT_RESET 優先（7.1）；CONFIG 的 KiB 捨去與夾住（第 2 節）；`VERSION` 重置值 1.2。
- 層紀錄的解析抽成 `parse_layer_record`，模型檔的讀取器與 NPU 共用（錯誤分成位元組數、形狀與參數、上限三類，對應 7.2 的錯誤碼）。
- 小 CNN 7 層一層一層經暫存器跑 3 張影像：每一層的輸出等於功能模型，CYCLES 加起來 2453（每張）。
- 組語程式 `test/asm/npu_relu.S` 在模擬器裡跑一層 ReLU（59 週期）：寫 START 之後第 58 條指令讀到 BUSY、第 59 條讀到 DONE，CYCLES = 59，輸出 = max(x, −5)。
- 啟動時的錯誤：14 種情況（5 種錯誤碼，含「B 錯、C_in 也錯時報 LAYER_SIZE」「放不進、輸入也超出 RAM 時報 TOO_LARGE」兩個順序的情況），都在 4 個週期之後報、CYCLES = 4、OUT_* 與 RAM 不動。溢位走完總週期才報；BUSY 時 START 當下報、正在算的層照樣完成。
- 單元測試 242 個全過（新增 14 個）；回歸照樣 30 項（新的測試都在單元測試裡）。自審之後是 243 個；`test_npu_run.sh` 29 個（見下）。

### 先紅的證據

- `test/test_npu_device.cpp` 13 個對著空殼（暫存器全讀 0、`tick()` 不做事）12 個失敗；「沒有列出的位址讀 0」空殼本來就做得到。
- `System.NpuOnTheBusCountsOneCyclePerStep` 在 NPU 還沒接上匯流排時失敗（寫 0x1001_0020 就 access fault，程式跑不到 tohost）。
- 實作之後 `OverflowReportsAfterTheFullTime` 還是紅的：讀檔時的試跑用全 0 的輸入，x − zp 不是 0，累加器在啟動時就溢位，被當成形狀錯誤；改成用填滿 zero point 的輸入試跑（見踩坑）。

### 突變實驗

完成晚一個週期（`--job_->remaining > 0` 改成先比較再減，`docs/examples/step17/late_done.sh`）：組語程式第 59 條指令讀到 1（還在忙），但 CYCLES 照樣是 59；裝置的單元測試 6 個失敗（所有數週期的測試），不量時間的照樣通過（自審之後是 8 個）。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| src/npu/device.cpp ＋ device.h | 約 210 |
| src/npu/model.cpp（解析抽成函式，淨增約 20 行） | — |
| src/system.cpp ＋ system.h | 約 10 |
| test/test_npu_device.cpp | 約 365 |
| test/asm/npu_relu.S | 約 40 |

和預估的約 250 行相近（不含測試）。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 讀檔時用全 0 的輸入試跑一次，就能拿到輸出形狀而且不會出事 | 全 0 的輸入減掉 zero point 不是 0：bias 接近上限的層在試跑時就溢位，被當成「形狀或參數不合」；NPU 要在完成時才報 ERR_OVERFLOW | 試跑改用填滿輸入 zero point 的輸入：x − zp 全是 0，累加器只有 bias，絕不溢位；模型檔也跟著改，這種模型改在推論時報溢位（D35 已經會說出第幾張） |
| 主迴圈先走核心還是先走 NPU 會影響時間 | 「這一步之後 tick」和「下一步之前 tick」看到的結果一樣；真正要寫死的是「寫 START 的那一步算第 1 個週期」與倒數的判斷 | 規格 1.2 寫明；突變改成「完成晚一個週期」才有對照 |
| 規格寫「DMA 的讀寫在完成的那一刻一次做完」就夠了 | 寫成裝置時才發現讀的時刻也要定：啟動後核心改了輸入算不算數 | 規格 1.2：啟動時讀、完成時寫；測試在啟動後改輸入與層紀錄 |

### Step 17 自審之後（同一個 PR）

`/code-review` 找到 5 個問題（1 個重要），全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| 參數錯（例如 stride 0）而且大到超過上限時報 ERR_TOO_LARGE；規格 7.2 是 SHAPE（第 4 步）在前。原因是上限檢查在參數檢查之前，而且參數檢查藏在試跑裡（重要） | 共用的參數檢查加上「只看形狀」的版本，解析時先檢查參數、拿輸出形狀，再看上限；解析不再試跑 | 新的情況（1024 × 1024 的輸入、stride 0）先紅：報 7，應為 4 |
| NPU 檢查順序下，維度超出範圍（FH = 0）而且 B 也錯時報 SHAPE，應先報 LAYER_SIZE | 依內容算大小時直接用原始欄位（負數或溢位就不可能相等），先比位元組數 | 新的情況先紅：報 4，應為 3 |
| DMA 忽略匯流排的回應：範圍在「RAM」裡但沒有裝置或裝置拒收（例如 tohost）時，讀到 0、寫入被丟掉，照樣 DONE | 啟動時讀輸入、試讀輸出區，有讀不到的位元組就是 ERR_ADDR；完成時寫入失敗也報 ERR_ADDR；規格第 10 節寫明 | 新測試 `DmaRangeMustBeReachable` 先紅 |
| `device.h` 的註解寫暫存器到 0x04C，實際到 0x048 | 改正 | — |
| `bitexact run` 沒辦法選 NPU 的功能模型模式，規格第 10 節卻寫了這個模式 | `run` 加上 `--npu-model=cycle|functional` | 新的 npu-run 情境先紅（組語程式讀到的 CYCLES 是 16） |

單元測試 243 個、`test_npu_run.sh` 29 個；回歸照樣 30 項。


## Step 18 — 韌體驅動與中斷（2026-12-20）

### 驗收

- 模擬器：機器模式外部中斷。`mip`（0x344）讀回 MEIP，寫入沒有作用；每一步開始時 `mstatus.MIE`、`mie.MEIE`、`mip.MEIP` 都是 1 就在這條指令之前進 trap（`mcause` = 0x8000000B、`mepc` = 這條指令、`mtval` = 0、沒有指令退休）；`wfi`（0x10500073）解碼並當成 nop。
- `NpuDevice::irq()` = IRQ_EN && (DONE || ERROR)；`System` 每一步在 NPU 走完一個週期之後把它交給核心。組語程式 `test/asm/npu_irq.S`：寫 START（含 IRQ_EN）之後的第 59 個 addi 被打斷（mepc 指向它、那時做完 58 個），處理程式清 DONE、mret 回去做完剩下的 42 個，只進一次 trap。
- 規格 7.4 補上核心那一側的說明（何時進 trap、`wfi`）；NPU 的行為沒有變，版本維持 1.2。
- 韌體：`fw/drivers/npu.c`（設定一層、啟動、輪詢或等中斷、檢查錯誤；暫存器全用產生的 `regs.h`）、`fw/drivers/npu_trap.S`（存 16 個呼叫端保存的暫存器、呼叫 C、mret）、`fw/apps/npu_demo.c`（模型與影像 `.incbin` 進 ELF，逐層呼叫驅動，每層輸出接續算 CRC-32，最後一層取最大的通道）。同一份程式用 -D 建四個 ELF：輪詢、中斷、錯的參數、純 CPU。
- `tests/test_npu_fw.sh` 9 個情境全過：輪詢版與中斷版、NPU 功能模型與架構模型，四種組合的每層檢查碼與 100 張的預測都和 `scripts/npu_fw_reference.py`（從 `npu-run --dump` 算）逐行相同，答對 96 張（和 `npu-run --count 100` 相同）；中斷版處理 700 次中斷（100 張 × 7 層）、輪詢版 0 次；韌體加總的 CYCLES = 245300 = 2453 × 100，功能模型時 11200 = 16 × 700；第 0 層 IN_C 寫錯時韌體印出 `npu error 4 (SHAPE) at image 0 layer 0` 並以非 0 結束；純 CPU 版（約 285 萬條指令）和 Spike 逐指令相同。
- 單元測試 254 個全過（新增 11 個：`test_interrupt.cpp` 7 個、NPU 中斷線 2 個、wfi 的解碼 1 個、模擬器裡的中斷 1 個）；回歸 31 項（新增 npu-fw）。

### 週期模型下的整個推論（baseline）

100 張、NPU 用架構模型（`bitexact run build/dev/fw/npu_demo_<版本>.elf`）：

| 版本 | NPU 週期（韌體加總 CYCLES） | 核心指令數（推論迴圈的 minstret） | 模擬器的總步數 |
|---|---|---|---|
| 輪詢 | 245300 | 8248442 | 8280502 |
| 中斷 | 245300 | 8283542 | 8316338 |

- 指令數的組成：一位元一位元算的 CRC-32 約 786 萬條（拿掉 CRC 只剩 389640 條）。驗證用的檢查碼比推論本身貴近 20 倍；真的產品不會在每層算它。
- 拿掉 CRC 之後的 389640 條裡，約 245300 條是等 NPU：NPU 忙的每一步都是一條等待迴圈的指令（輪詢迴圈 `lw`、`andi`、`bnez` 三條；中斷版 `wfi`、`lw`、`beqz` 三條）。`wfi` 是 nop，所以用中斷不會讓核心少跑指令。
- 中斷版多 35100 條 = 700 次 × 約 50 條：進 trap 一步、存取 16 個暫存器、呼叫 C 的處理程式、清旗標、mret。

### 先紅的證據

- 單元測試：11 個新測試對著空殼（`Op::WFI` 不解碼、`mip` 不存在、`set_external_interrupt` 與 `irq()` 不做事）有 9 個失敗；「三個條件缺一就不進 trap」本來就成立，「處理程式裡不會再被打斷」原本因為取到全 0 的指令而假性通過，改成先放一條 addi 之後由突變確認（見下）。另外 3 個舊測試跟著紅、照計畫改寫：解碼向量要多一筆 wfi（`gen_decode_vectors.py` 重新產生）、`mip` 不再是「不存在的 CSR」、`wfi` 不再是保留的編碼。
- `tests/test_npu_fw.sh`：韌體還沒寫時 4 個 ELF 都不在（無法量測）；寫好之後一次全過，所以用三個突變確認每一類情境都抓得到（見下）。
- 寫的過程中自己的測試腳本有一個錯：失敗時印差異的 `diff | head` 在 `set -e -o pipefail` 下讓整支腳本提早結束，後面的情境沒跑；改成 `{ …; } || true`。

### 突變實驗

| 突變 | 結果 |
|---|---|
| 不檢查 `mstatus.MIE` | `InterruptTest` 3 個失敗（三個條件缺一、位準沒清再進一次、處理程式裡不再被打斷） |
| 不檢查 `mie.MEIE` | `NothingHappensUnlessAllThreeAreOn` 失敗 |
| `System` 不把中斷線交給核心 | 中斷版在 3000 萬步內沒寫 tohost（逾時）；4 個情境失敗，輪詢版照樣通過 |
| 驅動不看 STATUS.ERROR | 錯的參數那一項失敗（韌體以 0 結束） |
| 韌體每層都用模型輸入的 zero point | 輪詢、中斷兩版都不同：第 0–2 層的檢查碼相同，第 3 層（ReLU，夾在 IN_ZP）開始不同，答對從 96 掉到 12 張 |

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| 模擬器（hart、csr、decode、trap、device、system） | 淨增約 40 |
| fw/drivers/npu.c ＋ npu.h ＋ npu_trap.S | 約 125 |
| fw/apps/npu_demo.c ＋ npu_blobs.S | 約 145 |
| test/test_interrupt.cpp | 約 110 |
| test/asm/npu_irq.S | 約 55 |
| tests/test_npu_fw.sh ＋ scripts/npu_fw_reference.py | 約 155 |

和預估的約 350 行（韌體 C 與模擬器的中斷）相近：約 310 行。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 用中斷就能省下等待的指令 | 這個模型的 `wfi` 是 nop：中斷版的等待迴圈照樣每一步一條指令，還多了每次約 50 條的進出 trap | 規格 7.4 寫明；baseline 記下兩版的指令數。真的要省，要讓 `wfi` 停住（D66 的後備） |
| 每一層只要傳層紀錄與輸入的位址 | ReLU 和池化的層紀錄裡沒有 zero point，NPU 用 IN_ZP 當下限：韌體要自己沿著層傳 zero point | 啟動時從卷積、全連接的紀錄讀出輸出的 zero point（內容的第 10、第 5 個 i32）；突變證明傳錯時第 3 層開始不同 |
| 失敗時印出差異是附帶的事 | `set -o pipefail` 下 `diff` 回傳 1，整支腳本跟著結束，後面的情境默默不跑 | 印差異的管線一律 `{ …; } || true`；突變實驗才看出來 |
| CRC 只是附帶的檢查 | 一位元一位元的 CRC-32 佔整個推論 95% 的指令 | baseline 分開記「拿掉 CRC」的數字，第 18 章拿來說明驗證的成本 |

### Step 18 自審之後（同一個 PR）

`/code-review` 找到 7 個小問題，全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| 逾時或失敗時，`bitexact run` 印的「第一次／最後一次 trap」會是正常的 NPU 中斷，蓋掉真正出錯的例外 | `RunResult` 另外數中斷（`interrupts`），first／last trap 只記例外；失敗時印「中斷 N 次」 | `System.NpuInterruptIsTakenBeforeTheNextInstruction` 改成檢查中斷次數 = 1、沒有例外，先紅；`test_npu_fw.sh` 新情境（10 萬步逾時）先紅 |
| 寫 `mip` 不進逐指令紀錄，Spike 會印 `c836_mip` | `mip` 不再當成常數 CSR | 用 Spike 跑 `csrw mip` 確認它會印；新測試 `WritingMipIsLoggedLikeSpike` 先紅。另外發現 Spike 的 `mip` 讀回 0x80：它有計時器、`mtimecmp` 預設 0，MTIP 一直是 1；本模型沒有計時器，讀 `mip` 的程式不能和 Spike 逐指令比（D65 補註） |
| 韌體在 NPU 已經寫完輸出之後才檢查大小，太大時緩衝區已經被蓋過頭 | 啟動之前用層紀錄算輸出的上限（卷積 H × W × C_out 等）再比；輸入也先比 | 把 `MAX_TENSOR` 改成 256 編一份：第 0 層（512 位元組）啟動之前就停在 `tensor too large` |
| 影像檔的形狀沒和模型比對；模型、影像的長度沒檢查 | 檢查影像檔的魔術字、形狀、長度；層紀錄不得超出模型檔 | 用 `-DNPU_DEMO_IMAGES=301` 編一份：停在 `not enough images` |
| 超過 10 類時韌體只印個位數、標準答案印整個編號，對不上 | 兩邊都拒絕超過 10 類 | —（入庫的模型 10 類） |
| 組語程式的「只進一次 trap」其實沒檢查到次數 | 同第一列：數中斷次數 | 同上 |
| 組語程式的處理程式改了主程式也用的 t1 | 改用主程式碰不到的 t5 | — |

修正之後韌體多了檢查，-O2 的程式碼排列也跟著變：100 張的核心指令數變成輪詢 8248442、中斷 8283542（上表已更新；拿掉 CRC 是 389640、424740）。單元測試 255 個、`test_npu_fw.sh` 10 個情境；回歸照樣 31 項。

## Step 19 — 一鍵回歸與問題定位（2026-12-20）

### 驗收

- `scripts/regress.sh`：完整版 33 項（新增 locate-tests、regress-locate-tests），本機與 CI 全過；`--quick` 29 項（只用 GCC、略過兩支在副本裡重跑回歸的慢測試，總表標成「略過」）；`--only` 只跑列出的項目（名字打錯結束碼 2）。每一項一行，失敗時印 log 的最後 15 行，再由 `scripts/locate_failure.py` 自動定位；最後一張總表（照顯示寬度對齊）。結束碼 0／1／2。
- `scripts/locate_failure.py`：建置（第一個 error）、單元測試（測試名與第一個失敗的檢查）、riscv-tests（哪一項、和 Spike 的第一條分歧）、spike-diff、e2e-cnn（對 NumPy：第一個不同的影像、層、座標；用累加器分類乘加或再量化；附 NumPy 的再量化與 `--explain`）、cycle-vs-functional 與 e2e-cycle（架構對功能，依序試三種緩衝區）、npu-fw（NPU 錯誤碼、第一個不同的層、中斷版逾時）。
- 模擬器的除錯輸出：`bitexact npu-run --explain I,L,Y,X,C`（`src/npu/explain.cpp`）照規格從這一層的輸入重算一個元素，每一項乘積與累加、bias、再量化、zero point、夾住各一行，附上模型實際算出的值；可配 `--npu-model=cycle`。
- `scripts/e2e_compare.py` 的比對迴圈抽成 `compare()`，定位工具共用。
- CI：push 與 PR 跑 `--quick`；每晚（台北 02:00）與手動觸發跑完整版。README：怎麼跑、每一項在驗什麼、目前的通過數。
- 四種突變（`tests/test_regress_locate.sh`）都讓回歸變紅、定位正確：

| 突變 | 紅的項目 | 定位 |
|---|---|---|
| SLTU 當成有號比較 | riscv-tests | rv32ui-p-sltu；和 Spike 比第 95 條 pc=0x800001f8，x14 本模型 0、Spike 1 |
| 移位的捨入剛好一半時一律進位 | e2e-cnn | 影像 1 第 0 層 conv2d 座標 (2, 5, 4)：累加器都是 6780、輸出 −118 對 −119 → 錯在再量化；NumPy 移位得 9、C++ 得 10 |
| MAC 陣列 skew 少一個週期 | cycle-vs-functional | 影像 0 第 0 層座標 (0, 0, 0)：架構模型累加器 3900、功能模型 5580 → 錯在乘加；`--explain` 照規格 5580、模型 3900 |
| 韌體把 IN_C 寫到 IN_W 的位址 | npu-fw | NPU 錯誤碼 4（SHAPE），第 0 張第 0 層；提示查驅動寫的暫存器與位址 |

- 單元測試 255 個（沒有新增：這一步的測試都是腳本）；`test_npu_run.sh` 40 個（新增 11 個 `--explain`）；`test_regress.sh` 12 個情境（新增 5 個）；`tests/test_locate_failure.py` 8 個；`tests/test_regress_locate.sh` 4 個。

### 時間（本機、已經建置過）

| 版本 | 項目 | 時間 |
|---|---|---|
| 完整版 | 33 | 約 8 分 36 秒（regress-self-test 292 秒、regress-locate-tests 66 秒、npu-fw 55 秒、spike-diff 24 秒） |
| `--quick` | 29（略過 2） | 約 2 分 10 秒 |

### 先紅的證據

- `--explain` 的 11 個情境：實作之前 9 個失敗（另 2 個「用法錯誤」本來就回 2）。
- `tests/test_regress_locate.sh` 與 `test_regress.sh` 的新情境：實作之前 `regress.sh` 不接受任何參數，`--only` 直接結束碼 2，全部失敗。
- `tests/test_locate_failure.py` 是在定位工具寫好之後才補的（只測從 log 撿資訊與分類這些純函式）；定位本身先紅的證據是上面的突變測試。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| src/npu/explain.cpp ＋ explain.h ＋ main.cpp 的 `--explain` | 約 170 |
| scripts/locate_failure.py | 約 230（腳本，不計入預估） |
| scripts/regress.sh | 淨增約 85 |
| tests/test_regress_locate.sh ＋ test_locate_failure.py | 約 115 |

模擬器的除錯輸出約 170 行，比預估的約 100 行多：卷積、depthwise、全連接、池化、ReLU 各一種逐步計算，加上命令列的檢查。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 總表用 `cut -c` 切前 90 個字就好 | `cut -c` 在 C 語系下切的是位元組，切在中文字中間，印出亂碼 | 用 Python 照字數切；對齊也照顯示寬度（中文佔兩格） |
| 定位只要找「錯最多」的那一層 | 錯誤往後傳：再量化突變時第 4 層有 281 張不同，但源頭在第 0 層 | 一律找第一個不同的影像、層、座標 |
| 四種突變各用一份副本 | 每份都要從頭建置 | 共用一份副本、依序改壞與改回來，後三種只要增量建置，整支約 1 分鐘 |
| 回歸腳本在副本裡跑不了官方測試 | 副本沒有子模組 | 突變測試把子模組用連結指回原本的 repo（只讀） |

### Step 19 自審之後（同一個 PR）

`/code-review` 找到 10 個問題（3 個重要），全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| 韌體的定位只在 NPU 功能模型下重跑，只有架構模型才出錯時找不到位置（重要） | 和 `test_npu_fw.sh` 一樣跑輪詢、中斷 × 功能、架構四種，定位行寫出是哪一種 | 新測試（假的 bitexact，只有架構模型回報錯誤碼）先紅 |
| `--only` 列了建置之後的項目卻沒列建置時，會拿舊的 bitexact 測，可能假性通過（重要） | 自動補上 build-gcc 並印一行說明 | `test_regress.sh` 新情境先紅 |
| 架構模型本身跑不完（例外）時沒有定位（重要） | 傾印失敗就把那個緩衝區設定與錯誤訊息當成定位 | — |
| `--explain` 的一行固定 256 位元組，長的池化窗會被截斷 | 先量長度再寫 | — |
| 總表用 `\|` 分欄，定位文字裡的 `\|`（編譯錯誤可能有）會把它切斷 | 改用 0x1F 分欄 | — |
| `--explain` 跑不成時，定位只印一個空的標題 | 印出它的錯誤訊息 | 新測試先紅 |
| 兩份傾印的形狀不同時，定位工具自己出錯 | 形狀不同直接當成位置 | 新測試先紅 |
| `--quick --only build-clang` 被說成「不認得的項目」 | 說明是被 `--quick` 或 REGRESS_COMPILERS 排除 | `test_regress.sh` 新情境先紅 |
| 突變測試改回檔案時用 clone 的 HEAD，蓋掉工作目錄裡沒 commit 的修改 | 從工作目錄複製回來 | — |
| 模型沒有給累加器時 `--explain` 印「模型算的：0」，像是真的不同 | 改印「模型沒有給累加器」 | — |

`tests/test_locate_failure.py` 11 個、`test_regress.sh` 14 個情境。修正後完整回歸再跑一次：33 項中 31 項過，book 與 regress-self-test 因為第 19 章引用的那一行程式改了而紅；更新章節、重錄之後兩項都過，`--quick` 29 項全過。

## Step 20 — SystemVerilog 與 Verilator 起步（2026-12-22）

### 驗收

- `scripts/build_verilator.sh`：從原始碼建置 v5.054（commit `bbb60a4039`）；第二次執行看到同一個 commit 就直接結束。`check_host_env.sh` 檢查版本（至少 5.050）與 commit，GTKWave 沒裝只是 WARN。
- `rtl/sat_clamp.sv`（33 位元 → int8 的夾值）與 `rtl/skew_delay.sv`（第 r 列晚 r 個週期），共用常數在 `rtl/npu_pkg.sv`。`verilator --lint-only -Wall`：2 個模組、0 個警告。
- `bitexact_rtl_tests` 7 個測試（自審後 9 個），Debug ＋ ASan／UBSan 全過：

| 測試 | 驗什麼 |
|---|---|
| SatClamp.AroundTheBounds、HighBitsMatter、RandomLikeStdClamp | 上下界的前後各一個值、33 位元的最大與最小；只有高位元不同的輸入；10 萬組隨機輸入等於 `std::clamp` |
| SkewDelay.RowRIsRCyclesLate、KeepsSignAndWidth、RandomStream、ResetClearsEveryStage | 第 r 列剛好晚 r 個週期；−255 與 255 原樣出來；長的隨機資料流一個都不少、不重複；重置清掉每一級 |

- 突變：延遲線的兩個 `<=` 寫成 `=`。靜態檢查先指出 `skew_delay.sv:28`、`:32` 的 `BLKSEQ`；關掉那條警告再跑，測試說「週期 1、第 2 列：應該晚 2 個週期，實際只晚 1 個（早了 1 個）」。`tests/test_regress_locate.sh` 把這個突變放進回歸，兩種抓法各一個情境，定位都正確。
- 波形：`BITEXACT_WAVES=<目錄>` 錄 FST；用 `fst2vcd` 讀回來的值，和第 20 章圖 20.5 的表相同。
- 回歸新增 `rtl-lint`、`rtl-unit`：完整版 35 項、`--quick` 31 項。

### 時間（本機，4 核心）

| 項目 | 時間 |
|---|---|
| 建置 Verilator（同一時間也在建 Spike） | 8 分 11 秒 |
| rtl-lint、rtl-unit（已經建置過） | 各不到 1 秒 |
| 完整回歸（同一時間也在做別的事） | 10 分 51 秒（regress-self-test 392 秒、regress-locate-tests 80 秒） |

### 先紅的證據

- 兩個模組先只有空殼（輸出固定 0）：7 個測試紅了 6 個。`ResetClearsEveryStage` 在空殼上是綠的（重置後本來就該是 0），改用突變證明它會紅：拿掉重置那一段，它在「重置後第 0 個週期」失敗。
- `tests/test_check_host_env.sh` 新增 6 個情境，實作之前 6 個都紅；現在 26 個全過。
- `tests/test_locate_failure.py` 新增 4 個，實作之前都紅；現在 15 個全過。

### 行數

| 檔案 | 不含空白與註解的行數 |
|---|---|
| rtl/*.sv | 44 |
| CMake（rtl/、test/rtl/、根目錄） | 約 36 |
| test/rtl/（測試與 `dut.h`） | 約 195（測試，不計入預估） |
| build_verilator.sh、lint_rtl.sh | 72（腳本，不計入預估） |

預估約 150 行，實際約 80 行。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 換輸入之後 `eval()` 一次、存一次波形，撥時脈再存一次，波形就對了 | 同一個時間點存第二次會被 FST 丟掉，波形上看起來輸入是在上升緣才換的 | `settle()` 只算不存；`tick()` 在上升緣的前後各存一次 |
| 在輔助函式裡用 `ASSERT_EQ`，一錯就會停 | 它只離開那個函式，外面的迴圈照跑，一個錯印出幾百行 | 迴圈裡檢查 `HasFatalFailure()` |
| 突變只要改一個 `<=` | 同一塊裡混用 `<=` 與 `=` 是另一種錯誤，示範不出「資料一路衝到底」 | 兩個一起改 |
| 警告全開，共用的 package 也不會有問題 | 5.054 對每個頂層沒用到的常數報 `UNUSEDPARAM`（5.020 不報） | 只在 `npu_pkg.sv` 關這一條（D91） |
| `find_package(verilator)` 照文件寫就好 | CMake 3.27 起對 `VERILATOR_ROOT` 這個變數名印開發者警告（CMP0144） | 明確設成新行為 |

### Step 20 自審之後（同一個 PR）

`/code-review` 找到 7 個問題（3 個重要），全部修正：

| 問題 | 修正 | 證據 |
|---|---|---|
| Step 7–17 教學章的突變腳本只複製 `src/`、`test/` 等目錄，根目錄的 CMake 現在預設要 `rtl/`，7 支都停在設定階段；另外 Step 7、8 的兩支從 Step 9 加了 `fw/` 之後就已經跑不動（重要） | 9 支的建置都加 `-DBITEXACT_RTL=OFF`，後兩支再多複製 `fw/` | 9 支重跑，突變都照章裡的樣子被抓到 |
| 不只一個 RTL 測試失敗時，定位把第一個測試的名字配上另一個測試的週期（重要） | 週期那一行與它後面第一個 FAILED 配對 | 新測試先紅 |
| `BITEXACT_WAVES` 指到不存在的目錄時，測試全綠、卻沒有波形也沒有訊息（重要） | 自動建目錄；檔案開不起來就讓測試失敗 | 新測試先紅 |
| 某一列「太晚」時，訊息還是說「只晚 3 個（早了 -1 個）」 | 早與晚分開說 | 新測試先紅 |
| `build_verilator.sh` 給相對路徑，下載完才在 configure 失敗 | 先轉成絕對路徑 | 修正前實跑失敗、修正後 configure 收到絕對路徑 |
| clang 建的 RTL 測試從來沒有跑，README 卻說兩個編譯器都跑全部 | clang 的 `unit-clang` 連 RTL 一起跑；GCC 的另外算在 `rtl-unit` | `unit-clang` 264 個全過（255 ＋ RTL 的 9 個） |
| `test_regress_locate.sh` 的開頭還寫四種突變 | 改成五種，補上第 5 項 | — |

修正後完整回歸 35 項全過（9 分 31 秒）。CI（PR #21）：從零建置 Verilator 兩次，4 分 39 秒與 4 分 7 秒；快速回歸兩次都過。

## Step 21 — 再量化單元的 RTL（2026-12-24）

### 驗收

- `rtl/requant.sv`：四段組合邏輯，標準答案是 C++ 的 `requantize`。`Requant.*` 4 個測試全過，每一組都比四個值（左移夾值、SRDHM、RDBPOT、最後的 int8）：4725 組極端值、入庫的 100,000 組（同時比 NumPy 的答案）、隨機 1,000,000 組（活化範圍也隨機）。
- 突變（`docs/examples/step21/mutate.sh`）：

| 突變 | 10 萬組裡不同 | 100 萬組裡不同 | 指到的段 |
|---|---|---|---|
| SRDHM 向 0 截斷 → 直接算術右移 | 49,088 | 484,354 | SRDHM |
| RDBPOT 的門檻不分正負（.5 的規則） | 2,792 | 5,853 | RDBPOT |
| 漏掉 `$signed`，`>>>` 變成補 0 | 42,849 | 181,017 | RDBPOT |

- CI 的 Verilator 快取確認有效：12/23 每晚那次的 `Build Verilator` 0 秒（Step 20 留下的未確認事項，結案）。

### 先紅的證據

- 空殼（輸出固定 0）：4 個測試全紅。第一版實作再紅一次：4 個都指在 RDBPOT（見下面踩坑第一條），修正後全綠。
- `tests/test_locate_failure.py` 新增 1 個（「第一個不同：」那一行），實作之前紅；現在 17 個。

### 行數

`rtl/requant.sv` 42 行（不含空白與註解），預估約 100。測試 121 行、突變腳本與教學書的工具（`svgkit.py`、`record_runs.py`）不計。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| `(high >>> right) + 32'(remainder > threshold)` 是算術右移 | 比較的結果是無號，整個運算式跟著變無號，`>>>` 變成補 0：−68 右移 2 位得到 1073741807。Verilator 的 `-Wall` 沒有警告，正數也都對 | 那一項包 `$signed()`；中間值直接指到第 3 段 |
| SRDHM 錯 1，最後的 int8 就會錯 | 很多時候第 3 段的捨入又把兩邊變回同一個數 | 測試比每一段的中間值，不只比最後的結果 |
| 突變可以把條件換成固定的 0 | 有些線就沒有人用了，`-Wall` 讓設定階段先失敗，跑不到測試 | 突變改「加 1 變加 0」，每條線都還有人用 |

### Step 21 自審之後（同一個 PR）

`/code-review` 找到 6 個問題（1 個重要），全部修正；`requant.sv` 本身沒有問題：圖的程式用了 Python 3.12 才有的巢狀 f-string（文件寫 3.11 以上）；「一萬組隨機全過」和自己量到的 0.6% 矛盾，改成幾十組；`record_runs.py` 檔名打錯時結束碼改成 2；突變腳本在突變沒被抓到時會失敗；圖的 assert 失敗時說得出是哪一張圖；定位工具的說明補上新格式。

## Step 22 — PE 與 MAC 陣列的 RTL（2026-12-24）

### 驗收

- `rtl/pe.sv`（一次乘加、三個暫存器）與 `rtl/mac_array.sv`（N×N 個 PE、斜切延遲線、有效訊號）。編成 N = 2、4、8 三種。
- `MacArrayRtl.*` 6 個測試：規格 4.3 的例子 A 7 個週期逐格相同；N = 2、4、8 各 1000 個隨機矩陣（P 1–12、K 1–3N、M 1–2N），每個週期、每個 PE 的部分和與每一行的有效訊號都和架構模型的事件相同；最大的乘積；連續兩塊不受殘留值影響。共約 2.9 秒（Debug ＋ sanitizer）。
- 架構模型的事件多一個欄位 `psum`；原本的 255 個單元測試不變、全過。
- 突變（`docs/examples/step22/mutate.sh`）：

| 突變 | 第一個不同的地方 |
|---|---|
| 斜切少一個週期 | 週期 3、PE(1, 0)：9，應該是 5 |
| 部分和的暫存器少 1 位元 | 週期 13、PE(5, 0)：66304，應該是 −195840 |
| 權重當成無號數 | 週期 3、PE(0, 1)：255，應該是 −1 |

Step 15 對 C++ 模型做同樣的斜切突變時，看到的是輸出座標 (0, 0, 0) 的累加器不同；這裡直接指到第一個拿錯輸入的 PE。

### 先紅的證據

空殼（輸出固定 0）：6 個測試全紅，都指在第一個 `Mac` 事件（例子 A 是週期 2、PE(0, 0)）。實作之後第一次就全綠，所以另外用上面三種突變確認測試分得出對錯。

### 行數

`rtl/pe.sv` 27 行、`rtl/mac_array.sv` 47 行、CMake 8 行（不含空白與註解），預估約 200；C++ 模型 3 行。測試 134 行不計。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 突變「部分和少 1 位元」改 `PSUM_W` 就好 | 輸出腳跟著變窄，測試用原本的寬度解讀，第一格就不同，看不出是溢位 | 只把 PE 裡的暫存器少存 1 位元，腳位不變：第 4 列存錯、第 5 列看得到，和算的一樣 |
| 沒用到的輸入放 0 最乾淨 | 放 0 會蓋住「不該看的時候看了輸入」這種錯 | 閒著的輸入放很大的值 |

### Step 22 自審之後（同一個 PR）

`/code-review` 找到 6 個小問題，全部修正；兩個模組本身沒有找到問題。圖 22.4 與內文數列的起點不一致；突變工具在建置失敗、突變沒被抓到時現在會說原因，而且先確認沒突變時全綠；測試餵的週期比模型多時說得出是第幾個週期；例子 A 的部分和補上手算值（之前只比事件的時刻）；`mac_array.sv` 開頭的用法補上「排空」。

## Step 23 — 矩陣乘法引擎的 RTL（2026-12-24）

### 驗收

- `rtl/gemm_ctrl.sv`（狀態機）、`rtl/acc_bank.sv`（累加器）、`rtl/gemm.sv`（接起來，含 N 個再量化單元）。編成 N = 2、8。
- `GemmRtl.*` 6 個測試：規格 4.4 的例子 B 28 個週期；N = 2、N = 8 各 1000 組隨機 (P, K, M)（每 100 題有一題 P = 256，用滿累加器的列數）；連續啟動 300 組，中間不空週期；溢位的五種邊界；K = 8180 而且全部是最大的乘積。每個週期都比「在載入第幾列／送進第幾個向量／再量化第幾個」與 overflow，每個輸出都比累加值與 int8；總週期 == G(P, K, M)，容差 0。共約 10 秒（Debug ＋ sanitizer）。
- 突變（`docs/examples/step23/mutate.sh`，例子 B）：

| 突變 | 第一個不同的地方 |
|---|---|
| 排空少等一個週期 | 週期 5：RTL 已經在載入第 0 列 |
| bias 每一塊 K 都加一次 | 週期 12、輸出 (0, 0)：累加值 50，應該是 40（多了一次 bias 10） |
| 計數器忘了減 1 | 週期 6：應該載入第 0 列，RTL 還沒開始 |

### 先紅的證據

`gemm.sv` 空殼（輸出固定 0）：6 個測試全紅，都在週期 0「應該載入第 0 列」。

### 行數

設計 約 205 行（不含空白與註解），預估約 300。測試 187 行、`scripts/wave_table.py` 不計。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 改了 .sv，增量建置會自己處理好 | Verilator 多產生一個 `V*__ConstPool` 檔時，CMake 的檔案清單還是舊的，連結找不到符號；重跑 `cmake` 也沒用，因為它只看參數有沒有變 | D102：內容一變就重列；內容沒變的 C++ 檔不會重編 |
| 不接的輸出腳留空就好 | `-Wall` 報 `PINCONNECTEMPTY` | 只在 `gemm.sv` 關這一條，並寫明是故意不接的 |

### Step 23 自審之後（同一個 PR）

`/code-review` 找到 5 個問題，全部修正；RTL 的行為沒有找到問題，主要是測試的漏洞：

| 漏洞 | 修正 | 修正後的測試抓得到嗎 |
|---|---|---|
| 說「用滿 256 列」，其實 P 是 1 到 256 的亂數，最大只到 252 | 每 100 題固定 P = 256 | `ACC_ROWS` 改成 253：輸出 (253, 0) 累加值不同 |
| 不該舉的時候舉起 overflow，測試不管 | 每個週期都比 overflow | 拿掉 `out_valid[c]`：週期 0「不在再量化，卻舉起 overflow」 |
| `streaming` 沒有比過 | 和模型「向量進 PE(0, 0)」的事件比 | 多舉一個週期：週期 4「RTL 送進第 0 個向量，模型 沒有」 |

另外：`wave_table.py` 讀不了波形時說原因（結束碼 2）、沒給名字的狀態照印數字；`gemm_ctrl.sv` 一句講錯的註解。

## Step 24 — 緩衝區與位址產生（2026-12-24）

### 驗收

- `rtl/addr_gen.sv`、`rtl/npu_compute.sv`、`rtl/byte_buffer.sv`、`rtl/npu_core.sv`；C++ 端 `layer_config()` 算步長、`weight_buffer()` 排 WBUF。
- `AddrGen.*` 3 個測試：不對稱 padding、5×5 的例子、1000 種隨機形狀（含 stride 比圖大很多的 20 組）；每個 (p, k) 的座標與圖外旗標都和照定義（乘法）重算的相同。
- `LayerCompute.*` 6 個測試：累加值、int8 輸出、每個位元組剛好寫一次、計算週期 == 規格 4.2 的公式（容差 0）：

| 來源 | 跑 | 放不進緩衝區而略過 |
|---|---|---|
| `conv.bin`（NumPy 的答案；1000 組，兩張一批的拆成兩次） | 1085 | 0 |
| `dwconv.bin`（同上） | 1095 | 0 |
| 大的隨機形狀（和功能模型比） | 150 | 53 |
| 全連接（含 K = 8180） | 100 | 0 |
| 小 CNN 第 0、2、4、6 層 × 5 張：236、736、108、370 週期 | 20 | 0 |

- 溢位：剛好到界線不舉、任何一次矩陣乘法超出就舉、下一層從 0 開始。
- 共約 30 秒（Debug ＋ sanitizer）。
- 突變（`docs/examples/step24/mutate.sh`）：

| 突變 | 第一個不同的地方 |
|---|---|
| 圖外送輸入 zero point 而不是 0 | 輸出座標 (y=3, x=0, c=0)：累加值 −50221，應該是 −39551 |
| 圖外沒有擋 | 同一個座標：累加值 −28881 |
| 換列時從目前的位置加 | 第 4 個位置、第 0 個輸入 (2, 0, 0)：位址 66，應該是 48 |

### 先紅的證據

`addr_gen.sv`、`npu_compute.sv` 空殼（輸出固定 0）：當時的 8 個測試全紅；位址「RTL 圖外，照定義 位址 0」，每一層都是第一個輸出「寫了 0 次」。`SmallExample` 是之後為了教學頁的波形補的，沒有單獨紅過，用的是同一個比對函式。

### 行數

設計約 390 行（RTL 314、C++ 75，不含空白與註解），預估約 350。測試約 520 行，其中 90 行是從 `test_conv_vectors.cpp` 抽出來的。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 放得進 IBUF 就把整張輸入搬進去 | 輸入 17×21×23、stride 3、濾波器 1×2 時，最後一列沒有窗口碰得到：檢查照 16 列算（7728 位元組），整張是 8211 位元組，繞一圈蓋掉開頭 | 測試照規格 8.1 的 r_in 搬；Step 25 的 DMA 也照同一個數字 |
| 訊號可以叫 `inside` | 是保留字 | 改叫 `in_image` |
| 規格把 IBUF 講清楚了 | 沒有說一個週期能讀幾次；另外 WBUF 除了權重還要讀 m、s、bias | 規格 1.3 寫明埠數；參數借載入權重的週期讀，不多花時間 |

### Step 24 自審之後（同一個 PR）

`/code-review` 找到 3 個小問題，全部修正，RTL 與 `layer_config()` 沒有找到問題：測試會數「寫到輸出範圍以外」的次數（之前默默略過）；向量的某一組丟出例外時說得出是第幾組；`phase06.md` 的預期檔案照實際改。

## Step 25 — PPU、DMA 與一整層（2026-12-24）

### 驗收

- `rtl/ppu.sv`、`rtl/dma.sv`，`rtl/npu_core.sv` 換成 DMA 進出；`layer_config()` 支援六種層。
- `NpuCore.TinyCnn`：5 張影像 × 7 層，層紀錄用模型檔裡真正的位元組。輸出、每一次搬運的位址與位元組數、計算／搬運／總週期都和架構模型相同，容差 0：

| 層 | 總週期 | 計算 | 搬（紀錄 + 輸入 + 輸出，位元組） |
|---|---|---|---|
| 0 conv2d | 388 | 236 | 220 + 64 + 512 |
| 1 max_pool | 201 | 64 | 36 + 512 + 128 |
| 2 depthwise | 848 | 736 | 220 + 128 + 128 |
| 3 relu | 101 | 16 | 8 + 128 + 128 |
| 4 conv2d | 255 | 108 | 372 + 128 + 256 |
| 5 avg_pool | 129 | 32 | 36 + 256 + 64 |
| 6 fully_connected | 531 | 370 | 792 + 64 + 10 |
| 合計 | **2453** | 1562 | **4190** |

- `NpuCore.EveryTransferLength`：1 到 17 個位元組，輸出區後面 8 個位元組的記號不變；起點都沒有對齊 8。`OverflowKeepsTheTiming`：溢位時總週期不變、`overflow` = 1，下一層不受影響。
- `Ppu.*`：規格 8.1 的捨入例子、角落的窗口、隨機 1311 層（最大 502、平均 509、ReLU 300；濾波器比圖大而略過 189）。
- `LayerCompute.*`（Step 24 的向量）改成經過 DMA 跑，照樣全部相同。
- 突變（`docs/examples/step25/mutate.sh`）：

| 突變 | 第一個不同的地方 |
|---|---|
| DMA 少搬不滿 8 個位元組的最後一筆 | 影像 0、第 0 層：外部記憶體還在等，位址就換了 |
| 平均直接截斷 | 2 ÷ 4：0，應該是 1；−2 ÷ 4：0，應該是 −1；−6 ÷ 4：−1，應該是 −2 |
| 平均除以窗口大小 | 角落 (0, 0)：−40，應該是 −90 |

### 先紅的證據

`ppu.sv`、`dma.sv` 空殼（輸出固定 0）：`Ppu.*`、`NpuCore.*`、`LayerCompute.*` 當時的 12 個測試全紅（「沒有讀層紀錄」「寫了 0 次」）。`TwentyBytes` 是之後為了教學頁的波形補的，和 `EveryTransferLength` 用同一個函式。

### 行數與時間

設計約 290 行（`ppu.sv` 137、`dma.sv` 40、`npu_core.sv` 多 91、C++ 多 22，不含空白與註解），預估約 350。測試約 340 行。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| RTL 單元測試的時間不用管 | 模組變大後 Debug ＋ sanitizer 的 `conv.bin` 從 4.4 秒變 15.8 秒 | 只替每個週期都跑的檔案開 -O1（D112）：1.5 秒；41 個測試共約 20 秒 |
| DMA 少一筆會在輸出看到 | 記憶體那一側也在數，先在交握上看到 | 測試的外部記憶體檢查約定：位址要接著走、有效的位元組要剛好 |

### Step 25 自審之後（同一個 PR）

`/code-review` 找到 3 個小問題，全部修正，RTL 沒有找到問題：

- 測試只有「等 16 個週期、之後每個週期一筆」這一種記憶體，說「換一塊快慢不同的也不用改」沒有證據。補 `NpuCore.UnevenMemory`：先等 0–20 個週期、每一筆之間隨機停 0–3 個，20 張 × 7 層照樣相同。突變「第一次 ack 之後就一直往前數，不看 ack」只有它抓得到：影像 1、第 0 層「搬到一半換了位址」。
- 向量測試沒有查「有沒有做完」與輸出區後面的記號：現在都查。
- 池化、ReLU 的輸出位置可以超過 `dim_p` 的 9 位元（例如 32×32×8 的 ReLU）：`layer_config()` 改成留 1，補 `NpuCore.LargeRelu`。

## Step 26 — RTL 接上模擬器（2026-12-24）

### 驗收

- `bitexact npu-run --npu-model=rtl`：300 張 × 7 層的輸出與累加器和 NumPy 逐位元相同；每張 2453 週期、4190 位元組；每一層的計算、搬運、等待、總週期、流量和架構模型相同（CSV 逐字相同）。
- `bitexact run --npu-model=rtl`：同一支 `npu_demo_{poll,irq}.elf`，100 張的檢查碼、預測都和功能模型相同，NPU 加總 245300 週期、中斷 700 次；中斷版的輸出與步數（8316338）和架構模型完全相同。
- 縮小的緩衝區（各 256）：RTL 明確拒絕（錯誤碼 7），架構模型切塊。
- 裝置的測試（`test/test_npu_device.cpp`）編兩次：15 個兩種模式都過（其中 13 個一字不改），RTL 另有 4 個：DMA 讀、寫的週期，要切塊的層，在 11 個不同的週期中止之後再跑一次。
- `-DBITEXACT_RTL=OFF`：建得起來，`--npu-model=rtl` 說明原因、結束碼 2。
- 突變（`tests/test_regress_locate.sh` 第 6 種，`docs/examples/step26/locate.sh`）：PE 的有號乘法改成無號 → 答對 26／300，定位指到影像 0 第 0 層座標 (0, 0, 0, 1)，累加值 14208，應該是 −6272，「錯在乘加」。

### 先紅的證據

`tests/test_rtl_e2e.sh` 對 Step 25 的執行檔跑：11 項裡 8 項紅（`--npu-model=rtl` 是用法錯誤）。

### 時間（雲端機器，Release，3 次取中間）

| 300 張 | 秒 |
|---|---|
| 功能模型 | 0.018 |
| 架構模型 | 0.040 |
| RTL | 0.553（架構模型的約 14 倍） |

Debug ＋ sanitizer：功能 0.37、架構 1.02、RTL 5.5 秒。

### 自審（PR #27）找到的

- `--wave` 給一個目錄時照樣回報成功，但什麼都沒錄；現在先自己開一次檔、錄完再查大小。
- 直接建立裝置、給 RTL 做不出來的硬體參數（緩衝區 16 KiB、N = 4）時，算出錯的答案還說 DONE；現在建立時就拒絕。命令列一直用預設值，碰不到。
- 定位「最小的模組」只看得到會印週期的測試，夾值模組壞了還是指到大的；現在先排大小，再找週期。
- `--explain` 的座標打錯時，已經把舊的波形檔蓋掉了；現在先查座標再跑。

### 行數

設計約 390 行（`rtl_engine.cpp` 228、兩個標頭 33、`main.cpp`、`device.cpp`、`locate_failure.py` 等淨增約 130，不含空白與註解），預估約 350。測試：C++ 約 180 行、腳本約 70 行。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 錄第 3 層的波形會從 0 開始 | 模擬時間接著前面幾層走，前面空了 1441 個週期 | 開始錄時把時間歸零 |
| 規格 7.2 的啟動檢查照做就好 | 4 個週期內要報錯，但層紀錄還沒讀進來 | 檢查留在 C++，規格第 10 節寫明 |
| 快速回歸全綠就好 | 完整回歸的 `regress-locate-tests` 紅了，而且從 Step 22 就會紅：延遲線被包進 MAC 陣列之後，改壞它時定位先指到包著它的 `GemmRtl` | 定位取最小的模組；之後每個 Phase 至少跑一次完整回歸 |
| 回歸腳本自己的測試約 5 分鐘 | 每份副本都要重編 RTL，變成 712 秒 | 那幾份副本用 `REGRESS_CMAKE_ARGS=-DBITEXACT_RTL=OFF` |

## Step 27 — 隨機指令產生器，和 Spike 比對（2026-12-24）

### 驗收

- 種子 1–200（每支 300 項，平均 540 條指令）：200 支、107906 條和 Spike 逐條相同（PC、指令、寫進的暫存器與 CSR、記憶體位址與內容）。
- 種子 1–1000 都組譯得過；讀程式檢查：往回跳只有倒數的迴圈、沒有跳躍穿過迴圈的邊界、保留的暫存器沒有被寫、載入與儲存都在 256 個位元組裡。
- 這 200 支裡：3911 次除法有 1179 次除以 0；例外 2979 次；兩個來源的指令，用到前 1、2、3 條結果的占 43.6 %、6.8 %、5.9 %（平均挑暫存器時 35.1 %、2.4 %、2.3 %）。
- **沒碰到的**：有號除法的溢位（最小的負數 ÷ −1）一次都沒有。Step 28 的覆蓋率要量出來、改約束。
- 直接拿 32 位元亂數當指令：100000 個裡 4140 個合法，其中 1955 個是 LUI、AUIPC、JAL。

### 突變（`docs/examples/step27/mutations.sh`，隨機程式跑種子 1–100）

| 突變（`src/hart.cpp`） | 官方測試 | 隨機程式 |
|---|---|---|
| SLTU 當成有號數比 | 抓到（1 支） | 第 1 支；100 支裡 77 支 |
| MULHSU 的 rs2 當成有號數 | 抓到（1 支） | 第 1 支；60 支 |
| SRA 補 0 | 抓到（1 支） | 第 1 支；48 支 |
| 沒對齊的載入先動了 rd | 抓到（1 支） | 第 1 支；39 支 |
| SB 的來源暫存器只看編號的低 4 位元 | **沒抓到** | 第 2 支；16 支 |
| DIV 的溢位回傳 0 | 抓到（1 支） | **100 支都沒抓到** |

### 先紅的證據

產生器改壞七個地方，對應的測試各自變紅：種子改用時間、記憶體範圍多一格、迴圈收尾不放標籤、tp 不保留、單條指令的權重不生效、沒有特別的值、位移超出 12 位元。`run_random.sh` 拿掉 `--spike-insns` 時，9 項裡 3 項紅。

### 自審（PR #28）找到的

- `run_random.sh` 有三個情況會說錯話：程式沒有結束時算成「相同」；`--length` 很大或例外很多時，撞到步數上限，報成「不同」；一支比不了，就把別支真的分歧蓋掉。三個都補了先紅的測試。預設的 200 支沒有受影響。
- 產生器兩處和說明不符：熱門暫存器會重複挑到同一個；迴圈裡再抽到 loop 時，改挑別的沒有照權重。改了種子就不再代表同一支程式，所以和 Step 28 的約束一起改。

### 時間（雲端機器，Debug ＋ sanitizer）

`gen-random-tests` 約 8 秒、`run-random-tests` 約 2 秒、`random-isa`（200 支）約 10–20 秒。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| Spike 的 `--instructions=N` 就是最多 N 條 | 每個例外都讓它少算 5000 步：種子 3 在第 20 個例外之後沒有紀錄，看起來像本模型多跑了 25 條 | `--spike-insns`（D121） |
| 特別的值夠多，除法溢位就會碰到 | 要兩個值剛好同時在兩個來源裡，熱門暫存器又很快被改寫；1866 次有號除法 0 次 | 留給 Step 28 用覆蓋率找出來 |

## Step 28 — 指令集的覆蓋率（2026-12-24）

### 功能覆蓋率（`spec/isa_coverage.toml`，475 個情況，另外 9 個寫明理由不算）

| 分組 | 情況 | 官方測試 | 隨機（Step 27 的產生器） | 隨機（改約束之後） | 官方＋改之後 |
|---|---|---|---|---|---|
| 每條指令 | 54 | 54 | 54 | 54 | 54 |
| 暫存器 | 126 | 74 | 126 | 126 | 126 |
| 正負組合 | 72 | 72 | 72 | 72 | 72 |
| 移位量 | 17 | 17 | 17 | 17 | 17 |
| 立即數 | 34 | 9 | 18 | 34 | 34 |
| 比較相等 | 4 | 4 | 4 | 4 | 4 |
| 分支 | 27 | 27 | 16 | 22 | 27 |
| 載入儲存 | 22 | 22 | 22 | 22 | 22 |
| 除法特例 | 8 | 8 | 6 | 8 | 8 |
| CSR | 32 | 25 | 17 | 26 | 32 |
| 例外 | 9 | 6 | 6 | 9 | 9 |
| 相依 | 70 | 48 | 58 | 70 | 70 |
| **合計** | **475** | **366（77.1 %）** | **416（87.6 %）** | **464（97.7 %）** | **475（100 %）** |

- 官方測試 67 支、隨機程式種子 1–200。改約束之後的 200 支共 141755 條，和 Spike 逐條相同（之前 107906 條）。
- 隨機程式還缺 11 個，官方測試都有：beq、bgeu、jal 往回跳 5 個，寫 mstatus、mie 與讀寫 minstret(h) 6 個。
- 不算進分母的 9 個：wfi（Spike 停在那裡等中斷）、讀寫 mip（Spike 有計時器，本模型到 Step 35 才有）、mcause 8、9、12、13、15（只做 M-mode、沒有分頁）、外部中斷（Phase 9）。

### 程式碼覆蓋率（`scripts/code_coverage.sh`；`src/{hart,decode,csr,trap}.cpp` 共 415 行）

| | 官方測試 | 隨機程式 | 合併 |
|---|---|---|---|
| 改約束之前 | 387 | 330 | 389（93.7 %） |
| 改約束之後 | 387 | 351 | 401（96.6 %） |

沒跑過的 14 行：中斷與 `wfi`（另有測試）、`mip` 的讀寫、給 C++ 測試用的 `set_reg` 與 `op_name`、兩個走不到的 `default`、`mstatush` 的寫入、不存在的 CSR 的寫入保護。

### 先紅的證據

`isa_coverage.py` 改壞 9 個地方（先寫再讀、相依差一、例外算兩次、mret 當成例外、三種拒收、解碼、補符號），對應的測試各自變紅；「先寫再讀」一開始沒有測試抓得到，補了一個。

產生器另外兩處照 PR #28 的自審改：5 個熱門暫存器不重複；迴圈裡又抽到 loop 時照權重重抽（之前是平均挑，權重 1000 比 1 的指令變成約 50 比 1）。兩個都有先紅的測試。

### 覆蓋率不等於檢查（`docs/examples/step28/no_checker.sh`）

SRA 改成補 0：覆蓋率一樣 464，200 支一樣跑完；和 Spike 逐條比，97 支不同。

### 時間

`isa-coverage-tests` 不到 1 秒，`isa-coverage` 約 2 秒（用 `random-isa` 留下的紀錄），`code_coverage.sh` 約 26 秒。

### 踩坑與發現

| 原本以為 | 實際上 | 怎麼處理 |
|---|---|---|
| 從規格列就不會漏 | 程式碼覆蓋率指出 mcause、mtval、mcycle 的寫入從來沒跑過，表上沒有任何一條會提醒 | 補 CSR 讀、寫各 12 條 |
| mip 沒有人用，讀寫都會相同 | Spike 的計時器一開機就讓 MTIP = 1，200 支有 103 支不同 | 不比，寫理由 |
| 取指令失敗也是「跳過那一條」 | mepc 是跳去的位址，加 4 還是沒有東西，永遠出不來 | 跳之前先把回來的位址放在處理程式知道的地方 |

### 自審之後改的（PR #29）

mret 回去的那一條馬上又出例外時，舊版看不出來：它不知道 mret 該回到哪裡，就不判斷。200 支隨機程式進處理程式 4400 次，有 120 次緊接在 mret 後面，全都漏數。現在自己記著 mepc（先紅的測試：連續兩個 ecall 要算 2 次）。覆蓋率的總數不變：475 個情況本來就都在別的地方碰到過。

## Step 29 — NPU 的隨機測試、斷言與 RTL 覆蓋率（2026-12-24）

### 1000 個隨機層（`test/rtl/test_npu_random.cpp`，種子 1–1000）

- conv2d 253、depthwise 120、max 134、avg 144、relu 178、全連接 171；溢位 20、做到一半重置再跑 112、記憶體快慢不定 259；1506779 個週期。
- 功能模型、架構模型、RTL：輸出、累加值、overflow 全部相同；架構模型與 RTL 的計算週期、位元組、總週期（記憶體照規格時）全部相同。
- 另外 16 個極端形狀（一邊 1024、窗口 8192 格、630 個通道、P = 256…）也相同。
- Debug（sanitizer）21 秒，Release 加覆蓋率 9 秒。

### 斷言（`rtl/sva/`，4 個模組；`test/rtl/test_sva.cpp` 每一條都紅過）

同一個突變，斷言與最後比對各在第幾個週期（種子 1 的那一層；`docs/examples/step29/mutate.sh`）：

| 突變 | 斷言 | 比對 |
|---|---|---|
| 排空少等一個週期 | 163（`accumulate_before_requant`） | 493 |
| 計數器多數一個 | 150（`stream_not_longer`） | 514 |
| DMA 沒等回應，位址就往前 | 7（`hold_until_ack`） | 不會停，到期限 6596 |
| 輸出沒有擋超出 M 的行 | 164（`column_beyond_m_not_written`） | 500 |
| DMA 少搬最後一筆 | 沒有叫 | 有 |
| 部分和的暫存器少 1 位元 | 沒有叫 | 種子 19 才碰到 |
| 平均沒有補半個除數 | 沒有叫 | 種子 10 |

斷言抓到一個真的錯：`RtlEngine` 在搬到一半被重置時沒有收回 `mem_ack`（`ack_needs_req`，`NpuDevice.SoftResetAnywhereThenRunAgain`）。RTL 不看它，所以 Step 26 起答案一直是對的；已改。

斷言一直開著：`tests/test_rtl_e2e.sh`（Debug）6.4 → 7.4 秒。

### RTL 的覆蓋率（`scripts/rtl_coverage.sh`）

| | 總數 | 不會發生 | 固定的測試 | 隨機的層 | 合併 |
|---|---|---|---|---|---|
| 行 | 147 | 1 | 146 | 146 | 146（100 %） |
| 翻轉 | 21058 | 746 | 19744 | 20054 | 20312（100 %） |
| 情況（covergroup） | 189 | 0 | 172 | 189 | 189（100 %） |

- 不會發生的 747 個點，25 條理由在 `spec/rtl_coverage.toml`：寬度留得比需要的多 238、數值到不了 234、常數或固定的編號 140、對齊 134，加上狀態機走不到的 default 1 行。
- 產生器第一版時，翻轉合併只有 18959（扣掉理由後 93.3 %），看著洞補的約束：啟用函數的上下限（`act_max` 的 8 個位元從沒動過）、細長的形狀到 1024、大的 stride 與窗口、很多通道、三塊資料放在 32 位元位址的任何地方、在整層的任何一個週期重置。
- 「寬度留太多」的 238 個（例如 stride 最多 1024、宣告成 14 位元）沒有改，只記下來。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 斷言早幾個週期發現 | 早三百多個週期；而數值的錯，斷言完全不會叫 |
| 用 `$changed`、`$rose` 寫轉換最直接 | 重置剛放開的那個週期會拿重置之前的值來比，誤報；改用 `\|=>` 與 `##1` |
| `$past(cnt) == dim_p - 1` 是對的 | 下一個週期外面可能已經換了 P，誤報；整個比較都要放進 `$past` |
| 在上升緣呼叫 `sample()` 就好 | Verilator 5.054 會讀到更新後的正反器；先記下來，在下降緣取樣 |
| coverpoint 的名字隨便取 | 量的訊號叫 `start` 時抓到 covergroup 內建的方法，沒有警告 |
| 超出 M 的行，累加器不會寫 | 會寫，只是沒有人用；所以斷言只要求不寫 OBUF（和 phase07.md 原本的寫法不同） |
| 隨機層第一次紅就是抓到 RTL 的錯 | 是測試自己把輸入的尾巴蓋到 bias 上（valid padding 時 `in_bytes` 比整張圖小） |

## Step 30 — 縮小失敗的案例、每晚隨機與覆蓋率門檻（2026-12-24）

### 縮短（`scripts/shrink.py`、`test/shrink_layer.h`）

| 改壞的地方 | 抓到的種子 | 縮短之前 | 縮短之後 | 試了幾次 |
|---|---|---|---|---|
| 模擬器：SRA 補 0 | 3 | 411 條 | 2 條 | 41 |
| 模擬器：SB 的來源只看低 4 位元 | 17 | 408 條 | 3 條 | 61 |
| 模擬器：DIV 溢位回傳 0 | 1 | 439 條 | 3 條 | 20 |
| RTL：部分和少 1 位元 | 19 | conv2d 16×16×11 → 24 通道、窗口 3×5 | conv2d 1×1×8 → 1 通道、窗口 1×1 | — |
| RTL：平均沒有補半個除數 | 10 | avg_pool 7×5×32、窗口 3×3 | avg_pool 1×3×1、窗口 1×2 | — |
| RTL：bias 每一塊都加一次 | 2 | conv2d 188×1×6 → 8 通道、窗口 26×3 | conv2d 1×1×1、窗口 3×3 | — |

一支程式縮短約 10 秒（每次重跑要組譯、兩邊各跑一次、比對）。六個縮短後的案例入庫，正確的版本全部相同。

### 每晚隨機（`scripts/nightly_random.sh`）

本機 1 分鐘的輸出在 `docs/_src/runs/step30/nightly.txt`。CI 每晚 10 分鐘，種子從 `YYYYMMDDNN000000` 起（`NN` 是工作流程編號的末兩位）。

### 覆蓋率的下限（`spec/coverage_floor.toml`）

- 指令集：官方測試 366、隨機程式 464、合併 475；RTL：行 146、翻轉 20312（隨機的層 20054）、情況 189（隨機的層 189）。
- 拿掉「直接安排除法溢位」那條約束：200 支照樣和 Spike 相同，隨機程式 464 → 462，下限抓到。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 「還會不同」就可以繼續刪 | 第一版縮到 `sra x5, x11, x11` 一條：設初值的 li 被刪掉，比到的是兩邊開機後的殘值，正確的模擬器也會不同。改成先把暫存器清成 0，而且要是同一種錯 |
| 分支目標要跟著修 | 標籤不刪就好，最後再拿掉沒有人用的 |
| 隨機層要寫另一套縮短 | 同一個想法，把「刪一段」換成「一個大小變小」 |
| （自審）「走到不同的地方」錯的是上一條 | 一邊進了 trap 時，錯的是下一條，它不在紀錄裡；改成看有沒有一邊照順序走 |
| （自審）每晚一定換到新的日期 | 排程晚了幾個小時：12-22 的 00:02 與 22:43 都有一次，會跑到同一批種子；種子加上第幾次 |
| （自審）層變小就會變快 | stride 變 1 時輸出變多，可能更慢；縮短時也用產生器的上限 |

## 2026-12-24 — Step 31：CPU 的時序規格

- `docs/cpu-timing-spec.md` 1.0；`test/vectors/pipeline_cases.txt` 16 個例子，每一格、總週期、停頓的原因都和第 5 節的公式相同，指令字和 GNU 組譯器相同。
- 測試：`tests/test_pipeline_cases.py` 11 個；回歸多一項 `pipeline-cases`。
- 只有規格，沒有 C++ 程式。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| `jal`、`jalr` 一律當成跳了 | 目標剛好是下一條時，已經抓進來的就是對的。改成一條規則：看下一條是不是 PC + 4 |
| 停頓加起來就是總週期 | 跳躍作廢的 2 個週期會蓋過等值的 1 個；公式寫成 max，再規定先算誰 |
| （自審）第 5 節的公式就是全部 | 漏寫 IF、ID 怎麼算，只在 Python 裡有；補進規格 |

## 2026-12-24 — Step 32：管線模型（沒有 forwarding；乘除法先當成 1 個週期）

| 程式 | 退休 | 週期 | 資料 | 控制 | CPI |
|---|---|---|---|---|---|
| crc32 -O2 | 88677 | 186701 | 74222 | 23798 | 2.105 |
| sort -O2 | 138992 | 236255 | 57663 | 39596 | 1.700 |
| matmul -O2 | 76439 | 126059 | 27592 | 22024 | 1.649 |
| crc32 -O0 | 223636 | 511654 | 263098 | 24916 | 2.288 |
| sort -O0 | 376708 | 833702 | 400142 | 56848 | 2.213 |
| matmul -O0 | 264566 | 607022 | 317464 | 24988 | 2.294 |

- C++ 逐週期的模型和 `scripts/golden/pipeline.py` 的公式：上面 6 支、`npu_irq`（有中斷）、100 支隨機程式，每一個數字都相同。
- 開與不開 `--cpu-model=pipeline`：逐指令紀錄與程式的輸出逐位元組相同。
- 速度（Release，`bench-O2`，4786 萬條）：不開 63 MIPS，開了約 10 MIPS。
- 突變：認錯關上 IF 的那一條（第一版真的有的錯）→ 單元測試 1 個、隨機程式 100 支全部抓到，C 程式都沒抓到；相依連 WB 也看、`x0` 也算相依 → 手畫的例子就抓到。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 手畫的例子加 C 程式就夠 | 「跳躍之後緊接 CSR」兩邊都沒有；要靠混合的測試與隨機程式 |
| 模型寫錯會得到錯的數字 | 也可能永遠轉下去；加了檢查，改成丟例外 |
| （自審）紀錄裡找得到每一次 trap | 第一條就發生、最後一條之後、處理程式第一條又發生的看不到；寫進說明，兩邊會不同所以不會默默放過 |

## 2026-12-24 — Step 33：forwarding、load-use 與多週期運算（乘法 3、除法 34 個週期）

| 程式 | 沒有 forwarding：週期 | CPI | 有：週期 | CPI | 剩下的等值 | 控制 | 多週期 |
|---|---|---|---|---|---|---|---|
| crc32 -O2 | 194893 | 2.198 | 124973 | 1.409 | 4302 | 23798 | 8192 |
| sort -O2 | 241885 | 1.740 | 184426 | 1.327 | 204 | 39596 | 5630 |
| matmul -O2 | 143929 | 1.883 | 116479 | 1.524 | 142 | 22024 | 17870 |
| crc32 -O0 | 519846 | 2.325 | 297631 | 1.331 | 40883 | 24916 | 8192 |
| sort -O0 | 839332 | 2.228 | 564988 | 1.500 | 125798 | 56848 | 5630 |
| matmul -O0 | 624892 | 2.362 | 392035 | 1.482 | 84607 | 24988 | 17870 |

- 兩種設定，C++ 逐週期的模型和公式每一個數字都相同（6 支 C 程式、`npu_irq`、100 支隨機程式）；13 個有 forwarding、9 個沒有 forwarding 的手畫例子逐格相同。
- 剩下的等值全是 load-use。crc32 查表之後馬上用，一個位元組一次，所以是 4302；另外兩支編譯器已經把載入和使用排開。
- sort 的 110 次除法（印十進位數字）多花 3630 個週期，1000 次乘法多花 2000 個。
- 小段組語把 `add` 往後搬兩行：5 次 load-use 全部不見，50 → 45 個週期。
- 突變：load-use 不停、load 在 MEM 也停、多週期少算、EX 忙的時候照樣進指令 → 單元測試都抓到（最後一種第一版沒抓到，補了「後面排了 5 條」的測試）。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 改 C 程式的一行就能減少 load-use | -O2 的編譯器自己會排，改原始碼的順序幾乎沒有影響；改成在組語上示範 |
| 打開 forwarding 後最大的停頓是 load-use | 是跳躍作廢（占總週期兩成左右），這是 Step 34 要處理的 |
| （自審）圖上寫的數字和輸出一樣 | 第 33.3 圖把「沒有 forwarding 一圈幾個週期」寫成 13，實際是 11；數字改成從輸出數 |

## 2026-12-24 — Step 34：分支預測與 CPI 報告（有 forwarding，乘法 3、除法 34 個週期）

| 程式 | 不預測：週期 | CPI | BHT：週期 | CPI | BHT + BTB：週期 | CPI | 猜對（三種） |
|---|---|---|---|---|---|---|---|
| crc32 -O2 | 124973 | 1.409 | 113692 | 1.282 | 101837 | 1.148 | 12.2%、97.1%、97.6% |
| sort -O2 | 184426 | 1.327 | 176658 | 1.271 | 160286 | 1.153 | 37.1%、73.8%、75.4% |
| matmul -O2 | 116479 | 1.524 | 106743 | 1.396 | 95803 | 1.253 | 11.7%、94.2%、94.6% |

- BHT 256 個 2 位元計數器、BTB 64 格（規格 1.1 的 4.6）。
- C++ 與 Python 的公式：100 支隨機程式六種設定（forwarding 開、關 × 三種預測），6 支 C 程式與 `npu_irq` 挑四種，週期、停頓的原因、猜錯幾次都相同。
- 排序最常猜錯的 4 條分支都是和 pivot 比大小（31% 到 42% 猜錯）；資料是亂數，沒有規律。
- 突變：猜錯時不更新計數器、BTB 不比對 PC、晚一個週期更新、IF 認錯是誰關的 → 單元測試都抓到。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 更新表的時刻早一個週期或晚一個週期都會改變結果 | 只有猜錯的更新會改變下一次的答案，而猜錯之後最早也是下一個週期才進 IF：早寫沒有差，晚寫才有 |
| 隨機程式會抓到「晚一個週期更新」 | 5 支沒有抓到；要用自己跳自己的 `jal` 專門測 |
| （自審）圖上的數字手抄就好 | 第 34.1 圖改成讀那一次輸出的檔案，不會和下面的表對不上 |

## 2026-12-24 — Step 35：CLINT、三種中斷與真的會停的 wfi

- 單元測試：`test_clint.cpp` 8 個（含 3 個整台機器的）、`test_interrupt.cpp` 多 4 個（`wfi` 停住與醒來、`mepc`、三種中斷的優先序）；全部 293 個通過。
- `test/asm/wfi_race.S`：計時器設在 1 到 40 步之後各一輪，40 輪都醒得來（1471 步，停住 561 步）。`wfi_race_bad.S`（開著中斷查旗標）在第 6 輪睡死，`bitexact run` 印出停在哪一條 `wfi`。
- 同一支會睡死的程式在 Spike 上照樣通過：Spike 每 5000 條指令才看一次中斷，碰不到那個空隙。
- `test/asm/mip.S`：開機時的 `mip`（MTIP = 1）、寫 `mip`、設好 `mtimecmp` 之後的 `mip`，19 條指令和 Spike 逐指令相同；加進 spike-diff。
- NPU 的韌體（100 張）：每層檢查碼與預測和之前相同。

| 中斷版韌體 | 之前（`wfi` 是 nop） | 現在 |
|---|---|---|
| 退休的指令（推論迴圈的 `minstret`） | 8283542 | 8044342 |
| 總步數 | 8316338 | 8318238 |
| 其中停在 `wfi` | 0 | 241100 |

- 差額：少跑 241100 條等待迴圈的指令；等待迴圈多了關中斷、開中斷，一共多 1900 條（700 層，平均不到 3 條）。241100 − 1900 = 239200，正好是 `minstret` 的差，也只有這 1900 步讓總步數變多。
- 輪詢版完全沒有變（8280502 步）。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 舊的驅動一接上真的 `wfi` 就會卡住 | 100 張 700 次都沒有碰到：每一層至少 16 個週期，中斷來的時候早就睡著了。所以要另外寫一支把中斷放在每一個位置的程式 |
| 關著中斷查旗標，中斷還是會落在迴圈的任何地方 | 計時器可以在任何地方到期，但是只會在「開中斷」的下一條進 trap：40 輪只有兩個進入點 |
| 和 Spike 比就知道等法對不對 | 會睡死的版本在 Spike 上也通過 |

## 2026-12-24 — Step 36：最小的工作切換

- `tests/test_minirtos.sh` 6 項全過（回歸新增 `minirtos`）：時間片 100 到 200 步各跑一次加一次長的，共換 12691 次，31 個暫存器都沒變；檢查迴圈的 31 條指令每一條都被打斷過；和 Spike 的輸出相同（和時間有關的行不比，Spike 換了 339 次）。
- 突變：`switch.S` 少存 30 個暫存器中的任何一個，韌體都以非 0 結束，而且只說出那一個。
- 換一次工作 140 條指令（進入點到 `mret`；存與還原 60 條、`mepc`／`mstatus` 8 條，其他是選下一個與設時間）；其中讀完 `mtime` 之後還有 58 條，所以時間片最少 100 步。
- 共用計數器，兩個工作各加 2000 次：不保護剩 2784（Spike 上 2028；自審修正之前是 3972，改的地方和計數器無關），關中斷保護是 4000。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 少存一個暫存器，錯的就是那一個 | 第一版的測試裡，21 個指對，9 個不是指錯就是直接當掉：弄壞的如果是準備階段的暫存器，或是 `main` 的，錯會散到別處。把迴圈以外的部分關中斷、在工作裡當場檢查之後，30 個都指對 |
| 在 Spike 上也會被切得很碎 | Spike 每 5000 條指令才看一次時間，短的工作從頭到尾都不會被打斷；另外加一次長的 |

## 2026-12-24 — Step 37：FreeRTOS 移植

- FreeRTOS-Kernel V11.3.3（`89592801dd`），原始碼不修改；`tests/test_freertos.sh` 7 項全過（回歸新增 `freertos`）。
- 佇列 4 格，100 個數字：順序正確；送的人碰到 28 次滿、收的人碰到 24 次空；44 個 tick，523912 步，其中 72.3 % 停在 `wfi`。
- 同一個 ELF 在 Spike 上，連這三個和時間有關的數字都相同（28、24、44），雖然每個 tick 的指令數不同；測試只要求其他行相同。
- 一次 trap 的指令數（進入點到 `mret`）：`ecall` 換工作 151–154 條；tick 沒有換工作 134 條，有換 258–262 條。Step 36 自己寫的是 140 條。
- 執行檔 4455 條指令都在 RV32IM 與 CSR 指令之內。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 堆疊用爆，FreeRTOS 的檢查會先說 | 第一版印出來的是 `TRAP mcause=5`：堆疊下面剛好是佇列，佇列先壞、先當掉。檢查只在換出去的時候做；示範程式用完堆疊之後先讓出一次 CPU，才看得到 `STACK OVERFLOW` |

## 2026-12-24 — Step 38：FreeRTOS 上的 NPU 推論

- `tests/test_npu_rtos.sh` 8 項全過（回歸新增 `npu-rtos`，Debug 約 25 秒）：NPU 的功能、架構、RTL 三種模型，100 張的每層檢查碼與預測都不變；RTL 與架構模型印的每一個字都相同，連每個工作的步數也是；NPU 的中斷沒開時，20 個 tick 後逾時、說出第 0 張第 0 層、以非 0 結束。
- NPU 總週期 245300，和沒有 RTOS 時相同。

| 100 張 | 總步數 | 說明 |
|---|---|---|
| 輪詢（Step 18） | 7896698 | |
| 中斷加 `wfi`（Step 35 的驅動） | 7934434 | 其中 241100 步停在 `wfi` |
| FreeRTOS，有背景工作 | 8465844 | 推論 8203442、印結果 112152、背景 35576、閒置 0（從開始排程算起，各含換手的一部分；開機清 `.bss` 等約 11 萬步不在內） |
| FreeRTOS，沒有背景工作 | 8461856 | 閒置 35218 |

- 一層的換手：START 之後 472 步才跑到別的工作（301 步時執行 `ecall`），NPU 做完之後 323 步推論才接著跑。七層的週期是 388、201、848、101、255、129、531：只有兩層超過 472，每張能給別人的是 376 + 59 = 435 步。
- 把逐層推論搬到 `tiny_cnn.c`（單獨編譯）之後，輪詢版的 `core_instret` 從 8248442 變成 7864432，中斷版從 8044342 變成 7660332：編譯器排出來的程式不同，算的東西一樣（檢查碼不變）。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| NPU 在算的時候讓出 CPU，整體會比較有效率 | 這顆 NPU 每層只算幾百個週期，比換手還短：FreeRTOS 版比輪詢多 7 %，背景 100 張只算完 3 輪 |
| `npu_demo.c` 只是搬家，純 CPU 版和 Spike 的比對不會受影響 | 編譯器改把 `minstret` 的原始讀值存進堆疊，而它和 Spike 差 5（開機碼的 5 條）：逐指令比就不同了。改成開始時把 `minstret` 清成 0 |

## 2026-12-24 — Step 39：SystemC 起步

- SystemC 2.3.4（apt）；`bitexact-tlm` 與 `bitexact_tlm_tests` 用 GCC、clang 各建一次，警告當錯誤、ASan／UBSan 下 9 個測試全過（回歸新增 `tlm-unit`；clang 的在 unit-clang 裡）。
- 延遲線：220 個週期（20 個固定、200 個亂數），兩種登記順序都等於規格；和 `rtl/skew_delay.sv` 逐週期相同。
- 突變：`sc_signal` 換成一般變數，兩種登記順序的輸出在 220 個週期裡有 200 個以上不同；其中一種碰巧全對。
- 計時器：t = 100 設 50 ns，剛好 150 通知；取消就不通知；一小時的延遲不多花時間。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 用一般變數時，先登記第一格的會錯 | 相反：這一版 SystemC 先跑後登記的，先登記第一格的碰巧對。標準沒有規定順序 |

## 2026-12-24 — Step 40：TLM 匯流排

- `tests/test_tlm_run.sh`（回歸新增 `tlm-run`，Debug 約 12 秒）：官方測試 67 支（20245 行紀錄）、C 程式 6 支（1169018 行），stdout、stderr、結束碼、逐指令紀錄都和 `bitexact run` 逐位元組相同；步數用完、檔案不存在、錯的參數也相同。
- 單元測試 5 個：轉送、四種回應狀態、封包的欄位沒有被改、延遲逐層累加、重疊的區間。
- 速度（bench-O2，4786 萬條，Release）：

| 平台 | MIPS | 每條 |
|---|---|---|
| `bitexact run` | 60–63 | 16 ns |
| TLM，不 `wait()`（暫時改的） | 32 | 31 ns |
| TLM，每步 `wait()` | 8.5 | 117 ns |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 慢是因為每筆存取都要組封包、查表 | 那只佔 15 ns；每一步換一次程序（`wait()`）要 86 ns |

## 2026-12-24 — Step 41：TLM 平台接上 NPU、CLINT 與 quantum

- `tests/test_tlm_fw.sh`（回歸新增 `tlm-fw`）：10 支韌體（輪詢、中斷、錯誤、`two_tasks`、FreeRTOS 佇列四種、FreeRTOS 推論兩種）每一步對時，stdout、stderr、結束碼、逐指令紀錄都和 `bitexact run` 相同；NPU 換成 RTL 的一支也相同。
- 單元測試 7 個：亂按暫存器 20 萬步（NPU）、10 萬步（CLINT），和每一步呼叫 `tick()` 的原版比，讀到的值、三條中斷線、DMA 寫出的內容都相同；核心跑在前面 500 步時，暫存器也都對；2 的 41 次方步之後的計時器也準時響。
- 速度與中斷延遲（`npu_rtos_bg.elf`，FreeRTOS 上 100 張推論，Release；`bitexact run` 是 50 MIPS）：

| 每幾步對時 | MIPS | 總步數 | 背景工作的步數 | 中斷延遲：平均／最多 |
|---|---|---|---|---|
| 1 | 6.6 | 8465844 | 35576 | 9.7／394 |
| 10 | 20.2 | 8464332 | 36650 | 11.3／178 |
| 100 | 26.5 | 8473723 | 77798 | 69.8／385 |
| 1000 | 27.4 | 8619997 | 340677 | 625.3／951 |

延遲從中斷線拉起算到進 trap（拉起一次算一次），包含韌體自己關著中斷的時間。

- `two_tasks.elf`：切換次數 12691 → 11134 → 8708 → 1095；受保護的計數器都是 4000。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| quantum 變大，所有用中斷的韌體總步數都會變 | 沒有 RTOS 的中斷版、FreeRTOS 佇列完全不變：它們等的時候停在 `wfi`，停下來一定先對時。只有核心正忙著的時候中斷才會晚 |
| Q = 1000 比 Q = 100 快很多 | 只多 4 %：換人的成本已經攤平了，剩下的是每一筆存取都要組封包、查位址 |

## 2026-12-24 — Step 42：核心與 DMA 搶匯流排（AT）

- 單元測試 10 個：`docs/bus-spec.md` 第 4 節手算的兩條時間軸逐筆相同；只有一個 master 時不等；寬度；飢餓（固定優先權等 1000 個週期，輪流最多 1 個）；內容與錯誤照樣正確；NPU 一筆一筆搬，沒有人搶時和規格的公式同一步做完，亂按暫存器 20 萬步（含搬到一半重設）也和原版相同。
- `tests/test_tlm_at.sh` 10 項（回歸新增 `tlm-at`）：中斷版、`two_tasks` 沒有人搶，和 `bitexact run` 逐指令相同；輪詢版、FreeRTOS 版在兩種仲裁、三種寬度下檢查碼都相同，`CYCLES` 都等於公式加上 DMA 等的週期。

100 張圖等的週期（核心／DMA）：

| 韌體 | 仲裁 | 寬 4 | 寬 8 | 寬 16 |
|---|---|---|---|---|
| 輪詢 | 固定 | 91200／5100 | 45400／2100 | 21700／900 |
| 輪詢 | 輪流 | 91600／4900 | 46000／1800 | 22300／600 |
| FreeRTOS＋背景 | 固定 | 89592／12832 | 45591／9550 | 21983／2898 |
| FreeRTOS＋背景 | 輪流 | 97143／4900 | 49031／1800 | 23438／600 |
| 中斷＋`wfi` | 都一樣 | 0／0 | 0／0 | 0／0 |

小 CNN 的瓶頸（一張圖的 NPU 週期，沒有人搶）：

| 寬度 | 計算 | 搬運 | 固定的等待 | 合計 |
|---|---|---|---|---|
| 4 | 1562 | 1048 | 364 | 2974 |
| 8 | 1562 | 527 | 364 | 2453 |
| 16 | 1562 | 266 | 364 | 2192 |

寬 8 時計算佔 64 %，瓶頸在計算；加寬到 16 只快 11 %。整支韌體則是核心算檢查碼佔了大部分：NPU 只用了全部時間的 3 %。

- 突變（改壞之後測試指出的）：有人在等時漏記新的要求 → 時間軸少了 D2；輪流忘了記上一個是誰 → 變成固定優先權，兩個測試；要求一到就決定 → 同一個週期的兩筆看誰先執行，兩個測試；漏算計算的週期 → NPU 的兩個測試。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 搶匯流排，總時間一定變長 | FreeRTOS 版的總週期 8429423，比沒有人搶的 8465844 還少：中斷的時機變了，工作切換與背景做的事也變了。做的事固定的輪詢版才一定不會變短（7896698 → 7897998） |
| 封包重複用同一個就好 | NPU 被重設又馬上啟動時，上一筆突發還在排隊，封包被讀層紀錄的那一筆蓋掉（自審抓到）；突發改用自己的封包 |
| 核心優先，等的應該是 DMA | 輪詢版的核心等 45400、DMA 只等 2100：匯流排不能插隊，核心撞上的是已經開始的 16 個週期 |

## 2026-12-30 — Step 43：從原始碼建 QEMU，第一個自己的裝置

- `scripts/build_qemu.sh` 從零建好 QEMU 11.2.0：2 分 1 秒（4 核心，同時還在建 Verilator，含下載；只開 TCG 與 libfdt 時）。加上 HMP 之後，和模擬器的建置同時跑是 2 分 55 秒。留著中間檔、只改自己的裝置：7 秒。裝好的兩個執行檔與兩份 OpenSBI 共 30 MB，中間檔 341 MB。
- `tests/test_qemu_devices.py` 9 項：先對沒有這個裝置的 QEMU 跑，9 項全紅；再對自己建的跑，全過，0.2 秒。
- `tests/test_build_qemu.sh` 22 項：用假的 QEMU repo 跑完整個流程，2 秒；沒裝 glib、libfdt 的機器也跑得起來。
- 回歸：`--group core` 的項目清單和之前逐字相同（完整版 58 項，`--quick` 也比過）；`--group qemu` 3 項，`PATH` 裡沒有 Spike 與 Verilator 也跑得起來。

突變（每次都重建 QEMU 再測）：

| 改壞的地方 | 測試指出的 |
|---|---|
| 拿掉 `.valid` 的寬度限制 | 用 1 個位元組寫 0x1 到 0x80001000：不該結束，卻結束了 |
| 第幾項忘了右移 | 應該是 test 5，印成 test 11 |
| 高的那一半也會觸發 | 三項：寫 0x80001004 就結束 |
| 重設不清暫存器 | 重設後還讀到 0x22222222 |
| 位址檢查改成「加完再比」 | 0xfffffffffffffff8 沒有被擋下 |
| 優先權改成 −1 | 四項：被 RAM 蓋住，永遠不結束 |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 測裝置只要 RAM 和裝置，不用核心 | qtest 的讀寫從第一個核心的位址表看出去；沒有核心，QEMU 一讀就 segmentation fault |
| 照規劃時的寫法就好 | 11.2 的介面又變了：加屬性的函式多一個型別參數，重設的舊寫法被標成過時 |
| 等到 `system_reset` 的回答，再等 `RESET` 事件 | 事件可能先到，被當成雜訊丟掉，測試就永遠等下去。改成一起等，再加 60 秒的時限 |
| 留著中間檔，改了腳本也會照新的來 | 設定的選項只在第一次用；現在把選項記下來，不同就重新設定 |
| 建置腳本的測試用假的 QEMU，哪裡都能跑 | 腳本自己會先檢查 glib 與 libfdt，原本的 CI job 沒有裝，每晚的完整版會紅，PR 上看不出來（自審抓到）。測試改用假的檢查工具 |
| 沒裝套件時回歸會說「量不到」（結束碼 2） | 工具都在、只缺標頭檔時，三項都記成 FAIL（自審抓到）。加上 `build_qemu.sh --check`，要建之前先問 |
| `echo … \| cc -` 檢查標頭檔很單純 | 測試裡的假 `cc` 不讀輸入就結束，`echo` 偶爾寫到已經關掉的管線，加上 `pipefail` 整行算失敗：機器忙的時候紅過一次。改用 here-string |
| 這台雲端機跑得過 SystemC 的測試 | 這台機器會在每個程式前面先載入一個系統的函式庫，ASan 拒絕啟動；只在這台設 `ASAN_OPTIONS=verify_asan_link_order=0`，repo 不用改 |

## 2026-12-30 — Step 44：QEMU 裡和模擬器一樣的板子

- `tests/test_qemu_board.sh` 12 項（最後兩項是自審補的）：先對 Step 43 的板子跑，只有「程式不在 RAM 裡」碰巧通過；寫完之後全過，約 3 秒。官方測試 67 支有 66 支和模擬器相同（含 `ma_data`：兩邊都回報例外），不同的只有 `instret_overflow`。
- 原本的 ELF 先通過全部測試、提交，再改 `fw/link.ld`（`.data` 移到下一頁）。4 核心雲端機，各跑一次：

| 程式 | 原本 | `.data` 在下一頁 | `bitexact run` |
|---|---|---|---|
| bench-O2（4786 萬條指令） | 2.45 秒 | 0.036 秒 | 0.90 秒 |
| two_tasks | 18.6 秒 | 0.058 秒 | — |
| rtos_queue_ok | 0.071 秒 | 0.062 秒 | — |

- 故意不加保護的計數器（`two_tasks` 的 `unsafe`）：模擬器 2784，QEMU 4000。把次數從 2000 改成 2000 萬、換了 578 到 757 次工作，QEMU 還是 4000 萬，一個不漏。

突變（每次重建 QEMU 再測）：

| 改壞的地方 | 測試指出的 |
|---|---|
| CLINT 差 8 個位元組 | two_tasks 第 98 項失敗；FreeRTOS 逾時 |
| CLINT 差 4 個位元組 | QEMU 的 assertion：位址沒有對齊 |
| 核心沒開 `m` | rv32um 與用到乘除法的韌體 |
| 核心沒開 `pmp` | rv32mi-p-pmpaddr |
| 核心沒登記重設 | 重設兩次只印出 A，應該是 AAA |
| UART 差 0x100 | 沒有輸出，逾時 |
| 不檢查程式在不在 RAM | 應該拒絕，卻空轉到逾時 |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| `ma_data` 在 QEMU 上會和模擬器不同 | `rv32i` 這種核心沒開對應的選項時，非對齊的讀寫一樣回報例外 |
| 開機要照 QEMU 其他板子，先跑一段 ROM | 不用：把核心的 `resetvec` 設成入口就好，暫存器也和模擬器一樣從 0 開始 |
| qtest 和真的跑程式用同一套核心選項 | qtest 不跑指令，沒有 `m`、`pmp` 這些選項，硬設就開不了機（Step 43 的 9 項紅了 8 項） |
| 測試都過，使用者照著打也會過 | 測試把 stdin 接到 `/dev/null`；在終端機裡打同一行，QEMU 被放到背景、一設定終端機就停住，60 秒後說韌體沒有結束（自審抓到）。`timeout` 加 `--foreground`，測試用假的終端機跑一次 |
| `load_elf` 會擋下不是 32 位元的 ELF | 不會：RV32 與 RV64 的機器代號相同，64 位元的程式會載入、還可能剛好「通過」（自審抓到）。先讀檔頭再決定 |
| 改連結腳本大約快 30 倍（規劃時 3.3 秒對 0.11 秒） | 68 倍；`two_tasks` 是 300 倍，它一直在換工作、讀寫資料 |
| 沒保護的計數器在 QEMU 上也會漏加 | 不會：中斷只在一段翻譯好的程式之間處理。這種錯要靠模擬器找 |

## 2026-12-30 — Step 45：NPU 的外殼與 C 介面

- `test/test_npu_c_api.cpp` 5 項：20 萬次隨機操作（讀寫、錯的寬度、啟動、重設、走到做完），C 介面和 `NpuDevice` 每一次的回傳值、讀到的值、中斷線、剩幾個週期都相同，最後 64 KiB 的 RAM 逐位元組相同。Debug＋sanitizer 1.6 秒。
- `tests/test_qemu_npu_regs.py` 3 項，0.4 秒：2 萬次隨機讀寫，QEMU 裡的 NPU 和 C 介面逐次相同（中斷線拉起過 500 次以上）。
- `npu_access_width.S` 15 項，模擬器與 QEMU 都通過。
- `libbitexact_npu.so` 只露出 `bx_npu_get_api` 一個名字。

突變：

| 改壞的地方 | 測試指出的 |
|---|---|
| 寫入後不更新中斷線 | 第 178 次之後的中斷線：0，應該是 1 |
| 重設後不更新中斷線 | 第 1344 次之後的中斷線：1，應該是 0 |
| 重設時不重設模型 | 第 233 次讀 IN_W；CTRL 的重置值 |
| 寬度限制放寬 | qtest 全過；組語第 4 項失敗 |
| 存取錯誤不傳給核心 | qtest 全過；組語第 4 項失敗 |
| 中斷線接到別的腳 | qtest 全過；組語第 15 項失敗 |
| NPU 的位址差 0x1000 | ID 讀到 0 |
| 不檢查版本 | 假的舊版函式庫沒有被擋下 |
| C 介面不接例外 | 測試程式被中止 |
| DMA 失敗不回報 | ERR_CODE 不是 ERR_ADDR；存取寬度 |
| DMA 的寫變成讀 | 隨機操作後 RAM 的內容不同 |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 沒有 DMA 與時間，就測不到中斷線 | 忙的時候再寫一次 START 會馬上出錯（規格 7.1），不用等時間就能拉線 |
| `-fvisibility=hidden` 之後 `extern "C"` 的函式還是看得到 | 一起被藏起來了，連結時找不到；要標 `visibility("default")` |
| QEMU 的命令列選項和子物件的名字互不相干 | 同一個物件裡共用一組名字，都叫 `npu` 就開不了機；選項改叫 `npu-lib` |
| QMP 的 RESET 事件到了，中斷線的變化也讀得到了 | 兩條不同的管線：要再送一個 qtest 命令，前面的變化才會讀進來 |

## 2026-12-30 — Step 46：DMA、時間與中斷

- `tests/test_qemu_npu_fw.sh` 12 項，2 秒：輪詢、中斷、FreeRTOS 兩支，100 張的每層檢查碼與預測和 `npu_fw_reference.py --numpy` 逐行相同，答對 96 張；NPU 245300 個週期、中斷版 700 次中斷，和模擬器相同；錯誤與逾時兩支的輸出、結束碼也相同。
- `tests/test_qemu_npu_random.py` 6 項，1.2 秒：1000 個隨機層（avg_pool 144、conv2d 253、depthwise 120、全連接 171、max_pool 134、relu 178，其中 20 層溢位），輸出和 NumPy 逐位元相同，CYCLES 和架構模型相同；做完前 1 奈秒還是 BUSY、輸出區與前後的保護區都沒動過。
- `tests/test_qemu_npu_regs.py` 的隨機讀寫現在也撥時鐘。
- NumPy 算 1000 層的答案 0.2 秒；C++ 產生題目 0.1 秒，檔案 1.9 MB。

核心的指令數（`-icount shift=0,sleep=off`、`ns-per-cycle=1`，兩次跑的輸出逐位元組相同）：

| 韌體 | 模擬器 | QEMU | 差 |
|---|---|---|---|
| 中斷版 | 7660332 | 7660333 | 1 |
| 輪詢版 | 7864432 | 7864733 | 301 |

- 1 條：`csrw minstret, zero` 之後馬上讀，模擬器是 0、QEMU 是 1（QEMU 把這條 `csrw` 自己也算進去）。用一支只有這兩條的程式確認過。
- 300 條：QEMU 的定時器在第 T 條指令做完之後才響；剛好在第 T 條讀 `STATUS` 時，模擬器看到 DONE、QEMU 還是 BUSY，多輪詢一圈（3 條）。把定時器暫時提早 1 奈秒，301 變成 1。

速度（Release，同一台機器、同一個 ELF，7 次的中位數，秒，含開機）：

| 韌體 | 模擬器 | TLM 平台 | QEMU | QEMU `-icount` |
|---|---|---|---|---|
| `npu_demo_irq` | 0.143 | 1.129 | 0.090 | 0.113 |
| `npu_demo_poll` | 0.149 | 1.051 | 0.088 | 0.100 |
| `npu_rtos_bg` | 0.166 | 1.323 | 0.095 | 0.096 |
| `bench-O2`（4786 萬條） | 0.770 | 6.357 | 0.036 | 0.073 |

- QEMU 的 0.09 秒：開機約 0.014，NPU 的模型約 0.07（其中 DMA 54 萬次，一次一個位元組，約 0.03；量測本身也算在裡面）。

突變：

| 改壞的地方 | 隨機層 | 六支韌體 | 暫存器的隨機讀寫 |
|---|---|---|---|
| 輸出沒有寫進 RAM | 抓到 | 抓到 | 全過 |
| DMA 的位址差 1 | 抓到 | 抓到 | 全過 |
| 做完時不更新中斷線 | 抓到 | 抓到 | 抓到 |
| 早 1 個週期做完 | 抓到 | 全過 | 抓到 |
| 重設時不取消定時器 | 只有「重設後馬上再做」抓到 | 全過 | 全過 |
| 忙的時候重排定時器 | 抓到 | 全過 | 抓到 |
| 週期長度的屬性沒有作用 | 抓到 | `-icount` 那一項抓到 | 全過 |
| DMA 失敗不回報 | 抓到（蓋到 tohost 的兩種） | 全過 | 全過 |
| 模型的捨入改錯（`rounding_divide_by_pot` 的門檻） | 抓到 | 和 NumPy 比抓到（第 2 層起）；和模擬器比全過 | 全過 |
| 沒有說「狀態存不下來」 | 全過 | 全過 | 抓到（`migrate` 沒有被拒絕） |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 重設時忘了取消定時器，會有遲到的中斷 | 不會：模型手上沒有工作，時間到了什麼都不做。要重設後馬上再做一層，舊的定時器才會讓它提早做完 |
| 推論時 QEMU 會比模擬器快很多 | 只快 1.6 倍：時間大半花在同一份 C++ 的 NPU 模型上。只有核心在忙時才快 21 倍 |
| 層紀錄裡的輸出 scale，NPU 不看，填 0 就好 | 格式規定要是正數，模型回報 ERR_SHAPE |
| 「連寫兩次 START」一定是忙的時候又寫，會馬上出錯（Step 45 的組語） | 有了時間之後不一定：電腦忙的時候，兩條指令之間可能超過 40 奈秒，第一次已經做完了。本機 60 次裡紅 2 次，CI 上也紅了。改成啟動一次、等中斷線拉起來；滿載時 150 次全過 |
| 韌體都過了，外殼就差不多對了 | 上面九種錯裡有四種，韌體全部放過 |

## 2026-12-30 — Step 47：在 QEMU 裡開一個最小的 Linux

- 核心 6.18.71，tinyconfig 加 17 項；4 核心從下載到裝好 1 分 32 秒（原始碼從本機的副本抓），映像 2,303,488 位元組。同樣的原始碼建兩次，映像相同（人、機器、時間都固定）。
- `scripts/run_linux.sh` 從編 init、打包、開機到關機 0.51–0.53 秒。
- `tests/test_linux_boot.sh` 27 項約 20 秒，其中大半在等故意卡住的那幾項逾時；`tests/test_build_linux.sh` 17 項不到 1 秒。

一次拿掉一項設定，重建、開機（QEMU 的結束碼每一次都是 0）：

| 拿掉的 | 看到的 |
|---|---|
| `SERIAL_8250_CONSOLE` | 只有 OpenSBI 的字；其實跑完了，因為 QEMU 自己正常關機 |
| `SERIAL_OF_PLATFORM` | 同上 |
| `BLK_DEV_INITRD` | panic：No working init found |
| `BINFMT_ELF` | panic：No working init found（檔案在，但不認得） |
| `FPU` | init 收到訊號 4（不合法的指令），panic：Attempted to kill init |
| `DEVTMPFS` | init：cannot mount devtmpfs on /dev: No such device |
| `PRINTK` | 核心不說話，init 照樣跑完 |
| `KALLSYMS`、`BUG` | 照樣跑完；只有出錯時的訊息變少 |

突變：

| 改壞的地方 | 測試指出的 |
|---|---|
| init 不理會程式的結束碼 | 程式回傳 7、被訊號殺掉都變成通過 |
| init 沒有關機就 return | 核心 panic |
| init 少掛 /proc | 程式找不到 /proc/self/maps |
| result 前面少一個換行 | 和程式的最後一行黏在一起 |
| 訊號沒有加 128 | 說成結束碼 11 |
| 拿掉 `-no-reboot` | panic 之後一直重開 |
| 拿掉逾時 | 卡住的那一項被測試外層的 60 秒殺掉 |
| initramfs 的檔名長度少 1 | 核心解不開 |
| 不檢查被拿掉的設定 | 少了一項照樣建完 |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 看到 `init: result 0` 就是成功 | init 沒有關機就結束時，核心接著 panic，QEMU 的結束碼還是 0。改成有 panic 就不算過 |
| initramfs 裡要自己放 `/dev/console` | 核心自帶一份最小的 initramfs，裡面就有。把裝置號碼改錯，測試照樣全過，才發現那一段是多的，拿掉了 |
| 關機要開 `POWER_RESET_SYSCON` 等四項（規劃時的原型） | 不用：核心經 SBI 請 OpenSBI 關機 |
| 核心的版本會是 6.18.71 | 是 `6.18.71+`：只抓一個 commit 時沒有 tag，建置腳本要把 `LOCALVERSION` 設成空的 |
| 核心命令列「--」後面的字就是 init 的全部參數 | 前面核心不認得的字也會放進 argv，而且排在前面。改成找 `--run` 才算數 |
| init 掛載失敗回傳 -1 就好 | 變成 255，被說成「訊號 127」。改成 127，而且 193 以上不當成訊號 |

## 2026-12-31 — Step 48：第一個核心模組，讓驅動找到 NPU

- 核心映像 2,665,472 位元組（多了載入模組的功能，Step 47 是 2,303,488）；會抓錯的那一份 8,986,112。4 核心各建約 1 分 10 秒（原始碼從本機的副本抓）。編模組要的東西（標頭、設定、工具）65 MB。
- 開機、載入驅動、關機：平常的核心約 0.55 秒，會抓錯的約 4.2 秒，再開 kmemleak 約 8 秒。
- `tests/test_linux_probe.sh` 31 項約 1 分鐘；`tests/test_qemu_npu_regs.py` 的 2 萬次隨機讀寫現在兩塊板子各跑一遍，7 項約 2 秒。
- 模組的程式與資料 1.8 KB。

突變：

| 改壞的地方 | 抓到的 |
|---|---|
| 不檢查 ID | probe 測試：假的 ID 照樣接手 |
| `compatible` 改一個字 | 模組載入成功，但沒有接手 |
| 直接用指標讀暫存器 | **執行的測試全過**；sparse 指出 `__iomem` 用錯 |
| probe 裡多寫一個位元組（kmalloc 13，寫第 14 個） | KASAN，行號正確；平常的核心什麼都沒說 |
| 配了記憶體沒有還 | kmemleak |
| `run_linux.sh` 不看核心的抱怨 | 多寫一個位元組的那一項變成通過 |
| `debug.config` 少了 KASAN | 建置腳本的測試 |
| NPU 的 RAM 大小沒有截在 4 GiB | qtest：讀回來的大小不對 |
| 裝置沒有接上板子 | qtest |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 在 `devm_kzalloc` 配的結構後面多寫一個位元組，KASAN 會抓到 | 沒有。devres 先把大小湊滿配置器的一整格才去配，尾端的空位也算能用。改用 `kmalloc` 就抓得到 |
| 直接用指標讀暫存器，在 QEMU 裡會壞 | 答案全對：QEMU 不模擬讀寫的對調與合併。只有靜態檢查看得出來 |
| kmemleak 可以一直開著 | 開機多 4 秒。改成平常關著，要用時加核心參數 `kmemleak=on` |
| 核心打包「編模組要的東西」的腳本可以直接用 | 交叉編譯時，它把工具也編成 riscv64 的（給目標機器用），這台機器跑不動。告訴它兩個編譯器相同就會留下原本的 |
| 平常的模組載進會抓錯的核心，會當掉 | 核心發現結構的大小不同，拒絕載入（Exec format error） |
| 核心印出來的呼叫順序可以直接相信 | RISC-V 沒開 `FRAME_POINTER` 時是從堆疊裡猜的，夾著不相干的函式。除錯的那一份加開 |

## 2026-12-31 — Step 49：驅動的記憶體與中斷，在核心裡跑完一層

- `selftest=1000`：小 CNN 的七層輪流跑，輸出、形狀、週期全部和 NumPy 與規格的公式相同，中斷剛好 1000 次。平常的核心與會抓錯的核心都是。
- `tests/test_linux_selftest.sh` 29 項約 30 秒。
- 規格允許的最慢一層（2^28 次比較，一個通道的最大池化）：268,380,217 週期，QEMU 裡 2.7 秒，另外模型真的去算約 0.7 秒。驅動的時限因此定為 10 秒。
- 4 GiB 的板子（RAM 在 `0x8000_0000`–`0x1_7fff_ffff`）：緩衝區在 `0x8080_0000`，NPU 搆得到。

突變：

| 改壞的地方 | 看到的 |
|---|---|
| 處理函式不清 STATUS | 每一層都讀到上一層的結果，7 層只對 1 層；中斷 49 次 |
| 遮罩寫成 64 位元 | 4 GiB 的板子上緩衝區在 `0x1_0060_0000`，NPU 回報錯誤碼 5（位址不對） |
| 拿掉設定遮罩的那一行 | 沒有差別 |
| 啟動前不 `reinit_completion` | 沒有抓到 |
| 在處理函式裡睡覺 | 除錯的核心：`scheduling while atomic`；平常的核心答案全對 |
| 緩衝區用不會自動還的配法 | DMA 除錯的清單上還有它 |
| 標準答案改一個位元組 | 說出第 6 層、第 9 個位元組、兩個值 |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 處理函式忘了清中斷，系統會卡死在中斷裡 | 沒有卡死：兩次中斷之間還是會往前走一點。壞的是結果，每一層都提早醒來 |
| 不設 DMA 遮罩，會配到搆不到的記憶體 | 平台裝置的預設就是 32 位元。還是照樣寫，不靠別人的預設 |
| 緩衝區忘了還，DMA 除錯會在卸載時警告 | 只有 PCI 等匯流排登記了那個檢查，平台裝置沒有。改成測試自己去讀 `/sys/kernel/debug/dma-api/dump`；kmemleak 也看不到（它不管整頁配的記憶體） |
| 時限只要比 NPU 的時間長就好 | 還要加上模型真的去算的時間：那段時間 CPU 停在寫 START 的那一行，時鐘照走，醒來時核心的時間往前跳一大步 |
| 設定改了、核心重建之後，`make` 會重編模組 | 不會，它只看檔案的時間：照舊設定編的 `.ko` 載入成功，`request_firmware` 卻一直回傳 -22。`build_driver.sh` 改成核心的版本不同就從頭編 |

## 2026-12-31 — Step 50：NPU 的 DMA 視窗（規格 1.4）

- 沒有視窗時，把第 0 層的輸出（512 個位元組）放在緩衝區的尾端，讓一半落在外面：NPU 回報成功，外面 256 個位元組被寫過（253 個看得出來，另外 3 個答案剛好等於原本填的 0xa5）。
- 有視窗之後：貼齊尾端成功；超出任何一端一個位元組，啟動後 4 個週期回報錯誤碼 5，記憶體不變，視窗外面連讀都沒有讀。功能、週期、RTL 模型與 QEMU 都是同一份檢查。
- 規格改動：多兩個暫存器（0x050、0x054），`VERSION` 從 1.2 變成 1.4。現有的韌體、模型檔、所有答案與週期數都沒有變。
- `NpuDmaWindow.*` 5 個測試，架構模型與 RTL 各跑一次。先在舊的檢查上跑：3 個紅；其餘兩個守的是原本就對的行為。`tests/test_linux_selftest.sh` 35 項約 35 秒。

突變：

| 改壞的地方 | 抓到的 |
|---|---|
| 不看 `DMA_BASE` | 貼齊邊界的測試 |
| 結尾少一個位元組、只看起點不看長度 | 貼齊邊界、只有標頭在裡面 |
| 不檢查標頭、整筆紀錄、輸出（各拿掉一個） | 貼齊邊界的測試：三樣東西輪流排在最外側 |
| 忙的時候可以改視窗 | `FrozenWhileBusyAndOpenAfterReset` |
| 不檢查是不是 RAM | 一開始**沒有抓到**，補了測試（見下表） |
| 驅動不設 `DMA_LIMIT`、設成多一個位元組、不設 `DMA_BASE` | 自我測試；後兩個一開始**沒有抓到** |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 「不在 RAM 裡」早就有測試 | 測試用的匯流排上只有 RAM，別的位址本來就讀不到，讀不到也是錯誤碼 5。拿掉 RAM 的檢查，303 個測試照樣全過。補上一個「讀得到、但不是 RAM」的裝置 |
| 自我測試試「一半在外面」就夠了 | 少設開頭、結尾多算一個位元組都看不出來。改成四個位置 |
| 亂寫暫存器的測試（C 介面、QEMU 的裝置）不受影響 | 照樣全過，但是真的算完的層只剩一半：亂寫的視窗幾乎都把 RAM 擋在外面，之後的啟動都在第 4 個週期被拒絕。改成大多時候打開，並且只數真的算完的（292 → 589 層，門檻 400） |
| 規劃時量到 495 個位元組寫到外面 | 輸出是 512 個，所以那次在裡面的是 17 個；現在放一半，任何大小的輸出都適用 |

## 2026-12-31 — Step 51：給一般程式用的介面 /dev/bitexact-npu

- 一般程式送出小 CNN 的七層（六種都有），輸出、形狀、週期和 NumPy、規格的公式相同；兩支程式同時各送 1000 層也相同。
- `linux/tests/uapi_test.cpp` 55 項加上 NPU 不回應時的 3 項，兩份核心都跑；沒有 NPU 的板子 1 項。`tests/test_linux_uapi.sh` 約 80 秒。
- 隨機參數 10 萬組：54,384 組送進 NPU，44,781 組真的算完，其餘被驅動用 `EINVAL` 擋下；沒有出現文件以外的結果，除錯核心沒有警告。
- 一直開檔：128 MiB 的板子開到第 428 次回傳 `ENOMEM`（除錯核心、256 MiB：第 526 次），全部關掉之後照常能用。
- 核心映像 2,699,264 位元組（多了 `FUTEX`、`MULTIUSER`），除錯的那一份 9,126,400。

突變：22 種，抓到 20 種。

| 改壞的地方 | 看到的 |
|---|---|
| 參數與對應的檢查拿掉一項，或上限差一個（11 種） | 測試指出是哪一個欄位 |
| 參數只複製前一半 | 保留欄位不是 0 時沒有被拒絕 |
| 結果寫不回去時照樣說成功 | `EFAULT` 那一項 |
| 拿掉鎖 | 兩支程式同時用，答案錯 |
| 忘了放開鎖 | 除錯核心：`lock held when returning to user space` |
| 排隊時不理訊號 | `EINTR` 那一項 |
| 關檔時不還緩衝區 | DMA 除錯的清單 |
| 沒寫 `.owner` | 開著檔案就能卸載，接著核心當掉 |
| 可以從 `/sys` 拿掉驅動 | 專門檢查的那一項 |
| 忽略 `flags` | `flags` 是 1 那一項 |
| 對應時告訴核心兩倍的大小 | 沒有差別：前面已經檢查過程式要的長度 |
| 記憶體不夠時讓核心印訊息 | 沒有差別：只影響紀錄有多吵 |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 靜態連結的 C++ 程式在最小的核心上也能跑 | 一開始就被中止：`The futex facility returned an unexpected error code`。C 的程式都沒事，所以前面幾步看不出來。打開 `CONFIG_FUTEX` |
| 裝置檔的權限是 0600，別人就打不開 | `tinyconfig` 沒有 `MULTIUSER`，`setuid` 不存在，每一支程式都是 root。測試真的換成別的使用者去開，才發現 |
| 用 `setitimer` 讓程式過一會兒收到訊號 | 最小的核心也沒有它（`POSIX_TIMERS`）。改成另外開一支來送 |
| `MAP_PRIVATE` 會直接失敗 | 核心放行，寫下去才複製一份；NPU 看到的全是 0，回答「種類不認得」。真的拿掉檢查試過 |

## 2026-12-31 — Step 52：一般程式跑完小 CNN

- `bxnpu_run` 跑完 300 張：每層的檢查碼、預測和 `npu_fw_reference.py --numpy --count 300` 逐行相同，答對 287 張，NPU 735,900 個週期（100 張 245,300 的 3 倍）。`--check` 時 2100 層和功能模型（同一份 `src/npu/`，編成 riscv64）逐位元相同。
- 開機、載入驅動、跑 300 張、關機合計約 1.2 秒；加上 `--check` 約 2.2 秒；除錯核心全部開著（KASAN、lockdep、kmemleak）也沒有警告、沒有漏掉記憶體。
- `tests/test_linux_cnn.sh` 23 項約 45 秒。
- 一次呼叫的時間（QEMU，中位數；只能比相對的大小）：什麼都不做的系統呼叫 1.6 微秒、`INFO` 2.0、`RUN` 被驅動拒絕 2.1、被 NPU 在第 4 個週期拒絕約 48–63。NPU 平均一層 3.5 微秒（350 個週期）：大部分的時間花在睡著、中斷、叫醒。

突變：第 2 層的 zero point 差 1（說出第 0 張、第 2 層、[0, 0, 1]，-37 對 -36）、輸入輸出沒有輪流（第 0 張、第 1 層）、層紀錄沒有放到對齊的位置（NPU 錯誤碼 5），都抓到。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 不處理對齊就會錯 | 小 CNN 的七筆層紀錄剛好都是 4 的倍數，拿掉處理照樣全對。另外做一個只有 9 個權重的模型才測得到 |
| 一層的時間主要是 NPU 在算 | 來回一次的成本約是 NPU 計算時間的 15 倍 |

## 2026-12-31 — Step 53：很多程式同時用，以及出事的時候

- 四顆 CPU、8 支程式各 700 層：5600 層全部正確。等的時候別人做完幾層：5584 層剛好是 7（其他 7 支各一層）。改之前用 mutex：2856 層是 0（插隊），2137 層在 14 以上，最多 30；兩種的平均都是 7 左右。
- 隨機的時刻殺掉 1000 支（四顆 CPU），旁邊兩支同時做了約 13,000 層，沒有一層錯；還回去的緩衝區沒有人再寫；除錯核心沒有警告、沒有漏掉記憶體。種子 1、7、26123142 都過。
- NPU 卡住一次：4 支程式 800 層裡只有 1 層逾時。卡住時殺掉送出的那一支：5 毫秒結束（改之前 9.9 秒）。
- 1000 個隨機層（含溢位的）4 支程式同時各做一遍，4000 層和 NumPy 相同。
- 打開 `SMP`：核心映像 2,926,592 位元組（多 227 KB）；除錯的那一份 9,934,336（另外多了 `DEBUG_LIST`）。
- `tests/test_linux_stress.sh` 13 項約 90 秒；`regress --group linux` 10 項約 7 分鐘。

突變（四顆 CPU）：

| 改壞的地方 | 看到的 |
|---|---|
| 被殺掉時不重設 NPU | 158–173 層算錯；還回去的緩衝區有 1 次被寫 |
| 啟動前不 `reinit_completion`（Step 49 沒抓到的那一個） | 四顆 CPU：49 層算錯。一顆 CPU：照樣全對 |
| 不等別的 CPU 的中斷處理（`synchronize_irq`） | 殺 1000 支沒有抓到；處理函式放慢 300 微秒，殺 600 支有 14–21 層算錯（放慢 100 微秒太少，0–2 層）。放慢但是有等：全對 |
| 排隊的人走掉時不叫下一個 | 殺 600 支沒有抓到；離開前放慢 50 微秒，整個停住。放慢但是有叫：全對 |
| 改隊伍時不上鎖 | 平常沒有抓到；空隙拉長 2 微秒，除錯核心的 `DEBUG_LIST` 警告、3 層算錯 |
| 後到的先做（`list_add`） | 答案全對；合計多等 17,060 層（原本 0） |
| 用不能打斷的等法 | 卡住時殺掉要 9.9 秒 |
| 只在最前面的人離開時才叫醒 → 一律叫醒 | 沒有差別，而且程式更短：留下後者 |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| mutex 有排隊，所以大致公平 | 一半的層一排就輪到，另一半等兩倍久。平均相同，只看平均看不出來 |
| 記錄「最久等了幾層」就能測公平 | 不穩定：計數和送出之間可能剛好被換下去。改成加總「多等了幾層」，兩種差了四個數量級 |
| 殺 1000 次就會碰到所有的競爭 | 有三種沒碰到，空隙只有幾十奈秒。要在那個位置加延遲，才證明得了保護有用 |
| 「在中斷裡睡覺」的測試時間應該很固定（Step 49 起偶爾慢一分鐘） | 故意寫錯的核心說完 BUG 之後，十次有四次整個停住，要等到逾時。那一項的時限改成 25 秒 |

## 2026-12-31 — Step 54：DMA 視窗的檢查做進 RTL

- 只有電路、沒有 C++ 外殼：小 CNN 7 層 × 4 種排法 × 兩端各少 1 個位元組，56 次全部在 4 個週期內擋下，`mem_req` 一次都沒有舉起來；剛好貼齊的 28 次，答案與週期都和沒有視窗時相同。1000 個隨機層各先切掉一截試一次，全部擋下。
- 視窗全開或剛好貼齊：小 CNN 一張 2453 個週期、4190 個位元組；1000 個隨機層 1506779 個週期，和 Step 29 相同。
- 電路：一個 33 位元的加法、兩個比較、一個四選一、一個正反器，加上啟動時記下位址、長度與視窗的 225 個正反器。
- RTL 的覆蓋率：行 155／155、翻轉 21358／21358、情況 192／192（不會發生的 747 個，理由 25 條沒有變）。下限跟著調高。
- `dma_window` 和 64 位元的 C++ 比 20 萬組隨機值，加上位址空間的兩端。

突變（RTL 的單元測試；「裝置」是第 50 章的測試裡面換成 RTL）：

| 改壞的地方 | 誰抓到 |
|---|---|
| 檢查一律說「可以」 | 貼齊邊界等 7 個測試、斷言 `byte_in_window` |
| 起點、終點各不算在內 | 貼齊邊界的測試、裝置 |
| 尾巴只算 32 位元 | Verilator 先警告；躲過警告的寫法由「位址空間的兩端」抓到；斷言 `byte_in_window` 沒有叫，後來另外加了 `never_wraps` |
| 層紀錄、輸出那一段漏查 | 輪流排在最外側的測試、斷言、裝置 |
| 只查要搬的輸入，或只查整個輸入 | 專門的那一個測試 |
| 前面查到的沒有記住、查完沒有清掉、只查三段就決定 | 貼齊邊界的測試、「擋下之後下一層照常」 |
| 說擋下了，卻照做 | 三條斷言、貼齊邊界的測試 |
| 上一層的溢位算到被擋的這一層 | 「擋下之後」的測試 |
| 檢查時、或搬的時候，用沒有記下來的接腳 | 「啟動之後才換掉接腳」的測試、斷言 |
| 外殼不理會 `refused` | 裝置 |
| 外殼照舊先攔輸入與輸出 | 沒有測試會紅：軟體看到的完全相同。所以電路要單獨測 |

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 三段搬運，檢查三段就好 | RTL 只搬用得到的列，規格查的是整個輸入：1 × 1、stride 3 的池化搬 56、要查 64。所以查四段，剛好 4 個週期 |
| 隨機層夠多，寬度一定測得到 | 「整個輸入」的高 9 個位元（16 KiB 以上）從來沒有動過，覆蓋率列出 54 個洞。補一個 4 MB 的輸入 |
| 檢查完就沒事了 | 自審指出：檢查和搬運各看一次接腳，中間換掉就騙得過去。改成啟動時記下來，62 個週期裡任何一個週期換掉都沒有差別 |
| 各章的突變示範都還能跑 | 它們只複製一部分的目錄，裝了 SystemC 的機器從 Step 39 起就因為少了 `tlm/` 而設定失敗。`CMakeLists.txt` 改成沒有這個目錄就略過 |

## 2026-12-31 — Step 55：量面積與時脈

工具與條件：Yosys 0.72、OpenSTA 3.2.0、SkyWater 130 奈米 `sky130_fd_sc_hd`；典型 `tt_025C_1v80`（25 °C、1.8 V）與最慢 `ss_100C_1v60`（100 °C、1.6 V）。合成後的估計：沒有擺放、拉線、時脈樹。量的是 `7899880` 的 `rtl/`，一個字都沒有改。

運算邏輯：788,780 µm²（0.789 mm²）、103,972 個元件，其中正反器 100,677 µm²。各模組自己的面積（µm²）：requant 285,694、pe 251,681、ppu_div 77,511、ppu 42,777、addr_gen 31,145、npu_compute 29,169、sat_clamp 24,103、acc_bank 14,100、npu_core 12,202、skew_delay 6,834、gemm 5,843、dma 2,618、dma_window 2,579、gemm_ctrl 2,048、mac_array 477。

記憶體，照 RTL 的寫法只能用正反器，單獨合成、和運算邏輯分開列：

| | mm² | 其中正反器 | 元件數 | 讀取 ns（典型） | 讀取 ns（最慢） |
|---|---:|---:|---:|---:|---:|
| buffer_rd8 | 11.414 | 1.968 | 1,254,286 | 4.6 | 9.66 |
| buffer_rd20 | 18.028 | 1.968 | 1,705,806 | 4.6 | 9.66 |
| acc_ram | 0.393 | 0.254 | 20,039 | 2.48 | 5.11 |

`buffer_rd8` 用在 IBUF 與 OBUF，`buffer_rd20` 是 WBUF（都是 8 KiB），`acc_ram`（256 × 33 位元、兩讀一寫）用 8 塊。合計 44.0 mm²，是運算邏輯的 56 倍。

最長的路徑（正反器到正反器，含終點的準備時間）：

| | 典型 ns | MHz | 最慢 ns | MHz |
|---|---:|---:|---:|---:|
| 平均池化的除法 | 70.14 | 14.3 | 146.19 | 6.8 |
| 再量化 | 32.79 | 30.5 | 65.72 | 15.2 |
| 池化，不含除法 | 16.68 | 60.0 | 34.35 | 29.1 |
| 輸入：位址 → IBUF → 乘加 | 14.38 | 69.5 | 29.58 | 33.8 |
| 權重：位址 → WBUF → 暫存器 | 11.02 | 90.7 | 22.56 | 44.3 |
| 累加 | 9.22 | 108.5 | 18.48 | 54.1 |
| DMA 的窗口檢查 | 8.66 | 115.5 | 17.58 | 56.9 |
| 輸出：DMA → OBUF → 匯流排 | 8.53 | 117.2 | 17.28 | 57.9 |
| 乘加陣列自己 | 6.59 | 151.7 | 13.43 | 74.5 |

Step 54 的窗口檢查：`dma_window` 2,579 µm²，`npu_core` 多 7,610 µm²（225 個正反器與選擇器），合計 10,189 µm²，1.3%。整體的運算邏輯從 774,087 變成 788,780（多 1.9%），多出來的另外一部分是雜訊：沒有動過的再量化單元也差了 1.8%。最長的路前後是 68.78 與 70.14 ns，同一條除法。

核對：

- 網表（10 萬個元件，記憶體用行為描述）跑原本給 RTL 的整層測試：小 CNN、DMA 視窗 7 個、最大的形狀、40 個隨機層，18 項全過，答案與週期和模型相同。把其中一個 PE 的一個 NAND 換成 NOR，18 項裡 5 項馬上變紅，指得出是第 0 欄的累加值。
- 路徑的排名：把除法切掉，剩下最長的是 32.79 ns（表上的第二名）；再切掉再量化，剩下 16.68 ns（第三名）；再切掉池化，剩下 14.38 ns（第四名）。另外真的把 RTL 複本裡的除法換成移位再合成：33.30 ns、30.0 MHz，和表上的第二名差 1.6%，是工具的雜訊。
- 面積：緩衝區的正反器 65536 個 × 30.03 µm² = 1.97 mm²，等於報表上的正反器面積；各模組自己的面積加起來等於總和。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| RTL 要先轉成 Verilog 才讀得進去 | Yosys 0.67 起內建 slang，一個字都不用改 |
| 瓶頸是乘加陣列 | 乘加陣列是最快的一段（6.6 ns）；最慢的是平均池化的除法，差了十倍 |
| 乘加最佔面積 | 8 個再量化單元比 64 個乘加還大 |
| 記憶體大概和運算一樣大 | 照現在的寫法是 56 倍。一個位元用正反器記要 30 µm²，每多一個讀取埠還要一整組 8192 選 1 的選擇器 |
| `-through` 寫上層模組的接腳就好 | 訊號只是穿過好幾層的時候會漏掉：第一版的「輸入 → 乘加」少算了 3 ns（9.5，其實是 12.8）。改成寫到最底層的元件，再用「切掉第一名」的方法核對 |
| 緩衝區交給 ABC 的標準流程 | 一百二十萬個元件，找「功能相同的另一種接法」那一步 7 分鐘還沒做完。拿掉它：1 KB 的那一塊面積多 4%、讀取反而快 15%；8 KB、8 個讀取埠的 8 分鐘合成完，20 個讀取埠的 15 分鐘 |
| 三塊同時跑比較快 | 16 GB 的電腦記憶體不夠，工具被系統砍掉；8 KB 的要一塊一塊跑 |

## 2027-01-01 — Step 56：把除法與再量化切成好幾個週期

和 Step 55 同一支腳本、同一套設定（典型 25 °C、1.8 V；最慢 100 °C、1.6 V；沒有擺放、拉線、時脈樹）。

| | 改之前（Step 55） | 改之後 |
|---|---:|---:|
| 最高時脈（典型） | 14.3 MHz（70.14 ns） | 63.8 MHz（15.67 ns） |
| 最高時脈（最慢） | 6.8 MHz（146.19 ns） | 31.3 MHz（31.99 ns） |
| 運算邏輯 | 788,780 µm²、103,972 個元件 | 738,914 µm²、94,179 個元件 |
| 小 CNN 一張 | 2453 週期（計算 1562） | 2556 週期（計算 1665） |
| 一張的時間（典型） | 172.1 µs | 40.1 µs |
| 一張的時間（最慢） | 358.6 µs | 81.8 µs |

記憶體（用正反器做的緩衝區與累加器）沒有動，還是 44.0 mm²。一張的時間只算 NPU，不含 CPU。

每一層的總週期：391、201、872、101、261、193、537。多的 103 個 = 再量化 13 塊 × 3 + 平均池化 8 次 × 8。100 張 255600，300 張 766800。三種緩衝區大小（8 KiB、256、128 位元組）：2556、3234、5441。

| 最長的路（典型 ns） | 改之前 | 改之後 |
|---|---:|---:|
| 池化，不含除法 | 16.68 | **15.67** |
| 輸入：位址 → IBUF → 乘加 | 14.38 | 14.70 |
| 再量化 | 32.79 | 13.81 |
| 權重：位址 → WBUF → 暫存器 | 11.02 | 10.94 |
| 平均池化的除法 | 70.14 | 10.48 |
| 累加 | 9.22 | 9.22 |
| DMA 的窗口檢查 | 8.66 | 8.66 |
| 輸出：DMA → OBUF → 匯流排 | 8.53 | 8.53 |
| 乘加陣列自己 | 6.59 | 6.59 |

新的瓶頸：池化的 `c0` → 算位址 4.8 → 讀 IBUF 4.6 → 比最大值與夾值 3.7 → OBUF 寫入，15.67 ns。

面積：除法 77,511 → 17,957 µm²；再量化（含夾值）309,797 → 323,040 µm²，多的是三排正反器（8 個單元、每個 128 位元）。

核對：

- 網表（9 萬 4 千個元件，記憶體用行為描述）跑原本給 RTL 的整層測試：小 CNN、DMA 視窗、最大的形狀、40 個隨機層，18 項全過，答案與週期和模型相同。
- RTL 和架構模型逐週期相同、和功能模型逐位元相同：矩陣乘法 2300 題、池化 1311 層、除法器（個數 1–40 的每一個總和，加上大的個數十幾萬組）、1000 個隨機層。
- 突變 16 個，全部有測試變紅：飽和條件、少一排正反器、有效晚一個週期、位址早一排、不等清空、起點提早換、溢位看錯時間；除法少一步、總和或個數沒有留著、最大池化也停下來、沒補半個除數、相等時不減、商放錯邊、正負號沒放回去、管線段數改成 2。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 修好前兩項是 60 MHz（Step 55 表上的第三名） | 63.8 MHz：池化拿掉除法之後自己也短了 1 ns |
| 切成管線會變大 | 整體小了 6%：除法省下的比再量化多出來的多 |
| 除完的部分要多留一個位元 | 覆蓋率列出五條線的最高位元從來沒有動過。回頭算，窗口最多 8192 格，本來就用不到，拿掉 |
| 「多兩個狀態的轉換」加進覆蓋率就好 | 照做，1000 個隨機層全部走過 |

## 2027-01-01 — Step 57：池化、讀輸入、再量化一起切

和 Step 55、56 同一支腳本、同一套設定（典型 25 °C、1.8 V；最慢 100 °C、1.6 V；沒有擺放、拉線、時脈樹）。

| | 改之前（Step 56） | 改之後 |
|---|---:|---:|
| 最高時脈（典型） | 63.8 MHz（15.67 ns） | 91.0 MHz（10.99 ns） |
| 最高時脈（最慢） | 31.3 MHz（31.99 ns） | 43.0 MHz（23.23 ns） |
| 運算邏輯 | 738,914 µm²、94,179 個元件 | 745,982 µm²、93,787 個元件 |
| 小 CNN 一張 | 2556 週期（計算 1665） | 2572 週期（計算 1681） |
| 一張的時間（典型） | 40.1 µs | 28.3 µs |
| 一張的時間（最慢） | 81.8 µs | 59.7 µs |

記憶體沒有動，還是 44.0 mm²。一張的時間只算 NPU，不含 CPU。

每一層的總週期：392、202、880、102、263、194、539。多的 16 個 = 再量化 13 塊 × 1 + 池化與 ReLU 3 層 × 1；讀輸入 0。100 張 257200，300 張 771600。三種緩衝區大小（8 KiB、256、128 位元組）：2572、3255、5477。

| 最長的路（典型 ns） | 改之前 | 改之後 |
|---|---:|---:|
| 輸入：位址 → IBUF → 乘加 | 14.70 | **10.99** |
| 權重：位址 → WBUF → 暫存器 | 10.94 | 10.83 |
| 平均池化的除法 | 10.48 | 10.65 |
| 再量化 | 13.81 | 10.04 |
| 累加 | 9.22 | 9.22 |
| 池化的位址 → IBUF → 乘加（共用讀取埠） | — | 9.03 |
| DMA 的窗口檢查 | 8.66 | 8.66 |
| 輸出：DMA → OBUF → 匯流排 | 8.53 | 8.53 |
| 池化（改之後分成讀、比較兩段） | 15.67 | 7.06、6.79 |
| 乘加陣列自己 | 6.59 | 6.59 |

試過的切法（每一種都真的合成）：

| 原型 | 最長的路 | 一張 |
|---|---:|---:|
| 切池化 ＋ 讀輸入 | 13.81 ns（再量化） | 2559 週期、35.3 µs |
| ＋ 再量化的右移遮罩先算好 | 14.05 ns（再量化） | 2559 週期、36.0 µs |
| ＋ 捨入改成先加再移 | 16.14 ns（再量化） | 2559 週期、41.3 µs |
| ＋ 再量化多一段 | 11.17 ns（池化算位址，經過 IBUF 共用的選擇器到乘加） | 2572 週期、28.7 µs |
| ＋ 池化的位址先算好（採用） | 10.99 ns（讀輸入） | 2572 週期、28.3 µs |

核對：

- 網表（9 萬 4 千個元件，記憶體用行為描述）跑原本給 RTL 的整層測試：小 CNN、DMA 視窗、最大的形狀、40 個隨機層，18 項全過，答案與週期和模型相同。
- RTL 和架構模型逐週期相同、和功能模型逐位元相同：矩陣乘法 2300 題、池化 1311 層、位址產生 1000 組、1000 個隨機層。
- RTL 覆蓋率：沒有沒理由的洞。新增一條理由（一組至少 1 個通道，第 0 條通道一定要寫）。
- 突變 14 個，全部有測試變紅：第一格或寫的訊號沒有晚、還沒寫完就說做完、除法的步數早一步、三種位址更新寫錯；第 0 列沒有先存、看的是慢一步的窗口、其他列也提早、圖外的判斷沒有跟著提早、`lead` 少或多一個週期；`scaled` 沒有先存。

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 讀輸入要八列都多一排正反器，每一塊 K 多 1 個週期 | 只有第 0 列讀完直接進 PE。它提早一個週期讀就好，週期數不變；小 CNN 省下 36 個 |
| 右移的遮罩先算好，再量化就會變短 | 沒有（13.81 → 14.05 ns）：最長的是後面的比較與兩個加法，不是遮罩 |
| 捨入少一個比較會變快 | 變慢（16.14 ns）：兩個 32 位元的加法接成一串 |
| 池化切開之後就和乘加無關 | 兩邊共用 IBUF 的埠，工具把「池化的位址 → IBUF → 乘加」也算成一條路。位址先算好之後它就不是最長的了 |
| 改了公式，測試裡的數字都找得到 | 有四處是從公式推出來的：「第 59 條指令看得到完成」、中斷打斷第幾個 `addi`、20 位元組的 ReLU 62 個週期、驅動測試裡的版本號 |

## 2027-01-02 — Step 58：緩衝區與累加器換成 SRAM

同一支腳本（記憶體的部分重寫）、同一套設定（典型 25 °C、1.8 V；最慢 100 °C、1.6 V；沒有擺放、拉線、時脈樹）。

| | 改之前（Step 57） | 改之後 |
|---|---:|---:|
| 記憶體 | 44.0 mm²（正反器） | 8.355 mm²（SRAM 版圖） |
| 運算邏輯 | 745,982 µm²、93,787 個元件 | 814,776 µm²、102,714 個元件 |
| 最高時脈（典型） | 91.0 MHz（10.99 ns） | 99.6 MHz（10.04 ns） |
| 最高時脈（最慢） | 43.0 MHz（23.23 ns） | 49.2 MHz（20.33 ns） |
| 小 CNN 一張 | 2572 週期（計算 1681） | 2609 週期（計算 1718） |
| 一張的時間（典型） | 28.3 µs | 26.2 µs |
| 一張的時間（最慢） | 59.7 µs | 53.0 µs |

一張的時間只算 NPU，不含 CPU。每一層的總週期：396、203、898、103、269、195、545。100 張 260900，300 張 782700。三種緩衝區大小（8 KiB、256、128 位元組）一張 2609、3311、5588。

記憶體（efabless/sky130_sram_macros `ebfbf5775c`，面積是版圖的外框，不含彼此之間要留的空間）：

| | 塊數 | 面積 mm² |
|---|---|---:|
| IBUF（同一份資料 4 份） | 16 塊 512 × 32 | 4.553 |
| WBUF | 4 塊 512 × 32 | 1.138 |
| OBUF | 4 塊 512 × 32 | 1.138 |
| ACC | 8 塊 256 × 32 | 1.526 |

**時脈裡有一個假設：SRAM 在下降緣之後 3.0 ns（典型）、6.3 ns（最慢）出值。** 附的 `.lib` 寫 0.38–0.53 ns，是公式估的，沒有採用。3 ns 也不是量到的，是同一包 Verilog 模型寫的數字；6.3 是照標準元件從典型到最慢的倍數（2.1）放大。

| 最長的路（典型 ns） | 改之前 | 改之後 |
|---|---:|---:|
| 再量化的乘法 | 10.04 | **10.04** |
| 平均池化的除法 | 10.65 | 9.62 |
| 累加 | 9.22 | 9.51 |
| SRAM → OBUF 的選擇器 → 先讀好的正反器（兩倍，只有半個週期） | 8.53 | 9.00 |
| DMA 的窗口檢查 | 8.66 | 8.62 |
| SRAM → WBUF 的選擇器 → 正反器（兩倍） | 10.83 | 8.57 |
| SRAM → IBUF 的選擇器 → 正反器（兩倍） | 10.99 | 8.20 |
| 乘加陣列自己 | 6.59 | 6.59 |
| SRAM → 累加器的正反器（兩倍） | — | 6.33 |
| 位址 → WBUF、IBUF | — | 5.67、5.25 |

SRAM 慢多少會改變結論（典型；SRAM 後面的選擇器約 1.5 ns，它們要在半個週期內做完）：

| 下降緣之後幾 ns 出值 | 最高時脈 | 一張 |
|---:|---:|---:|
| 3.0（採用） | 99.6 MHz | 26.2 µs |
| 3.5 以內 | 99.6 MHz | 26.2 µs |
| 4 | 90.9 MHz | 28.7 µs |
| 5 | 76.9 MHz | 33.9 µs |
| 6 | 66.7 MHz | 39.1 µs |
| 8 | 52.6 MHz | 49.6 µs |

約 3.9 ns 是分界：更慢的話，一張影像比 Step 57 久，換來的只有面積。

IBUF 抄幾份（1、2 份的週期與面積是用公式估的，沒有做出來）：

| 份數 | 全部 SRAM | 一張 |
|---:|---:|---:|
| 1 | 4.9 mm² | 約 3057 週期 |
| 2 | 6.1 mm² | 約 2737 週期 |
| 4（採用） | 8.4 mm² | 2609 週期 |

核對：

- 網表（10 萬 3 千個元件，SRAM 用行為模型）跑原本給 RTL 的整層測試，18 項全過，答案與週期和模型相同
- RTL 和架構模型逐週期相同、和功能模型逐位元相同：矩陣乘法、池化、位址產生、整層向量、1000 個隨機層
- SRAM 的行為模型和官方的 Verilog 模型餵同一串隨機讀寫，比了 22,248 次讀，0 個不同（官方那一份不入庫，所以不在回歸裡）
- RTL 覆蓋率：沒有沒理由的洞
- 突變 19 個，全部有測試變紅

### 預期與實際不同的地方

| 原本以為 | 實際 |
|---|---|
| 官方附的 `.lib` 可以直接用來算時脈 | 裡面的時序是公式估的。照它算會以為 SRAM 半奈秒就出值 |
| 記憶體會降到個位數 mm²，代價是很多週期 | 8.4 mm²，而且 4 份 IBUF 讓讀輸入完全不用排隊，只多 37 個週期（1.4%） |
| WBUF 一次要 8 個不相干的權重，也得抄好幾份 | 卷積與全連接改成一次載入陣列的一行，8 個就相鄰了，一份就夠 |
| 累加器要 33 位元寬，現成的 32 位元放不下 | bias 讀出來才加，存的只有乘積和，29 位元就夠 |
| 運算邏輯會變小（少了讀記憶體的大選擇器） | 變大 9%：多了對齊位元組的選擇器與讀出來的正反器。以前的大選擇器算在那 44 mm² 裡 |
