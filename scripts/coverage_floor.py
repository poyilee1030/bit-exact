"""scripts/coverage_floor.py — 覆蓋率的下限（Step 30）：spec/coverage_floor.toml 的一張表，和這次量到的比。

isa_coverage.py 與 rtl_coverage.py 用它。下限是「碰到幾個」，不是百分比：把分母縮小不能讓它過關。
"""
import tomllib
from pathlib import Path


class FloorError(Exception):
    pass


def check(path, table, got):
    """got：名字 → 這次碰到幾個。回傳 (有沒有低於下限, 要印的行)。下限檔裡的名字這次沒量到也算錯：不然下限形同沒有。"""
    try:
        floors = tomllib.loads(Path(path).read_text(encoding="utf-8"))[table]
    except (OSError, tomllib.TOMLDecodeError) as e:
        raise FloorError(f"{path}：{e}") from None
    except KeyError:
        raise FloorError(f"{path}：沒有 [{table}]") from None
    if missing := [n for n in floors if n not in got]:
        raise FloorError(f"{path}：[{table}] 的 {'、'.join(missing)} 這次沒有量")
    low, lines = False, []
    for name, floor in floors.items():
        if got[name] < floor:
            low = True
            lines.append(f"低於下限：{name}：{floor} → {got[name]}（少了 {floor - got[name]} 個；{Path(path).name}）")
        elif got[name] > floor:
            lines.append(f"{name}：{floor} → {got[name]}，可以把下限調高（{Path(path).name}）")
    return low, lines or [f"都在下限以上（{Path(path).name}）"]
