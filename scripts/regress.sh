#!/usr/bin/env bash
# scripts/regress.sh — 一鍵回歸。本機與 CI（.github/workflows/ci.yml）跑的是同一支。
#
# 用法：scripts/regress.sh [--group core|qemu|linux|all] [--quick] [--only 項目,項目,…]
#   --group  跑哪一組（Step 43）。core（預設）是模擬器、NPU、RTL、TLM；qemu 是 Phase 11，不需要 Spike 與 Verilator，
#            但第一次要從原始碼建 QEMU（約 2 分鐘）；linux 是 Phase 12，另外要建兩份核心（平常的與會抓錯的，約 3 分鐘）。
#            CI 把三組放在三個同時跑的 job（planning-review 的 D218）。
#   --quick  開 PR 時用的快速版：只用 GCC 建一次，略過三項很慢的：「回歸腳本本身的測試」
#            （regress-self-test、regress-locate-tests）與 RTL 的覆蓋率（rtl-coverage，要另外建一份）。CI 每晚與手動觸發時跑完整版。
#   --only   只跑列出的項目（名字就是每一行的項目名；要自己列出它依賴的，例如 build-gcc）。沒給 --group 時，組由項目決定。
#
# 每一項印一行：PASS／FAIL、項目名、細節。失敗時印出 log 的最後幾行，再呼叫 scripts/locate_failure.py
# 指出最小的出錯位置（「定位：」那一行）。最後一張總表：每一項的結果、秒數、定位。
# 每項的完整輸出在 build/regress-logs/<項目>.log。
#
# 結束碼：0 = 全過、1 = 有項目沒過、2 = 無法量測（工具不在）或用法錯誤。
#
# 環境變數（給 tests/test_regress.sh 用，平常不必設）：
#   REGRESS_COMPILERS  要建置的編譯器，預設 "gcc clang"
#   REGRESS_INNER=1    副本裡跑（tests/test_regress.sh、test_regress_locate.sh）：不跑那兩支測試本身（避免無限遞迴），
#                      建置與單元測試之後的項目只有 --only 列出時才跑（副本裡沒有子模組的內容）
#   REGRESS_CMAKE      cmake 的路徑，預設 cmake
#   REGRESS_CMAKE_ARGS 多給 cmake 的參數（空白隔開），只給副本用：-DBITEXACT_RTL=OFF 時 rtl-* 三項沒有東西可跑
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CMAKE="${REGRESS_CMAKE:-cmake}"
LOGS="$ROOT/build/regress-logs"
INNER="${REGRESS_INNER:-0}"

usage() { echo "用法：scripts/regress.sh [--group core|qemu|linux|all] [--quick] [--only 項目,項目,…]" >&2; exit 2; }
GROUP=""
QUICK=0
ONLY=""
while [[ $# -gt 0 ]]; do
    case "$1" in
        --group)
            [[ $# -ge 2 ]] || usage
            case "$2" in core | qemu | linux | all) GROUP="$2" ;; *) usage ;; esac
            shift 2 ;;
        --quick) QUICK=1; shift ;;
        --only) [[ $# -ge 2 && -n "$2" ]] || usage; ONLY=",$2,"; shift 2 ;;
        *) usage ;;
    esac
done
if [[ "$QUICK" == 1 ]]; then DEFAULT_CC="gcc"; else DEFAULT_CC="gcc clang"; fi
COMPILERS="${REGRESS_COMPILERS:-$DEFAULT_CC}"
FIRST_CC="${COMPILERS%% *}"
BX="$ROOT/build/regress-$FIRST_CC/bitexact"
FW="$ROOT/build/regress-$FIRST_CC/fw"

# 全部的項目，照執行的順序（--only 拿它檢查名字；加新項目時兩邊都要加）。
ALL_ITEMS="env-check-tests line-endings book decode-vectors golden-quant golden-conv compare-tensors-tests
golden-layers golden-model export-model-tests report-npu-tests locate-tests model-reproducible gen-regs-tests gen-random-tests shrink-tests pipeline-cases golden-pipeline report-cpi-tests isa-coverage-tests rtl-coverage-tests synth-tests rtl-lint"
for cc in $COMPILERS; do ALL_ITEMS+=" build-$cc unit-$cc"; done
AFTER_BUILD="rtl-unit tlm-unit tlm-run runner-tests riscv-tests diff-trace-tests diff-spike-tests spike-diff run-random-tests random-isa isa-coverage shrunk-isa nightly-random-tests pipeline-model
fw-apps-tests fw-apps bench-tests npu-run-tests e2e-cnn cycle-vs-functional e2e-cycle npu-fw minirtos freertos npu-rtos tlm-fw tlm-at rtl-e2e rtl-fw"
SLOW="rtl-coverage regress-self-test regress-locate-tests"  # --quick 略過
CORE_ITEMS=" $(echo $ALL_ITEMS $AFTER_BUILD $SLOW) "
QEMU_ITEMS=" qemu-build-tests qemu-build qemu-unit qemu-host-build qemu-board qemu-npu-regs qemu-npu-random qemu-fw "
LINUX_ITEMS=" qemu-build linux-build-tests linux-build linux-host-build linux-boot linux-probe linux-selftest linux-uapi linux-cnn linux-stress "  # 要用同一個 QEMU，所以 qemu-build 兩組都有
# --only 沒給 --group 時，看項目在哪一組：不能因為忘了寫 --group 就說不認得。沒有一組全部都有，就是 all。
all_in() { for name in ${ONLY//,/ }; do [[ "$1" == *" $name "* ]] || return 1; done; }
any_in() { for name in ${ONLY//,/ }; do [[ "$1" != *" $name "* ]] || return 0; done; return 1; }
if [[ -z "$GROUP" ]]; then
    if ! any_in "$QEMU_ITEMS$LINUX_ITEMS"; then GROUP=core  # 沒給 --only 也是這裡
    elif all_in "$QEMU_ITEMS"; then GROUP=qemu
    elif all_in "$LINUX_ITEMS"; then GROUP=linux
    else GROUP=all; fi
fi
case "$GROUP" in
    core) ALL_ITEMS="$CORE_ITEMS" ;;
    qemu) ALL_ITEMS="$QEMU_ITEMS" ;;
    linux) ALL_ITEMS="$LINUX_ITEMS" ;;
    all) ALL_ITEMS="$CORE_ITEMS$QEMU_ITEMS${LINUX_ITEMS/ qemu-build / }" ;;
esac
if [[ -n "$ONLY" ]]; then
    for name in ${ONLY//,/ }; do
        if [[ " $(echo $ALL_ITEMS) " != *" $name "* ]]; then
            case "$name" in
                build-gcc | unit-gcc | build-clang | unit-clang)
                    echo "項目 $name 被 --quick 或 REGRESS_COMPILERS 排除了（這次只建：$COMPILERS）" >&2 ;;
                *) echo "不認得的項目：$name（可用的：$(echo $ALL_ITEMS)）" >&2 ;;
            esac
            exit 2
        fi
    done
    # isa-coverage 讀 random-isa 這次留下的紀錄：沒有它就只有舊的（或沒有）紀錄可讀。
    if [[ "$ONLY" == *,isa-coverage,* && "$ONLY" != *,random-isa,* ]]; then
        echo "（--only 列了 isa-coverage：自動補上 random-isa，用這次產生的紀錄）"
        ONLY+="random-isa,"
    fi
    # 建置之後的項目要用這次建出來的 bitexact：清單沒列建置就自動補上，不拿舊的執行檔測。
    for name in ${ONLY//,/ }; do
        if [[ " $(echo $AFTER_BUILD) " == *" $name "* && "$ONLY" != *",build-$FIRST_CC,"* ]]; then
            echo "（--only 列了 $name：自動補上 build-$FIRST_CC，用這次建出來的 bitexact）"
            ONLY+="build-$FIRST_CC,"
        fi
        # 後面的項目用這兩個建出來的東西，不拿舊的來測。
        need=""
        case "$name" in qemu-unit) need="qemu-build" ;; linux-boot) need="qemu-build linux-build" ;; linux-probe | linux-selftest | linux-uapi | linux-cnn | linux-stress) need="qemu-build linux-build linux-host-build" ;; qemu-board | qemu-npu-* | qemu-fw) need="qemu-build qemu-host-build" ;; esac
        for dep in $need; do
            [[ "$ONLY" != *",$dep,"* ]] || continue
            echo "（--only 列了 $name：自動補上 $dep）"
            ONLY+="$dep,"
        done
    done
fi

# --- 量不到就是 2：先確認工具都在 -----------------------------------------
# 只要求真的會跑到的：--only 橫跨 qemu 與 linux 兩組時（GROUP 是 all），不必有 Spike 與 Verilator。
NEED_FOR="$GROUP"
if [[ "$GROUP" == all && -n "$ONLY" ]] && ! any_in "$CORE_ITEMS"; then NEED_FOR=qemu; fi
if [[ "$NEED_FOR" == linux ]]; then
    NEED=(git python3 timeout)  # 建 QEMU 與核心要的，由那兩支腳本的 --check 檢查
    if [[ -z "$ONLY" || "$ONLY" == *",linux-host-build,"* ]]; then NEED+=("$CMAKE" ninja g++); fi
elif [[ "$NEED_FOR" == qemu ]]; then
    NEED=(git ninja cc pkg-config python3 timeout)
    # 模擬器與韌體要的工具，跑到它們才檢查：只改裝置、只跑 qemu-unit 的時候用不到。
    if [[ -z "$ONLY" || "$ONLY" == *",qemu-host-build,"* ]]; then
        NEED+=("$CMAKE" g++ make script riscv64-unknown-elf-gcc riscv64-unknown-elf-objcopy)
    fi
else
    NEED=("$CMAKE" ninja ctest git make python3 riscv64-unknown-elf-as riscv64-unknown-elf-gcc
          riscv64-unknown-elf-objdump riscv64-unknown-elf-objcopy riscv64-unknown-elf-nm
          riscv64-unknown-elf-strip riscv64-unknown-elf-readelf spike timeout verilator)
    for cc in $COMPILERS; do
        case "$cc" in gcc) NEED+=(g++) ;; clang) NEED+=(clang++) ;; esac
    done
fi
for t in "${NEED[@]}"; do
    if ! command -v "$t" >/dev/null 2>&1; then
        echo "無法量測：找不到 $t（照 docs/setup.md 安裝，或跑 scripts/check_host_env.sh）" >&2
        exit 2
    fi
done
# 官方測試在子模組裡；clone 時沒加 --recursive 就是空目錄，那是「量不到」，不是模型壞了。
if [[ "$INNER" != 1 && "$NEED_FOR" != linux && ( "$NEED_FOR" != qemu || -z "$ONLY" || "$ONLY" == *",qemu-host-build,"* ) ]]; then
    for f in isa/Makefile env/p/riscv_test.h; do
        if [[ ! -f "$ROOT/third_party/riscv-tests/$f" ]]; then
            echo "無法量測：子模組沒有初始化（缺 third_party/riscv-tests/$f）；" \
                 "先跑 git submodule update --init --recursive" >&2
            exit 2
        fi
    done
    if [[ ! -f "$ROOT/third_party/FreeRTOS-Kernel/tasks.c" ]]; then
        echo "無法量測：子模組沒有初始化（third_party/FreeRTOS-Kernel 是空的）；" \
             "先跑 git submodule update --init third_party/FreeRTOS-Kernel" >&2
        exit 2
    fi
fi

mkdir -p "$LOGS"
N_PASS=0
N_FAIL=0
FAILED_ITEMS=()
SEP=$'\x1f'  # 總表欄位的分隔字元：不會出現在定位的文字裡（編譯錯誤可能有 |）
SUMMARY=()  # 總表的每一列：名稱、結果、秒數、定位，用 SEP 隔開

# want <名稱>：這一項要不要跑。--only 時只看清單；副本裡（REGRESS_INNER=1）建置之後的項目只在 --only 列出時跑；
# 回歸腳本本身的兩支測試在副本裡與 --quick 時略過（--quick 的略過記進總表）。
want() {
    local name="$1"
    [[ "$ALL_ITEMS" == *" $name "* ]] || return 1  # 不在這次選的那一組
    if [[ -n "$ONLY" ]]; then
        [[ "$ONLY" == *",$name,"* ]] || return 1
    elif [[ "$INNER" == 1 && " $(echo $AFTER_BUILD $SLOW) " == *" $name "* ]]; then
        return 1
    fi
    if [[ " $SLOW " == *" $name "* ]]; then
        [[ "$INNER" == 1 && -z "$ONLY" ]] && return 1
        if [[ "$QUICK" == 1 ]]; then
            printf 'SKIP  %-24s 略過（--quick）\n' "$name"
            SUMMARY+=("$name${SEP}略過（--quick）${SEP}${SEP}")
            return 1
        fi
    fi
    return 0
}

# NumPy 算標準答案（Step 46）。沒有它是量不到，不是 NPU 錯了。
if want qemu-npu-random || want qemu-fw || want linux-selftest || want linux-uapi || want linux-cnn || want linux-stress; then
    python3 -c 'import numpy' 2> /dev/null || { echo "無法量測：python3 沒有 NumPy（apt 的 python3-numpy）" >&2; exit 2; }
fi
# 在客體裡跑的 C++ 程式（Step 51）。
if { want linux-uapi || want linux-cnn || want linux-stress; } && ! command -v riscv64-linux-gnu-g++ > /dev/null; then
    echo "無法量測：找不到 riscv64-linux-gnu-g++（apt 的 g++-riscv64-linux-gnu）" >&2
    exit 2
fi
# 要真的建 QEMU、核心時，先確認套件都在：缺套件是「量不到」，不是裝置壞了。
if want qemu-build && ! "$ROOT/scripts/build_qemu.sh" --check "${BITEXACT_QEMU:-$HOME/.local/qemu}" >/dev/null; then
    echo "無法量測：建不了 QEMU（原因在上一行）" >&2
    exit 2
fi
LINUX_PREFIX="${BITEXACT_LINUX:-$HOME/.local/riscv-linux}"
LINUX_DEBUG_PREFIX="${BITEXACT_LINUX_DEBUG:-$HOME/.local/riscv-linux-debug}"
if want linux-build && ! { "$ROOT/scripts/build_linux.sh" --check "$LINUX_PREFIX" && "$ROOT/scripts/build_linux.sh" --debug --check "$LINUX_DEBUG_PREFIX"; } >/dev/null; then
    echo "無法量測：建不了 Linux 核心（原因在上一行）" >&2
    exit 2
fi

# 核心模組的靜態檢查（Step 48）。
if want linux-probe; then
    for t in sparse perl; do command -v "$t" > /dev/null || { echo "無法量測：找不到 $t（安裝：sudo apt install $t）" >&2; exit 2; }; done
fi

# locate <名稱> <log>：失敗之後找出最小的出錯位置（scripts/locate_failure.py），印出來並記進 LOC。
LOC=""
locate() {
    local out
    out="$(python3 "$ROOT/scripts/locate_failure.py" "$1" --root "$ROOT" --bitexact "$BX" --fw-dir "$FW" \
        --log "$2" 2>&1)" || true
    sed 's/^/        /' <<<"$out"
    # 總表只放第一行的前 60 個字（照字數切，不切在中文字的中間）
    LOC="$(head -n 1 <<<"$out" | python3 -c 'import sys; s = sys.stdin.read().strip().removeprefix("定位："); print(s[:60] + ("…" if len(s) > 60 else ""))')"
}

# fail_without_run <名稱> <原因>：沒辦法跑（例如建置失敗）也要明確記成 FAIL，總數裡看得到它沒過。
fail_without_run() {
    printf 'FAIL  %-24s %s\n' "$1" "$2"
    N_FAIL=$((N_FAIL + 1))
    FAILED_ITEMS+=("$1")
    SUMMARY+=("$1${SEP}FAIL${SEP}${SEP}$2")
}

# item <名稱> <指令...>：跑一項，輸出寫到 log，印一行結果。
# 失敗時 detail 取 log 裡最後一個看起來像錯誤的行，印出 log 的最後 15 行，再自動定位。
item() {
    local name="$1"
    shift
    want "$name" || return 0
    local log="$LOGS/$name.log" start end rc=0
    start=$(date +%s)
    # || rc=$?：一項失敗不能讓 set -e 結束整支腳本，要記下結束碼、繼續跑下一項，最後一起報告。
    "$@" >"$log" 2>&1 || rc=$?
    end=$(date +%s)
    if [[ "$rc" -eq 0 ]]; then
        printf 'PASS  %-24s %ss\n' "$name" "$((end - start))"
        N_PASS=$((N_PASS + 1))
        SUMMARY+=("$name${SEP}PASS${SEP}$((end - start))${SEP}")
    else
        local detail
        detail="$(grep -E '(error|Error|FAIL|Failed|含 CR)' "$log" | tail -n 1 | cut -c 1-120 || true)"
        printf 'FAIL  %-24s 結束碼 %s；%s\n' "$name" "$rc" "${detail:-見 $log}"
        tail -n 15 "$log" | sed 's/^/        | /'
        locate "$name" "$log"
        N_FAIL=$((N_FAIL + 1))
        FAILED_ITEMS+=("$name")
        SUMMARY+=("$name${SEP}FAIL${SEP}$((end - start))${SEP}$LOC")
    fi
}

# cmake 的 configure + build；編譯器由參數決定。
build() {
    local cc="$1" cxx dir="$ROOT/build/regress-$1"
    case "$cc" in
        gcc) cxx=g++ ;;
        clang) cxx=clang++ ;;
        *) echo "不認得的編譯器：$cc"; return 2 ;;
    esac
    # C 編譯器跟著換（韌體的 x86 版是 C，Step 9）。
    "$CMAKE" -S "$ROOT" -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER="$cxx" \
        -DCMAKE_C_COMPILER="$cc" ${REGRESS_CMAKE_ARGS:-} &&
        "$CMAKE" --build "$dir"
}

# unit <編譯器> [ctest 的選擇參數...]。失敗時最後一行列出失敗的測試名（ctest 的 "N - 名字 (Failed)"），
# item() 會撿它當細節。RTL 的測試標成 rtl（Step 20）：第一個編譯器的 unit-* 跳過它們，rtl-unit 只跑它們（SystemC 的標成 tlm，同樣的做法），
# 這樣從項目名就看得出是模擬器還是 RTL 壞了。
unit() {
    local dir="$ROOT/build/regress-$1" out rc=0
    shift
    # --no-tests=error：一個測試都沒找到時算失敗（ctest 預設回 0，「0 個失敗」會被當成通過）。
    out="$(ctest --test-dir "$dir" --output-on-failure --no-tests=error "$@" 2>&1)" || rc=$?
    echo "$out"
    if [[ "$rc" -ne 0 ]]; then
        grep -q 'No tests were found' <<<"$out" && echo "FAILED: 一個測試都沒有（gtest_discover_tests 還在嗎？）"
        echo "FAILED: $(grep -oE '[0-9]+ - [^ ]+ \((Failed|SEGFAULT|Subprocess aborted|Timeout)\)' <<<"$out" | sed -E 's/^[0-9]+ - //' | tr '\n' ' ')"
    fi
    return "$rc"
}

# 重新產生解碼器的向量表，和入庫的那份逐位元組比較：組譯器或產生器變了、表卻沒重產時會紅。
vectors_fresh() {
    local tmp
    tmp="$(mktemp)"
    python3 "$ROOT/scripts/gen_decode_vectors.py" "$tmp" &&
        cmp "$tmp" "$ROOT/test/vectors/decode.txt" &&
        echo "test/vectors/decode.txt 和重新產生的一樣"
    local rc=$?
    rm -f "$tmp"
    return "$rc"
}

# --- 回歸項目（之後的 Step 往這裡加） ---------------------------------------
item env-check-tests bash "$ROOT/tests/test_check_host_env.sh"
item line-endings bash "$ROOT/tests/test_line_endings.sh" "$ROOT"
item book python3 "$ROOT/scripts/check_book.py" "$ROOT/docs"
item decode-vectors vectors_fresh
# 量化的 NumPy 參考實作本身的測試（Step 11），含「入庫的 10 萬組向量和重新產生的逐位元組相同」。
item golden-quant python3 "$ROOT/tests/test_golden_quant.py"
# 卷積的 NumPy 參考實作（Step 12），含向量檔是最新的；兩份張量傾印的比對工具。
item golden-conv python3 "$ROOT/tests/test_golden_conv.py"
item compare-tensors-tests python3 "$ROOT/tests/test_compare_tensors.py"
# 池化、ReLU、全連接的 NumPy 參考實作，Python 端的模型讀寫與推論（Step 13）；入庫的量化模型與測試影像
# 可以從入庫的浮點權重重新產生、逐位元組相同（要 scikit-learn：測試影像來自它內附的 digits 資料）。
item golden-layers python3 "$ROOT/tests/test_golden_layers.py"
item golden-model python3 "$ROOT/tests/test_golden_model.py"
item export-model-tests python3 "$ROOT/tests/test_export_model.py"
item report-npu-tests python3 "$ROOT/tests/test_report_npu.py"
# 自動定位的工具本身（Step 19）：用假的 log 與傾印檢查每一種定位的輸出。
item locate-tests python3 "$ROOT/tests/test_locate_failure.py"
item model-reproducible python3 "$ROOT/scripts/export_model.py" --check
# NPU 的暫存器表（Step 14）：產生器本身的測試，含「入庫的標頭和描述檔一致」與 C／C++／RV32 都能編。
item gen-regs-tests python3 "$ROOT/tests/test_gen_regs.py"
# 隨機指令產生器（Step 27）：約束真的成立（會結束、不亂寫記憶體），1,000 個種子都組譯得過。
item gen-random-tests python3 "$ROOT/tests/test_gen_random_rv32.py"
# 把失敗的程式縮短（Step 30）：刪減的方法本身、還是不是同一種錯。
item shrink-tests python3 "$ROOT/tests/test_shrink.py"
# CPU 管線規格的手畫例子（Step 31）：指令字、每一格、總週期都和公式相同；規格裡的圖也是。
item pipeline-cases python3 "$ROOT/tests/test_pipeline_cases.py"
# 管線的公式與「從逐指令紀錄找出 trap」（Step 32）。
item golden-pipeline python3 "$ROOT/tests/test_golden_pipeline.py"
# CPI 拆成幾塊的報告（Step 34）。
item report-cpi-tests python3 "$ROOT/tests/test_report_cpi.py"
# 指令集的覆蓋率（Step 28）：次數和手算的相同，描述檔寫錯會拒收，解碼和 GNU 工具產生的向量相同。
item isa-coverage-tests python3 "$ROOT/tests/test_isa_coverage.py"
# RTL 的覆蓋率報告本身（Step 29）：合併、和理由雙向對帳、壞檔。
item rtl-coverage-tests python3 "$ROOT/tests/test_rtl_coverage.py"
item synth-tests python3 "$ROOT/tests/test_synth.py"
# RTL 的靜態檢查（Step 20）：每個模組各當一次頂層，Verilator 的警告全開、有警告就算失敗。
item rtl-lint bash "$ROOT/scripts/lint_rtl.sh"
for cc in $COMPILERS; do
    item "build-$cc" build "$cc"
    # 建置失敗時單元測試不跑，但要明確記成 FAIL（不是略過）：總數裡看得到它沒過。
    if [[ " ${FAILED_ITEMS[*]} " == *" build-$cc "* ]]; then
        want "unit-$cc" && fail_without_run "unit-$cc" "建置失敗，沒有測試可跑"
    else
        # 第一個編譯器的 RTL 測試另外算一項（rtl-unit）；其他編譯器的 unit-* 連 RTL 一起跑。
        if [[ "$cc" == "$FIRST_CC" ]]; then item "unit-$cc" unit "$cc" -LE "rtl|tlm"; else item "unit-$cc" unit "$cc"; fi
    fi
done
# 建置之後的項目都用第一個編譯器（預設 GCC）建的 bitexact：官方的 riscv-tests（rv32ui-p、rv32um-p、rv32mi-p）、
# Spike 差分、C 程式、NPU、韌體。副本裡（REGRESS_INNER=1）只有 --only 列出的才跑（want）。
if [[ " ${FAILED_ITEMS[*]} " == *" build-$FIRST_CC "* ]]; then
    for name in $AFTER_BUILD; do
        want "$name" && fail_without_run "$name" "建置失敗，沒有 bitexact 可跑"
    done
else
    # RTL 的單元測試（Step 20）：Verilator 把 rtl/ 編成 C++，GoogleTest 撥時脈、比輸出。
    item rtl-unit unit "$FIRST_CC" -L rtl
    # SystemC 的單元測試（Step 39）：延遲線和 RTL 逐週期相同、計時器的時間；第二個編譯器的在 unit-clang 裡。
    item tlm-unit unit "$FIRST_CC" -L tlm
    item runner-tests bash "$ROOT/tests/test_run_riscv_tests.sh" "$BX"
    item riscv-tests bash "$ROOT/scripts/run_riscv_tests.sh" --bitexact "$BX"
    # 逐指令和 Spike 比對：比對工具本身的測試、腳本的測試、整套官方測試（清單由上一項寫出）。
    item diff-trace-tests python3 "$ROOT/tests/test_diff_trace.py"
    item diff-spike-tests bash "$ROOT/tests/test_diff_spike.sh" "$BX"
    # 再加上 M 擴充的掃描程式（Step 8）：2592 個乘除法結果逐一和 Spike 比；
    # console 的每一個暫存器（Step 9，console_regs）；以及韌體的三支 C 程式
    # （Step 9，-O0／-O2 各一份，最長約 38 萬條指令，所以上限放寬到一百萬）；
    # 自己改寫自己的程式（Step 10，selfmod：解碼快取要看到新的指令）；開機與寫入時的 mip（Step 35，mip）。
    # 量速度的 bench-O2.elf（約 4800 萬條）不放進來：Spike 逐指令紀錄太久。
    # 韌體清單和 run_fw_apps.sh 一樣從 *-O0.elf 來：之後新增的程式自動包含，bench 只有 -O2 所以不在內。
    FW_ELFS=()
    for e in "$FW"/*-O0.elf; do if [[ -f "$e" ]]; then FW_ELFS+=("$e" "${e%-O0.elf}-O2.elf"); fi; done
    item spike-diff bash "$ROOT/scripts/diff_spike.sh" --bitexact "$BX" --max-insns 1000000 \
        --from-list "$ROOT/build/riscv-tests/tests.list" \
        "$ROOT/build/regress-$FIRST_CC/test/asm/muldiv_sweep.elf" \
        "$ROOT/build/regress-$FIRST_CC/test/asm/console_regs.elf" \
        "$ROOT/build/regress-$FIRST_CC/test/asm/selfmod.elf" \
        "$ROOT/build/regress-$FIRST_CC/test/asm/mip.elf" \
        ${FW_ELFS[@]+"${FW_ELFS[@]}"}
    # TLM 平台（Step 40）：官方測試與 C 程式，輸出與逐指令紀錄都和 bitexact run 逐位元組相同（清單由 riscv-tests 寫出）。
    item tlm-run bash "$ROOT/tests/test_tlm_run.sh" "$BX" "$ROOT/build/regress-$FIRST_CC/bitexact-tlm" "$FW"
    # 隨機指令程式（Step 27）：跑它的腳本本身的測試；固定的 200 個種子，每一支和 Spike 逐指令相同。
    item run-random-tests bash "$ROOT/tests/test_run_random.sh" "$BX"
    item random-isa bash "$ROOT/scripts/run_random.sh" --bitexact "$BX" --count 200 --seed 1 \
        --logs "$ROOT/build/random-logs"
    # 官方測試與上面那 200 支合起來，規格列出的情況發生過幾個、還缺哪些（Step 28）；低於下限就紅（Step 30）。
    item isa-coverage bash "$ROOT/scripts/run_isa_coverage.sh" --bitexact "$BX" --random-logs "$ROOT/build/random-logs" \
        --floor "$ROOT/spec/coverage_floor.toml"
    # 以前抓到過的錯，縮短後的程式（Step 30）：每一支只有幾條。
    item shrunk-isa bash "$ROOT/tests/test_shrunk.sh" "$BX"
    # 每晚換種子的那支腳本本身的測試（RTL 那一半用假的）。
    item nightly-random-tests bash "$ROOT/tests/test_nightly_random.sh" "$BX"
    # CPU 的管線模型（Step 32）：C 程式、中斷、100 支隨機程式，C++ 逐週期 == Python 的公式；開不開，紀錄都相同。
    item pipeline-model bash "$ROOT/tests/test_pipeline_model.sh" "$BX" "$ROOT/build/regress-$FIRST_CC"
    # 韌體的 C 程式：模擬器的輸出 == x86 版 == Spike（Step 9），與跑它的腳本本身的測試。
    item fw-apps-tests bash "$ROOT/tests/test_fw_apps.sh" "$BX" "$FW"
    item fw-apps bash "$ROOT/scripts/run_fw_apps.sh" --bitexact "$BX" --fw-dir "$FW"
    # 量速度的工具（Step 10）：--stats 與 scripts/bench.sh 本身的測試。只測工具，不量速度：
    # 這裡是 Debug（sanitizer）建置，CI 的機器也不固定，速度沒有比較的意義。
    item bench-tests bash "$ROOT/tests/test_bench.sh" "$BX" "$FW"
    # 量化模型（Step 13）：npu-run 與逐層比對工具本身的測試；入庫的小 CNN 跑完測試集，每一層和 NumPy 相同。
    item npu-run-tests bash "$ROOT/tests/test_npu_run.sh" "$BX"
    item e2e-cnn bash "$ROOT/tests/test_e2e_cnn.sh" "$BX"
    # NPU 的架構模型（Step 15）：卷積向量與小 CNN 300 張，和 NumPy 逐位元相同、週期數照規格。
    item cycle-vs-functional bash "$ROOT/tests/test_cycle_vs_functional.sh" \
        "$ROOT/build/regress-$FIRST_CC/test/bitexact_tests" "$BX"
    # 切塊（Step 16）：緩衝區變小時照樣和 NumPy 逐位元相同；週期與流量 == 規格的公式（scripts/report_npu.py）。
    item e2e-cycle bash "$ROOT/tests/test_e2e_cycle.sh" "$BX"
    # 韌體驅動與中斷（Step 18）：韌體經 MMIO 與中斷跑完 100 張，每層檢查碼與預測 == 功能模型；
    # 輪詢版與中斷版相同；錯的參數讓韌體以非 0 結束；拿掉 NPU 的純 CPU 部分和 Spike 逐指令相同。
    item npu-fw bash "$ROOT/tests/test_npu_fw.sh" "$BX" "$FW"
    # 最小的工作切換（Step 36）：每一條指令都被打斷過，暫存器不變；少存一個就說得出是誰；和 Spike 的輸出相同。
    item minirtos bash "$ROOT/tests/test_minirtos.sh" "$BX" "$FW"
    # FreeRTOS（Step 37）：兩個工作與一個佇列；出錯的版本說得出原因；和 Spike 的輸出相同。
    item freertos bash "$ROOT/tests/test_freertos.sh" "$BX" "$FW"
    # FreeRTOS 上的推論（Step 38）：NPU 的三種模型，100 張的檢查碼不變；背景工作有進度；NPU 沒回應時逾時。
    item npu-rtos bash "$ROOT/tests/test_npu_rtos.sh" "$BX" "$FW"
    # 上面那些韌體在 TLM 平台上（Step 41）：每步對時就逐指令相同；先跑 10、100、1000 步再對時，答案相同。
    item tlm-fw bash "$ROOT/tests/test_tlm_fw.sh" "$BX" "$ROOT/build/regress-$FIRST_CC/bitexact-tlm" "$FW"
    # 核心和 NPU 的 DMA 搶匯流排（Step 42，docs/bus-spec.md）：答案不變，多花的週期就是等的週期。
    item tlm-at bash "$ROOT/tests/test_tlm_at.sh" "$BX" "$ROOT/build/regress-$FIRST_CC/bitexact-tlm" "$FW"
    # RTL 接上模擬器（Step 26）：300 張和 NumPy 逐位元相同、每層的統計 == 架構模型；同一支韌體驅動 RTL 跑 100 張。
    item rtl-e2e bash "$ROOT/tests/test_rtl_e2e.sh" "$BX"
    item rtl-fw bash "$ROOT/tests/test_npu_fw.sh" "$BX" "$FW" --rtl
fi
# RTL 的覆蓋率（Step 29）：另外建一份帶計數器的 RTL，固定的測試加 1000 個隨機層；有洞沒寫理由、理由寫錯、低於下限（Step 30）就紅。
item rtl-coverage bash "$ROOT/scripts/rtl_coverage.sh" --floor "$ROOT/spec/coverage_floor.toml"
# 回歸腳本本身：結束碼的契約（tests/test_regress.sh），與四種突變的自動定位（tests/test_regress_locate.sh）。
# 兩項都在副本裡重跑本腳本，很慢：--quick 略過。
item regress-self-test bash "$ROOT/tests/test_regress.sh"
item regress-locate-tests bash "$ROOT/tests/test_regress_locate.sh"

# --- Phase 11：QEMU（--group qemu） ------------------------------------------
QEMU_PREFIX="${BITEXACT_QEMU:-$HOME/.local/qemu}"
# 建置腳本本身（Step 43）：假的 QEMU repo，幾秒跑完整個流程。
item qemu-build-tests bash "$ROOT/tests/test_build_qemu.sh"
# 真的那一份：已經是這個版本就馬上結束，qemu/ 改了就重建。所以後面測的一定是現在的原始碼。
item qemu-build bash "$ROOT/scripts/build_qemu.sh" --work "$ROOT/build/qemu" "$QEMU_PREFIX"
# 模擬器與韌體（Step 44）：QEMU 的答案要和它們比。開最佳化、不要 RTL 與 SystemC，這一組才不需要 Verilator 等工具。
QBUILD="$ROOT/build/regress-qemu"
qemu_host_build() {
    "$CMAKE" -S "$ROOT" -B "$QBUILD" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBITEXACT_RTL=OFF -DBITEXACT_TLM=OFF &&
        "$CMAKE" --build "$QBUILD" --target bitexact bitexact_npu bitexact_asm fw_elfs dump_random_layers host_crc32 host_sort host_matmul
}
item qemu-host-build qemu_host_build
# qemu_item <名稱> <它要用到的建置項目> <指令…>：那些建置失敗時不跑，明確記成 FAIL。
qemu_item() {
    local name="$1" dep
    for dep in $2; do
        if [[ " ${FAILED_ITEMS[*]} " == *" $dep "* ]]; then
            want "$name" && fail_without_run "$name" "$dep 失敗，沒有東西可測"
            return 0
        fi
    done
    shift 2
    BITEXACT_QEMU="$QEMU_PREFIX" item "$name" "$@"
}
# 自己寫的裝置（Step 43）：不跑指令，經 qtest 直接讀寫位址。
qemu_item qemu-unit "qemu-build" python3 "$ROOT/tests/test_qemu_devices.py"
# 板子（Step 44）：官方測試、C 程式、two_tasks、FreeRTOS，同一個 ELF 的結果和模擬器相同。
qemu_item qemu-board "qemu-build qemu-host-build" bash "$ROOT/tests/test_qemu_board.sh" "$QBUILD/bitexact" "$QBUILD/fw"
# NPU 的外殼（Step 45）：同一串隨機讀寫送進 QEMU 與 C 介面，值、中斷線逐次相同。
qemu_item qemu-npu-regs "qemu-build qemu-host-build" python3 "$ROOT/tests/test_qemu_npu_regs.py" --lib "$QBUILD/libbitexact_npu.so"
# 真的算（Step 46）：1000 個隨機層，題目由 C++ 產生、答案由 NumPy 算；時鐘由測試撥，差 1 奈秒都看得出來。
qemu_npu_random() {
    local layers="$QBUILD/random_layers"
    "$QBUILD/dump_random_layers" "$layers.in" 1000 &&
        python3 "$ROOT/scripts/random_layers.py" "$layers.in" "$layers.bin" &&
        python3 "$ROOT/tests/test_qemu_npu_random.py" --layers "$layers.bin" --lib "$QBUILD/libbitexact_npu.so"
}
qemu_item qemu-npu-random "qemu-build qemu-host-build" qemu_npu_random
# 六支用到 NPU 的韌體（Step 46）：和 NumPy、模擬器相同。
qemu_item qemu-fw "qemu-build qemu-host-build" bash "$ROOT/tests/test_qemu_npu_fw.sh" "$QBUILD/bitexact" "$QBUILD/fw" "$QBUILD/libbitexact_npu.so"

# --- Phase 12：Linux（--group linux） -----------------------------------------
# 建置腳本本身（Step 47）：假的核心 repo，一秒跑完整個流程。
item linux-build-tests bash "$ROOT/tests/test_build_linux.sh"
# 真的兩份：平常的，與會抓錯的（Step 48）。設定或版本沒變就馬上結束；要建的時候，原始碼只抓一次。
linux_build() {
    local work rc=0
    work="$(mktemp -d)"
    "$ROOT/scripts/build_linux.sh" --work "$work" "$LINUX_PREFIX" &&
        "$ROOT/scripts/build_linux.sh" --debug --work "$work" "$LINUX_DEBUG_PREFIX" || rc=$?
    rm -rf "$work"
    return "$rc"
}
item linux-build linux_build
# 這台機器上的部分（Step 48）：QEMU 要載入的 NPU 模型。不編韌體與單元測試，這一組就不需要裸機的編譯器。
LBUILD="$ROOT/build/regress-linux"
linux_host_build() {
    "$CMAKE" -S "$ROOT" -B "$LBUILD" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBITEXACT_RTL=OFF -DBITEXACT_TLM=OFF -DBITEXACT_TESTS=OFF &&
        "$CMAKE" --build "$LBUILD" --target bitexact_npu dump_random_layers
}
item linux-host-build linux_host_build
# 在 virt 板子上開機、跑 init、關機；開不起來時說得出停在哪裡（Step 47）。
linux_boot() { BITEXACT_LINUX="$LINUX_PREFIX" bash "$ROOT/tests/test_linux_boot.sh"; }
qemu_item linux-boot "qemu-build linux-build" linux_boot
# 驅動（Step 48 起）：兩份核心都跑。核心照裝置樹找到 NPU、讀出 ID；故意寫錯時，檢查工具說得出是哪一行。
linux_driver() { BITEXACT_LINUX="$LINUX_PREFIX" BITEXACT_LINUX_DEBUG="$LINUX_DEBUG_PREFIX" bash "$ROOT/tests/$1" "$LBUILD/libbitexact_npu.so"; }
qemu_item linux-probe "qemu-build linux-build linux-host-build" linux_driver test_linux_probe.sh
# 驅動自己跑（Step 49）：六種層的答案和 NumPy 相同，1000 層剛好 1000 次中斷；NPU 不回應時放棄、重設，下一層照常。
qemu_item linux-selftest "qemu-build linux-build linux-host-build" linux_driver test_linux_selftest.sh
# 一般程式經 /dev/bitexact-npu 用它（Step 51）：docs/npu-uapi.md 的每一條，加上 10 萬組隨機參數、兩支程式同時用。
qemu_item linux-uapi "qemu-build linux-build linux-host-build" linux_driver test_linux_uapi.sh
# 一般程式跑完小 CNN（Step 52）：300 張、2100 層和 NumPy、功能模型逐位元相同，答對 287 張。
qemu_item linux-cnn "qemu-build linux-build linux-host-build" linux_driver test_linux_cnn.sh
# 八支程式同時用、隨機的時刻殺掉、NPU 卡住（Step 53）：一顆與四顆 CPU；加上 1000 個隨機層。
linux_stress() { BITEXACT_LINUX="$LINUX_PREFIX" BITEXACT_LINUX_DEBUG="$LINUX_DEBUG_PREFIX" bash "$ROOT/tests/test_linux_stress.sh" "$LBUILD/libbitexact_npu.so" "$LBUILD/dump_random_layers"; }
qemu_item linux-stress "qemu-build linux-build linux-host-build" linux_stress

# 總表：每一項一列（略過的也列出來），失敗的附上定位。
echo
echo "總表"
# 中文字佔兩格：用 Python 照顯示寬度對齊（printf 的寬度算的是位元組）。
printf '%s\n' "項目${SEP}結果${SEP}秒${SEP}定位" ${SUMMARY[@]+"${SUMMARY[@]}"} | python3 -c '
import sys, unicodedata
def w(s): return sum(2 if unicodedata.east_asian_width(ch) in "WF" else 1 for ch in s)
def pad(s, n): return s + " " * max(0, n - w(s))
for line in sys.stdin.read().splitlines():
    name, result, secs, loc = (line.split("\x1f", 3) + ["", "", "", ""])[:4]
    print(("  " + pad(name, 24) + pad(result, 16) + secs.rjust(4) + "  " + loc).rstrip())
'
echo
echo "通過 $N_PASS、失敗 $N_FAIL${FAILED_ITEMS[*]:+（${FAILED_ITEMS[*]}）}"
[[ "$N_FAIL" -eq 0 ]] || exit 1
exit 0
