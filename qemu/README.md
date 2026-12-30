# qemu/：編進 QEMU 的程式（Phase 11）

| 路徑 | 內容 |
|---|---|
| `hw/` | 自己寫的裝置與板子。`scripts/build_qemu.sh` 把整個目錄放進 QEMU 原始碼的 `hw/bitexact/` |
| `patches/` | 對 QEMU 既有檔案的修改，只有接線（讓它的建置看得到上面那個目錄） |

## 授權和 repo 的其他部分不同

這個目錄的檔案是 **GPL-2.0-or-later**（全文在 [LICENSE](LICENSE)），每個原始檔開頭都有標記；repo 的其他部分是 MIT。

原因：這些程式不是獨立的執行檔，會和 QEMU 編成同一支程式，而 QEMU 整體是 GPL 第 2 版。
建出來的 `qemu-system-riscv32`、`qemu-system-riscv64` 只在本機與 CI 用，不發佈；要發佈執行檔時，整支要照 GPL 第 2 版附上原始碼。
