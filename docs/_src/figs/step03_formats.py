#!/usr/bin/env python3
"""產生第三章的指令格式圖與立即數拼法圖（SVG 片段），印到標準輸出。

座標一起算的圖用腳本產生（不要手改幾十個座標）：位元 b 的左緣 x = X0 + (31 - b) * W。
用法：python3 docs/_src/figs/step03_formats.py formats|btype|jtype
"""
import sys

X0, W = 150, 27.5  # 位元 31 的左緣、每個位元的寬度


def bx(hi):
    return X0 + (31 - hi) * W


def field(hi, lo, y, h, label, cls, sub=None):
    x, w = bx(hi), (hi - lo + 1) * W
    cx = x + w / 2
    out = [f'<rect class="s-box {cls}" x="{x:.1f}" y="{y}" width="{w:.1f}" height="{h}" rx="3"/>']
    ty = y + h / 2 + (0 if sub else 5)
    out.append(f'<text class="s-mono" x="{cx:.1f}" y="{ty:.1f}" text-anchor="middle">{label}</text>')
    if sub:
        out.append(f'<text class="s-sm" x="{cx:.1f}" y="{ty + 16:.1f}" text-anchor="middle">{sub}</text>')
    return out


def ruler(y, fields=None):
    """在欄位的邊界上標位元編號；fields 為 None 時用 R 格式的邊界。"""
    bounds = sorted({b for f in (fields or FORMATS["R"]) for b in f[:2]}, reverse=True)
    out = []
    for b in bounds:
        x = bx(b) + W / 2
        out.append(f'<text class="s-sm" x="{x:.1f}" y="{y}" text-anchor="middle">{b}</text>')
    return out


FORMATS = {
    "R": [(31, 25, "funct7", "guest"), (24, 20, "rs2", "ref"), (19, 15, "rs1", "ref"),
          (14, 12, "funct3", "guest"), (11, 7, "rd", "ref"), (6, 0, "opcode", "tool")],
    "I": [(31, 20, "imm[11:0]", "model"), (19, 15, "rs1", "ref"), (14, 12, "funct3", "guest"),
          (11, 7, "rd", "ref"), (6, 0, "opcode", "tool")],
    "S": [(31, 25, "imm[11:5]", "model"), (24, 20, "rs2", "ref"), (19, 15, "rs1", "ref"),
          (14, 12, "funct3", "guest"), (11, 7, "imm[4:0]", "model"), (6, 0, "opcode", "tool")],
    "B": [(31, 25, "imm[12|10:5]", "model"), (24, 20, "rs2", "ref"), (19, 15, "rs1", "ref"),
          (14, 12, "funct3", "guest"), (11, 7, "imm[4:1|11]", "model"), (6, 0, "opcode", "tool")],
    "U": [(31, 12, "imm[31:12]", "model"), (11, 7, "rd", "ref"), (6, 0, "opcode", "tool")],
    "J": [(31, 12, "imm[20|10:1|11|19:12]", "model"), (11, 7, "rd", "ref"), (6, 0, "opcode", "tool")],
}
EXAMPLES = {"R": "add sub sll slt …", "I": "addi lw jalr csrrw", "S": "sb sh sw",
            "B": "beq bne blt …", "U": "lui auipc", "J": "jal"}


def formats():
    out = ['<svg viewBox="0 0 1040 400" role="img" aria-label="RV32I 的六種指令格式：R、I、S、B、U、J；'
           'opcode 永遠在最低 7 位元，rd、rs1、rs2、funct3 在各格式裡的位置固定，立即數被拆在不同位置">']
    out += ruler(24)
    y = 36
    for name, fields in FORMATS.items():
        out.append(f'<text class="s-lbl" x="20" y="{y + 26}">{name} 格式</text>')
        out.append(f'<text class="s-sm" x="20" y="{y + 44}">{EXAMPLES[name]}</text>')
        for hi, lo, label, cls in fields:
            out += field(hi, lo, y, 40, label, cls)
        y += 58
    out.append('<text class="s-sm" x="150" y="392">顏色：<tspan class="s-key">立即數</tspan>　'
               '暫存器編號（藍框）　功能碼 funct（紫框）　opcode（灰框）</text>')
    out.append("</svg>")
    return "\n".join(out)


def scramble(kind):
    if kind == "B":
        insn = [(31, 31, "12", "model"), (30, 25, "10:5", "model"), (24, 20, "rs2", "ref"),
                (19, 15, "rs1", "ref"), (14, 12, "f3", "guest"), (11, 8, "4:1", "model"),
                (7, 7, "11", "model"), (6, 0, "opcode", "tool")]
        # 指令字欄位 → 立即數的 [hi:lo]
        maps = [((31, 31), (12, 12)), ((7, 7), (11, 11)), ((30, 25), (10, 5)), ((11, 8), (4, 1))]
        top_imm, label = 12, "B 格式的立即數：13 位元，最低位永遠是 0（分支目標一定是 2 的倍數）"
    else:
        insn = [(31, 31, "20", "model"), (30, 21, "10:1", "model"), (20, 20, "11", "model"),
                (19, 12, "19:12", "model"), (11, 7, "rd", "ref"), (6, 0, "opcode", "tool")]
        maps = [((31, 31), (20, 20)), ((19, 12), (19, 12)), ((20, 20), (11, 11)), ((30, 21), (10, 1))]
        top_imm, label = 20, "J 格式的立即數：21 位元，最低位永遠是 0"
    out = [f'<svg viewBox="0 0 1040 300" role="img" aria-label="{kind} 格式立即數的拼法：'
           '指令字裡打散的幾段，各自搬到立即數的哪幾位">']
    out.append(f'<defs><marker id="a3{kind}" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" '
               'markerHeight="7" orient="auto"><path d="M0,0 L10,5 L0,10 z" fill="#8b95a3"/></marker></defs>')
    out.append('<text class="s-lbl" x="20" y="64">指令字</text>')
    out += ruler(30, insn)
    for hi, lo, lab, cls in insn:
        out += field(hi, lo, 40, 40, lab, cls)
    # 立即數那一列：位元 top_imm..0，每個位元同寬，右邊對齊到 bit 0 的位置
    iw = W * 32 / (top_imm + 1) if kind == "J" else W * 1.6
    right = bx(0) + W
    def ix(b):
        return right - (b + 1) * iw
    out.append('<text class="s-lbl" x="20" y="214">立即數</text>')
    for b in range(top_imm, -1, -1):
        cls = "model" if b > 0 else ""
        out.append(f'<rect class="s-box {cls}" x="{ix(b):.1f}" y="190" width="{iw:.1f}" height="40" rx="2"/>')
        lab = str(b) if b > 0 else "0"
        out.append(f'<text class="s-sm" x="{ix(b) + iw / 2:.1f}" y="215" text-anchor="middle">{lab}</text>')
    for (ih, il), (mh, ml) in maps:
        x1 = bx(ih) + (ih - il + 1) * W / 2
        x2 = ix(mh) + (mh - ml + 1) * iw / 2
        # 目標範圍上方畫一條括線，標出「這一段搬到立即數的這幾位」
        out.append(f'<line class="s-arrow" x1="{ix(mh) + 3:.1f}" y1="184" x2="{ix(ml) + iw - 3:.1f}" y2="184"/>')
        out.append(f'<line class="s-arrow" x1="{x1:.1f}" y1="82" x2="{x2:.1f}" y2="188" marker-end="url(#a3{kind})"/>')
    sign_x = ix(top_imm)
    out.append(f'<text class="s-key" x="{sign_x:.1f}" y="250">↑ 符號位元：符號延伸到 32 位元</text>')
    out.append(f'<text class="s-sm" x="20" y="285">{label}</text>')
    out.append("</svg>")
    return "\n".join(out)


if __name__ == "__main__":
    what = sys.argv[1]
    print(formats() if what == "formats" else scramble("B" if what == "btype" else "J"))
