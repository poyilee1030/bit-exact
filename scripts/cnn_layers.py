#!/usr/bin/env python3
"""scripts/cnn_layers.py — 把小 CNN 的每一層做成題目加答案的檔案（BXRL），給 Linux 驅動的自我測試用（Step 49）。

格式和隨機層的檔案相同（test/tools/dump_random_layers.cpp 的開頭），但是不需要 C++：
層紀錄從模型檔切出來，輸入是上一層的輸出，答案由 scripts/golden/ 用 NumPy 算，週期由 scripts/report_npu.py 的公式算。

用法：scripts/cnn_layers.py <輸出檔> [幾張影像，預設 1]
結束碼：0 = 寫好；2 = 用法錯誤、檔案讀不了、沒有 NumPy。
"""
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "scripts" / "golden")]


def layers(count):
    import model
    import numpy as np
    from random_layers import Layer
    from report_npu import model_costs
    raw = (ROOT / "models" / "tiny_cnn.bin").read_bytes()
    m = model.parse_model(raw)
    _, images = model.parse_images((ROOT / "models" / "test_inputs.bin").read_bytes())
    if not 1 <= count <= len(images):
        raise ValueError(f"張數要在 1–{len(images)}")
    outs = [np.asarray(o).astype(np.int8) for o, _ in model.run_model(m, images[:count])]
    records, pos = [], 32  # 模型檔的標頭 32 位元組，後面一層接一層：種類、長度 B、B 個位元組
    while pos < len(raw):
        size = 8 + struct.unpack_from("<I", raw, pos + 4)[0]
        records.append(raw[pos:pos + size])
        pos += size
    costs = model_costs(m, (8192, 8192, 8192, 256), 8)
    zps, zp = [], m["input_zp"]
    for layer in m["layers"]:
        zps.append(zp)
        zp = layer.get("out_zp", zp)
    result = []
    for i in range(count):
        x = np.asarray(images[i]).astype(np.int8)
        for k, record in enumerate(records):
            y = outs[k][i]
            h, w, c = y.shape if y.ndim == 3 else (1, 1, y.size)
            result.append(Layer(i * len(records) + k, *x.shape, zps[k], h, w, c, costs[k][1]["total"], 0, record, x.tobytes(), y.tobytes()))
            x = y.reshape(h, w, c)
    return result


def main():
    if len(sys.argv) not in (2, 3) or (len(sys.argv) == 3 and not sys.argv[2].isdigit()):
        print("用法：scripts/cnn_layers.py <輸出檔> [幾張影像]", file=sys.stderr)
        return 2
    try:
        from random_layers import save
        found = layers(int(sys.argv[2]) if len(sys.argv) == 3 else 1)
        save(sys.argv[1], found)
    except (ImportError, OSError, ValueError) as e:
        print(f"cnn_layers：{e}", file=sys.stderr)
        return 2
    print(f"{len(found)} 層，{sum(x.cycles for x in found)} 週期")
    return 0


if __name__ == "__main__":
    sys.exit(main())
