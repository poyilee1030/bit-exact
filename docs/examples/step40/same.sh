#!/usr/bin/env bash
# docs/examples/step40/same.sh — 同一個 ELF，兩個執行檔，比逐指令紀錄。在 repo 根目錄執行（要先建置過 build/dev、裝了 SystemC）。
t="$(mktemp -d)"; trap 'rm -rf "$t"' EXIT
for bin in bitexact bitexact-tlm; do
    build/dev/$bin run build/dev/fw/sort-O2.elf --trace "$t/$bin" > /dev/null
    echo "$bin：$(wc -l < "$t/$bin") 行，md5 $(md5sum < "$t/$bin" | cut -c 1-12)"
done
