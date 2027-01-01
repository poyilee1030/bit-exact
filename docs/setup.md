# 開發環境建置（新機器從零開始）

目標：照這份做完，`scripts/check_host_env.sh` 全部 PASS（結束碼 0）。
版本號與它們的查證來源在 [`planning-review.md`](planning-review.md)；這裡只寫步驟。

以下指令都在 **repo 根目錄**執行（`git clone` 之後 `cd bit-exact`）。

## 1. 作業系統

Ubuntu 24.04 LTS。Windows 上用 WSL2（`wsl --install -d Ubuntu-24.04`），或實體機。
CI 用 GitHub Actions 的 `ubuntu-24.04` runner，版本一致時結果才有可比性。

## 2. apt 套件

```bash
sudo apt-get update
sudo apt-get install -y \
    build-essential clang libclang-rt-18-dev cmake ninja-build git pkg-config \
    libgtest-dev libsystemc-dev \
    gcc-riscv64-unknown-elf binutils-riscv64-unknown-elf picolibc-riscv64-unknown-elf \
    device-tree-compiler qemu-system-misc \
    autoconf flex bison libfl-dev help2man zlib1g-dev liblz4-dev gtkwave \
    python3 python3-numpy python3-sklearn \
    python3-venv libglib2.0-dev libfdt-dev
```

| 套件 | 用在 |
|---|---|
| `build-essential` `clang` `cmake` `ninja-build` | 建置模擬器；GCC 與 clang 兩個編譯器都要建一次 |
| `libclang-rt-18-dev` | clang 的 sanitizer runtime（ASan、UBSan）；沒裝時 clang 的 Debug 建置在連結時失敗 |
| `libgtest-dev` `pkg-config` | 單元測試（GoogleTest 用 apt 版，理由見 planning-review 的決策 D2） |
| `libsystemc-dev` | SystemC 2.3.4（Step 39，`tlm/`）；沒有裝時模擬器照樣建得起來，只是沒有 `bitexact-tlm` |
| `gcc-riscv64-unknown-elf` `binutils-riscv64-unknown-elf` | 交叉編譯 RV32 的測試與韌體（`-march=rv32im -mabi=ilp32`） |
| `picolibc-riscv64-unknown-elf` | RV32 的 C 函式庫（有 `rv32im/ilp32` 版）；Step 9 預定不用，留作後備 |
| `device-tree-compiler` | 建置 Spike 與執行 Spike 都要 `dtc` |
| `qemu-system-misc` | 提供 `qemu-system-riscv32`（第二參考，非必要） |
| `autoconf` `flex` `bison` `libfl-dev` `help2man` | 從原始碼建置 Verilator（下面的 3b） |
| `zlib1g-dev` `liblz4-dev` | Verilator 產生的程式寫 FST 波形時要連結的壓縮函式庫 |
| `gtkwave` | 看波形（非必要） |
| `python3`（3.11 以上）`python3-numpy` | 向量產生器、比對工具、NPU 的標準答案；暫存器產生器用 3.11 起內建的 `tomllib` |
| `python3-venv` `libglib2.0-dev` `libfdt-dev` | 從原始碼建 QEMU（下面的 3c） |
| `python3-sklearn` | 小 CNN 的手寫數字資料（重新產生 `models/` 時用） |

## 3. Spike（從原始碼建置）

Ubuntu 沒有 Spike 的套件，用腳本建置釘住的 commit（約 5–10 分鐘）：

```bash
scripts/build_spike.sh "$HOME/.local/spike"
echo 'export PATH="$HOME/.local/spike/bin:$PATH"' >> ~/.bashrc
export PATH="$HOME/.local/spike/bin:$PATH"
spike --help 2>&1 | head -n 1      # Spike RISC-V ISA Simulator 1.1.1-dev
```

腳本是冪等的：已經建好同一個 commit 就直接結束。要升級時改腳本裡的 `SPIKE_COMMIT`。

## 3b. Verilator（從原始碼建置，Step 20）

apt 有 `verilator`，但 Ubuntu 24.04 的 5.020 不支援 covergroup（Phase 7 要用），所以同樣用腳本建置釘住的版本（4 核心約 8 分鐘）：

```bash
scripts/build_verilator.sh "$HOME/.local/verilator"
echo 'export PATH="$HOME/.local/verilator/bin:$PATH"' >> ~/.bashrc
export PATH="$HOME/.local/verilator/bin:$PATH"
verilator --version      # Verilator 5.054 …
```

不想裝 Verilator、只要模擬器時：`cmake -S . -B build/dev -G Ninja -DBITEXACT_RTL=OFF`（回歸腳本仍然需要它）。

## 3c. QEMU（從原始碼建置，Step 43）

Phase 11 要把自己寫的裝置編進 QEMU，apt 的版本不能加裝置，所以同樣用腳本建置釘住的 v11.2.0（4 核心約 2 分鐘）。
它只要這幾個套件，不需要 Spike 與 Verilator：

```bash
sudo apt-get install -y build-essential ninja-build git pkg-config python3 python3-venv libglib2.0-dev libfdt-dev
scripts/build_qemu.sh                                       # 裝到 ~/.local/qemu
~/.local/qemu/bin/qemu-system-riscv32 -M help | grep bitexact   # bitexact  bit-exact SoC …
```

不用加進 `PATH`：測試直接找 `~/.local/qemu`（裝在別處時設環境變數 `BITEXACT_QEMU`），才不會和 apt 的 `qemu-system-riscv32` 弄混。
`qemu/` 的程式改了，再跑一次就會重建；加上 `--work 目錄` 會留下原始碼與中間檔，下次只編改過的檔案（約 8 秒）。

在上面跑一支韌體，和跑完這一組的全部測試（另外要第 2 節的 `cmake`、`libgtest-dev`、RISC-V 編譯器，與第 4、5 節的子模組）：

```bash
scripts/regress.sh --group qemu                                # 順便建出模擬器與韌體，在 build/regress-qemu/
scripts/run_qemu.sh build/regress-qemu/fw/crc32-O2.elf         # 用法和 bitexact run <elf> 對應
```

## 3d. RISC-V Linux（從原始碼建置，Step 47、48）

Phase 12 在 QEMU 的 `virt` 板子上開 Linux。核心用腳本建置釘住的 6.18.71 長期版，設定在 `linux/configs/virt.config`（4 核心約 1 分半，中間檔約 2 GB，做完就刪）。先建好 3c 的 QEMU，再裝這幾個套件：

```bash
sudo apt-get install -y make flex bison bc g++-riscv64-linux-gnu sparse
scripts/build_linux.sh          # 裝到 ~/.local/riscv-linux
scripts/build_linux.sh --debug  # 會抓錯的那一份，裝到 ~/.local/riscv-linux-debug
scripts/run_linux.sh            # init: Linux 6.18.71 riscv64 … reboot: Power down
```

`g++-riscv64-linux-gnu`（會一起裝 `gcc-riscv64-linux-gnu`）和第 2 節的 `gcc-riscv64-unknown-elf` 是兩套：這一套有 Linux 的 C 函式庫，編的是在 Linux 上跑的程式。
`sparse` 是核心模組的靜態檢查工具。
裝在別處時設環境變數 `BITEXACT_LINUX`、`BITEXACT_LINUX_DEBUG`。改了 `linux/configs/` 就再跑一次；加上 `--work 目錄` 會留下原始碼與中間檔，下次只重編改過的。

```bash
riscv64-linux-gnu-gcc -static hello.c -o hello && scripts/run_linux.sh ./hello     # 跑自己的程式
scripts/regress.sh --group linux                                                    # 這一組的全部測試
scripts/build_driver.sh                                                             # NPU 的驅動 → build/linux-driver/bitexact_npu.ko
scripts/run_linux.sh --npu build/regress-linux/libbitexact_npu.so --module build/linux-driver/bitexact_npu.ko
```

## 3e. 合成工具（從原始碼建置，Step 55；非必要）

量面積與時脈才要，回歸與 CI 都不需要。腳本從原始碼建 Yosys 0.72 與 OpenSTA，並把 SkyWater 130 奈米的元件庫組成兩個條件的 `.lib`，全部釘版本（4 核心約 30 分鐘，幾乎都在建 Yosys）：

```bash
sudo apt-get install -y build-essential cmake git bison flex libfl-dev swig tcl-dev libeigen3-dev libffi-dev libreadline-dev zlib1g-dev python3
scripts/build_synth.sh              # 裝到 ~/.local/synth
scripts/synth.py                    # 約 1 分鐘：面積表、每一種最長的路、兩個條件的最高時脈
scripts/check_netlist.sh            # 約 6 分鐘：合成出來的電路跑原本給 RTL 的整層測試（要 3b 的 Verilator）
```

元件庫（`sky130_fd_sc_hd`）是 Apache 2.0 授權，兩個檔共 25 MB，不放進這個 repo，每次從官方的來源組出來再核對雜湊。緩衝區與累加器用的 SRAM（efabless/sky130_sram_macros，OpenRAM 產生，也是 Apache 2.0）同樣只抓兩份 `.lib`，約 30 KB。

## 4. riscv-tests

`third_party/riscv-tests` 是 git submodule，釘在 `d11abcf438`（裡面還有一層子模組 `env`）。
clone 時加 `--recursive`，或事後：

```bash
git submodule update --init --recursive
scripts/run_riscv_tests.sh --bitexact build/dev/bitexact   # 建出 rv32ui-p、rv32mi-p 並逐個跑
```

測試建在 `build/riscv-tests/`，子模組本身保持乾淨。

## 5. FreeRTOS-Kernel

`third_party/FreeRTOS-Kernel` 是 git submodule，釘在 V11.3.3（`89592801dd`，MIT 授權），不修改。建置韌體時就要用到：

```bash
git submodule update --init third_party/FreeRTOS-Kernel
```

它裡面還有兩個子模組（別家與社群的移植層），用不到；第 4 節的 `--recursive` 會連它們一起抓，只是多花時間。

## 6. 驗證

```bash
scripts/check_host_env.sh
```

每一項印 `PASS`／`FAIL`／`WARN` 與版本；`FAIL` 會寫出怎麼裝。結束碼 0 = 全過。

## 7. 教學書工具（選用）

`docs/*.html` 由 `scripts/build_book.py` 從 `docs/_src/` 產生，`scripts/check_book.py` 驗收。
沒有瀏覽器時可以用 `scripts/render_svgs.py` 把章裡的圖轉成 PNG 檢查，需要：

```bash
sudo apt-get install -y librsvg2-bin fonts-noto-cjk
```

## 8. 效能量測工具（選用，Step 10）

`scripts/bench.sh` 只需要 Release 建置；找熱點要 perf：

```bash
sudo apt-get install -y linux-tools-generic
ls /usr/lib/linux-tools/*/perf    # 執行檔在這裡；/usr/bin/perf 會因為核心版本不同而拒絕執行
```

雲端或容器的核心版本常和套件不同，所以直接用上面那個路徑。`/proc/sys/kernel/perf_event_paranoid` 是 2 時，只能量自己的程式（夠用）。
