"""scripts/golden/model.py — 模型檔（BXNN）、測試影像（BXIN）、逐層傾印（BXDP）的 Python 讀寫，與整個模型的推論。

格式見 docs/model-format.md。這一份和 C++ 的 src/npu/model.cpp 各自照文件寫，不共用程式碼：
兩邊讀同一個檔案、跑出同樣的每一層，才算格式和推論都對。

模型在 Python 裡是一個 dict：
  {"input_shape": (H, W, C), "input_scale": float, "input_zp": int, "layers": [層, ...]}
每一層也是 dict，"type" 是 conv2d / depthwise_conv2d / max_pool / avg_pool / relu / fully_connected，
其他欄位見 pack_model。
"""
import struct

import numpy as np

import conv
import layers

TYPES = {1: "conv2d", 2: "depthwise_conv2d", 3: "max_pool", 4: "avg_pool", 5: "relu", 6: "fully_connected"}
CODES = {v: k for k, v in TYPES.items()}
PADDING = {0: "valid", 1: "same"}


# ---------- 寫 ----------

def _per_channel(L):
    out = b""
    for m, s, b in zip(L["m"], L["s"], L["bias"]):
        out += struct.pack("<iii", int(m), int(s), int(b))
    return out


def _weights(w):
    w = np.asarray(w, dtype=np.int64)
    if w.min() < -127 or w.max() > 127:
        raise ValueError("權重要在 -127..127")
    return w.astype(np.int8).tobytes()  # NumPy 的 C 順序就是 OHWI／[C_out, K]


def _layer_body(L):
    t = L["type"]
    if t in ("conv2d", "depthwise_conv2d"):
        w = np.asarray(L["weights"])
        if t == "conv2d":
            cout, fh, fw, cin = w.shape
            k = cout
        else:
            _, fh, fw, cout = w.shape
            k = L["depth_multiplier"]
            cin = cout // k
        head = struct.pack("<10i", fh, fw, cin, k, L["stride"][0], L["stride"][1], CODES_PAD[L["padding"]],
                           L["act"][0], L["act"][1], L["out_zp"])
        return head + struct.pack("<f", L["out_scale"]) + _per_channel(L) + _weights(w)
    if t in ("max_pool", "avg_pool"):
        return struct.pack("<7i", L["filter"][0], L["filter"][1], L["stride"][0], L["stride"][1],
                           CODES_PAD[L["padding"]], L["act"][0], L["act"][1])
    if t == "relu":
        return b""
    if t == "fully_connected":
        w = np.asarray(L["weights"])
        cout, k = w.shape
        head = struct.pack("<5i", k, cout, L["act"][0], L["act"][1], L["out_zp"])
        return head + struct.pack("<f", L["out_scale"]) + _per_channel(L) + _weights(w)
    raise ValueError(f"不認得的層：{t}")


CODES_PAD = {v: k for k, v in PADDING.items()}


def pack_model(m):
    h, w, c = m["input_shape"]
    out = b"BXNN" + struct.pack("<IIiiifi", 1, len(m["layers"]), h, w, c, m["input_scale"], m["input_zp"])
    for L in m["layers"]:
        body = _layer_body(L)
        out += struct.pack("<II", CODES[L["type"]], len(body)) + body
    return out


def pack_images(images, labels):
    """images：[N, H, W, C] 的 int8 值；labels：每張的答案（0–255）。"""
    images = np.asarray(images, dtype=np.int64)
    n, h, w, c = images.shape
    out = b"BXIN" + struct.pack("<IIiii", 1, n, h, w, c)
    for lab, img in zip(labels, images):
        out += bytes([lab]) + img.astype(np.int8).tobytes()
    return out


# ---------- 讀 ----------

def _dims_ok(*vals):
    """和 C++ 一樣：每一維 1–1024（先檢查再相乘）。"""
    return all(1 <= v <= 1024 for v in vals)


def _padding(code, i):
    if code not in PADDING:
        raise ValueError(f"第 {i} 層：padding 要是 0（VALID）或 1（SAME）")
    return PADDING[code]


class _Reader:
    def __init__(self, b, pos=0, end=None):
        self.b, self.pos, self.end = b, pos, len(b) if end is None else end

    def take(self, n, what):
        if self.end - self.pos < n:
            raise ValueError(f"檔案被截斷：讀不到{what}")
        piece = self.b[self.pos:self.pos + n]
        self.pos += n
        return piece

    def unpack(self, fmt, what):
        return struct.unpack(fmt, self.take(struct.calcsize(fmt), what))

    def int8(self, n, what):
        return np.frombuffer(self.take(n, what), dtype=np.int8).astype(np.int64)


def _read_per_channel(r, L, cout):
    vals = np.array(r.unpack(f"<{3 * cout}i", "每個通道的乘數、位移、bias"), dtype=np.int64).reshape(cout, 3)
    L["m"], L["s"], L["bias"] = vals[:, 0].tolist(), vals[:, 1].tolist(), vals[:, 2].tolist()


def parse_model(b):
    if len(b) < 4 or b[:4] != b"BXNN":
        raise ValueError("魔術字不是 BXNN：不是模型檔")
    r = _Reader(b, 4)
    version, count, h, w, c, scale, zp = r.unpack("<IIiiifi", "檔頭")
    if version != 1:
        raise ValueError("版本不是 1")
    if not 1 <= count <= 64:
        raise ValueError("層數要在 1–64")
    if not _dims_ok(h, w, c):
        raise ValueError("輸入形狀的每一維要在 1–1024")
    m = {"input_shape": (h, w, c), "input_scale": scale, "input_zp": zp, "layers": []}
    for i in range(count):
        code, size = r.unpack("<II", "層的種類與位元組數")
        if code not in TYPES:
            raise ValueError(f"第 {i} 層：不認得的層（種類 {code}）")
        body = _Reader(b, r.pos, min(r.pos + size, len(b)))
        if r.end - r.pos < size:
            raise ValueError(f"檔案被截斷：第 {i} 層的內容不完整")
        L = {"type": TYPES[code]}
        t = L["type"]
        if t in ("conv2d", "depthwise_conv2d"):
            fh, fw, cin, k, sh, sw, pad, amin, amax, ozp = body.unpack("<10i", "卷積的參數")
            if not _dims_ok(fh, fw, cin, k):
                raise ValueError(f"第 {i} 層：維度要在 1–1024")
            cout = cin * k if t == "depthwise_conv2d" else k
            want = 44 + 12 * cout + fh * fw * (cout if t == "depthwise_conv2d" else cout * cin)
            if want != size:
                raise ValueError(f"第 {i} 層：位元組數是 {size}，依內容應該是 {want}")
            L.update(stride=(sh, sw), padding=_padding(pad, i), act=(amin, amax), out_zp=ozp)
            (L["out_scale"],) = body.unpack("<f", "輸出 scale")
            _read_per_channel(body, L, cout)
            if t == "conv2d":
                L["weights"] = body.int8(cout * fh * fw * cin, "權重").reshape(cout, fh, fw, cin)
            else:
                L["depth_multiplier"] = k
                L["weights"] = body.int8(fh * fw * cout, "權重").reshape(1, fh, fw, cout)
        elif t in ("max_pool", "avg_pool"):
            if size != 28:
                raise ValueError(f"第 {i} 層：位元組數是 {size}，依內容應該是 28")
            fh, fw, sh, sw, pad, amin, amax = body.unpack("<7i", "池化的參數")
            if not _dims_ok(fh, fw, sh, sw):
                raise ValueError(f"第 {i} 層：濾波器與 stride 要在 1–1024")
            L.update(filter=(fh, fw), stride=(sh, sw), padding=_padding(pad, i), act=(amin, amax))
        elif t == "relu":
            if size != 0:
                raise ValueError(f"第 {i} 層：位元組數是 {size}，依內容應該是 0")
        else:
            k, cout, amin, amax, ozp = body.unpack("<5i", "全連接的參數")
            if not (1 <= k <= 1 << 20 and _dims_ok(cout)):
                raise ValueError(f"第 {i} 層：K、C_out 超出範圍")
            want = 24 + 12 * cout + cout * k
            if want != size:
                raise ValueError(f"第 {i} 層：位元組數是 {size}，依內容應該是 {want}")
            L.update(act=(amin, amax), out_zp=ozp)
            (L["out_scale"],) = body.unpack("<f", "輸出 scale")
            _read_per_channel(body, L, cout)
            L["weights"] = body.int8(cout * k, "權重").reshape(cout, k)
        r.pos += size
        m["layers"].append(L)
    if r.pos != len(b):
        raise ValueError(f"檔案最後有 {len(b) - r.pos} 個多餘的位元組")
    return m


def parse_images(b):
    if len(b) < 4 or b[:4] != b"BXIN":
        raise ValueError("魔術字不是 BXIN：不是測試影像檔")
    r = _Reader(b, 4)
    version, n, h, w, c = r.unpack("<IIiii", "檔頭")
    if version != 1:
        raise ValueError("版本不是 1")
    if not _dims_ok(h, w, c):
        raise ValueError("形狀的每一維要在 1–1024")
    if len(b) - r.pos != n * (1 + h * w * c):
        raise ValueError("檔案大小和張數對不上（截斷或有多餘的位元組）")
    labels, imgs = [], []
    for _ in range(n):
        labels.append(r.take(1, "答案")[0])
        imgs.append(r.int8(h * w * c, "影像").reshape(h, w, c))
    return labels, np.array(imgs, dtype=np.int64).reshape(n, h, w, c)


def parse_dump(b):
    """回傳 dump[影像][層] = (輸出 [N, H, W, C], 累加器或 None)。"""
    if len(b) < 4 or b[:4] != b"BXDP":
        raise ValueError("魔術字不是 BXDP：不是逐層傾印檔")
    r = _Reader(b, 4)
    version, n, nl = r.unpack("<III", "檔頭")
    if version != 1:
        raise ValueError("版本不是 1")
    dump = []
    for _ in range(n):
        per = []
        for _ in range(nl):
            *shape, has_acc = r.unpack("<iiiiB", "形狀")
            if min(shape) < 1:
                raise ValueError("形狀的每一維要 ≥ 1")
            count = int(np.prod(shape))
            out = r.int8(count, "輸出").reshape(shape)
            acc = None
            if has_acc:
                acc = np.array(r.unpack(f"<{count}i", "累加器"), dtype=np.int64).reshape(shape)
            per.append((out, acc))
        dump.append(per)
    if r.pos != len(b):
        raise ValueError(f"檔案最後有 {len(b) - r.pos} 個多餘的位元組")
    return dump


# ---------- 推論 ----------

def run_model(m, x):
    """x：[N, H, W, C] 的 int8 值。回傳每一層的 (輸出, 累加器或 None)。zero point 沿著層傳下去。"""
    cur = np.asarray(x, dtype=np.int64)
    zp = m["input_zp"]
    outs = []
    for L in m["layers"]:
        t = L["type"]
        acc = None
        if t == "conv2d":
            cur, acc = conv.conv2d(cur, L["weights"], L["bias"], *L["stride"], L["padding"], zp, L["out_zp"],
                                   L["m"], L["s"], *L["act"])
        elif t == "depthwise_conv2d":
            cur, acc = conv.depthwise_conv2d(cur, L["weights"], L["bias"], *L["stride"], L["padding"],
                                             L["depth_multiplier"], zp, L["out_zp"], L["m"], L["s"], *L["act"])
        elif t == "max_pool":
            cur = layers.max_pool(cur, *L["filter"], *L["stride"], L["padding"], *L["act"])
        elif t == "avg_pool":
            cur = layers.avg_pool(cur, *L["filter"], *L["stride"], L["padding"], *L["act"])
        elif t == "relu":
            cur = layers.relu(cur, zp)
        else:
            cur, acc = layers.fully_connected(cur, L["weights"], L["bias"], zp, L["out_zp"], L["m"], L["s"],
                                              *L["act"])
        if "out_zp" in L:
            zp = L["out_zp"]
        outs.append((cur, acc))
    return outs
