#!/usr/bin/env python3
"""scripts/make_initramfs.py — 打包 initramfs：核心開機時解開到記憶體裡的第一個檔案系統（Step 47）。

格式是 cpio 的 newc（核心文件 driver-api/early-userspace/buffer-format.rst）：一個檔案一筆，110 個字的檔頭、檔名、內容，
各自補到 4 的倍數，最後一筆叫 TRAILER!!!。不用 cpio 指令：少裝一個套件，而且它會把時間與 inode 寫進去，
同樣的內容每次包出來不一樣。

用法：scripts/make_initramfs.py <輸出檔> <客體的路徑>=<這台機器的檔案>…
固定會有 /dev、/proc、/sys 三個空目錄，讓 init 掛東西。init 一開始的輸出要用的 /dev/console 不用放：
核心自己帶著一份最小的 initramfs（usr/default_cpio_list），裡面就有。
結束碼：0 = 寫好；2 = 用法錯誤或檔案讀不了。
"""
import sys

DIRECTORY, PROGRAM = 0o40755, 0o100755


def pad(b):
    return b + bytes(-len(b) % 4)


def entry(ino, name, mode, data=b""):
    raw = name.encode() + b"\0"
    # ino mode uid gid nlink mtime filesize dev(主、次) rdev(主、次) namesize check
    fields = (ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(raw), 0)
    return pad(b"070701" + b"".join(b"%08X" % f for f in fields) + raw) + pad(data)


def archive(files):
    """files：[(客體的路徑, 內容)]。中間的目錄自動補上。"""
    items = [(d, DIRECTORY) for d in ("dev", "proc", "sys")]
    seen = {name for name, *_ in items}
    for path, data in files:
        path = path.strip("/")
        parts = path.split("/")
        for i in range(1, len(parts)):
            parent = "/".join(parts[:i])
            if parent not in seen:
                items.append((parent, DIRECTORY))
                seen.add(parent)
        if path in seen:
            raise ValueError(f"/{path} 重複了")
        items.append((path, PROGRAM, data))
        seen.add(path)
    return b"".join(entry(i + 1, *item) for i, item in enumerate(items)) + entry(0, "TRAILER!!!", 0)


def main():
    if len(sys.argv) < 3 or not all("=" in a for a in sys.argv[2:]):
        print("用法：scripts/make_initramfs.py <輸出檔> <客體的路徑>=<檔案>…", file=sys.stderr)
        return 2
    try:
        files = []
        for a in sys.argv[2:]:
            guest, host = a.split("=", 1)
            with open(host, "rb") as f:
                files.append((guest, f.read()))
        out = archive(files)
        with open(sys.argv[1], "wb") as f:
            f.write(out)
    except (OSError, ValueError) as e:
        print(f"make_initramfs：{e}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
