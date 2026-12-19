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
