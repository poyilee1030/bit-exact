"""tests/qemu_qtest.py — 用 qtest 協定從外面操作 QEMU（Step 43 起，Phase 11 的測試共用）。

qtest 是 QEMU 自己測試裝置的方法：不跑任何一條 RISC-V 指令，由測試程式直接讀寫位址、撥時鐘。
一行一個命令，QEMU 回一行 `OK …` 或 `FAIL …`（協定寫在 QEMU 的 docs/devel/testing/qtest.rst）。
"""
from __future__ import annotations

import json
import os
import socket
import subprocess
import tempfile
import threading
from pathlib import Path

DEFAULT_PREFIX = Path(os.environ.get("BITEXACT_QEMU", Path.home() / ".local" / "qemu"))

DEADLINE_S = 60  # 一台 QEMU 最多活多久


def escaped(path) -> str:
    """放進 -M 的路徑：QEMU 用逗號隔開選項，路徑裡的逗號要寫兩個。"""
    return str(path).replace(",", ",,")


class QemuGone(Exception):
    """QEMU 已經結束（可能正是測試要的）：之後用 wait() 看結束碼。"""


class Qtest:
    def __init__(self, *args: str, prefix: Path = DEFAULT_PREFIX, target: str = "riscv32"):
        self.tmp = tempfile.TemporaryDirectory(prefix="bitexact-qemu-")
        self.qmp_path = f"{self.tmp.name}/qmp"
        self.cmd = [str(prefix / "bin" / f"qemu-system-{target}"), "-nodefaults", "-display", "none",
                    "-accel", "qtest", "-qtest", "stdio", "-qtest-log", "none",
                    "-qmp", f"unix:{self.qmp_path},server=on,wait=off", *args]
        self.p = subprocess.Popen(self.cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                  text=True, bufsize=1)
        # QEMU 不回答時，讀取會永遠等下去：時間到就結束它，讀的那一方會得到 QemuGone。
        self.deadline = threading.Timer(DEADLINE_S, self.p.kill)
        self.deadline.daemon = True
        self.deadline.start()

        self.irq: dict[int, int] = {}  # watch_irq 之後，每一條線現在的高低

    def __enter__(self) -> "Qtest":
        return self

    def __exit__(self, *exc) -> None:
        self.deadline.cancel()
        if self.p.poll() is None:
            self.p.kill()
        self.p.communicate()
        self.tmp.cleanup()

    def reset(self) -> None:
        """整台機器重設。qtest 沒有這個命令，要走 QEMU 的管理介面（QMP，一行一個 JSON）。"""
        self.command("endianness")  # 有回答，表示 QEMU 已經開好機、QMP 的 socket 也在了
        with socket.socket(socket.AF_UNIX) as s:
            s.connect(self.qmp_path)
            f = s.makefile("rw")
            f.readline()  # 開頭的問候
            # 一次送兩個命令，再等兩個回答與 RESET 事件：事件可能排在回答前面，漏看就會永遠等下去。
            for name in ("qmp_capabilities", "system_reset"):
                f.write(json.dumps({"execute": name}) + "\n")
                f.flush()
            waiting = ["return", "return", "RESET"]
            while waiting:
                line = f.readline()
                if not line:
                    raise QemuGone("system_reset")
                reply = json.loads(line)
                if "error" in reply:
                    raise RuntimeError(f"QMP：{reply}")
                got = reply.get("event", "return")
                if got in waiting:
                    waiting.remove(got)
        self.command("endianness")  # 重設時中斷線的變化寫在這條管線上，讀進來才算數

    def qmp(self, execute: str, **arguments) -> dict:
        """一個 QMP 命令的回答（{"return": …} 或 {"error": …}）。"""
        self.command("endianness")
        with socket.socket(socket.AF_UNIX) as s:
            s.connect(self.qmp_path)
            f = s.makefile("rw")
            f.readline()
            for m in ({"execute": "qmp_capabilities"}, {"execute": execute, "arguments": arguments}):
                f.write(json.dumps(m) + "\n")
                f.flush()
                while "event" in (reply := json.loads(f.readline())):
                    pass
            return reply

    def command(self, line: str) -> list[str]:
        try:
            self.p.stdin.write(line + "\n")
            self.p.stdin.flush()
        except (BrokenPipeError, ValueError):
            raise QemuGone(line) from None
        while True:
            reply = self.p.stdout.readline()
            if not reply:
                raise QemuGone(line)
            word, *rest = reply.split()
            if word == "OK":
                return rest
            if word != "IRQ":
                raise RuntimeError(f"qtest：{line!r} → {reply.strip()!r}")
            # 中斷線變了：「IRQ raise 0」「IRQ lower 0」。排在造成它的那個命令的回答前面。
            self.irq[int(rest[1])] = int(rest[0] == "raise")

    def watch_irq(self, path: str, name: str) -> None:
        """從現在起記住這個裝置的輸出線；線的變化記在 self.irq。攔下來之後就不會再送到核心。"""
        self.command(f"irq_intercept_out {path} {name}")

    def write(self, addr: int, value: int, size: int = 4) -> None:
        self.command(f"write{'bwlq'[(1, 2, 4, 8).index(size)]} {addr:#x} {value:#x}")

    def read(self, addr: int, size: int = 4) -> int:
        return int(self.command(f"read{'bwlq'[(1, 2, 4, 8).index(size)]} {addr:#x}")[0], 16)

    def wait(self, timeout: float = 10) -> tuple[int, str]:
        """等 QEMU 自己結束，回傳（結束碼、stderr）。"""
        _, err = self.p.communicate(timeout=timeout)
        return self.p.returncode, err
