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
