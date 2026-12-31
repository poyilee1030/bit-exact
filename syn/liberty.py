#!/usr/bin/env python3
"""syn/liberty.py — 用 SkyWater 官方的腳本，把官方的 JSON 時序資料組成 .lib（scripts/build_synth.sh 呼叫）。

用法：PYTHONPATH=<skywater-pdk>/scripts/python-skywater-pdk syn/liberty.py <元件庫目錄> <條件> -o <輸出目錄>

官方腳本 import 了 dataclasses_json，但是組 .lib 用不到它（只有列印說明才用）。放一個空的替身，就不必多裝一個套件；
也不走它的 __main__：那裡會先跑自己的 doctest，在 Python 3.12 上因為 enum 的印法不同而停下來。
"""
import sys
import types

stub = types.ModuleType("dataclasses_json")
stub.dataclass_json = lambda cls=None, **_: cls if cls else (lambda c: c)
stub.config = lambda **_: {}
sys.modules["dataclasses_json"] = stub

from skywater_pdk import liberty  # noqa: E402

sys.exit(liberty.main())
