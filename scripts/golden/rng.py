"""scripts/golden/rng.py — 測試向量用的固定亂數（splitmix64）。

NumPy 不保證不同版本產生同樣的亂數數列；向量檔要在任何機器上重新產生出同一個檔案，所以自己寫。
"""
MASK64 = (1 << 64) - 1


class SplitMix64:
    def __init__(self, seed):
        self.state = seed & MASK64

    def next(self):
        self.state = (self.state + 0x9E3779B97F4A7C15) & MASK64
        z = self.state
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & MASK64
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & MASK64
        return z ^ (z >> 31)

    def range(self, lo, hi):
        """[lo, hi] 裡的整數（有一點點偏差無所謂：這裡要的是覆蓋，不是統計性質）。"""
        return lo + self.next() % (hi - lo + 1)

    def unit(self):
        """[0, 1) 的 double，53 位元。"""
        return (self.next() >> 11) / float(1 << 53)
