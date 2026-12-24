# CPU 五級管線的時序規格

版本 1.1（Step 34，2026-12-24；變更見第 9 節）。這份規格是本 repo 自己定的：不是 RISC-V 規格的一部分（RISC-V 只規定結果，不規定要幾個週期），也不是照抄哪一顆真的晶片。

標準和 `docs/npu-spec.md` 一樣：兩個人各照這份寫一個模型，每一條指令在每一個週期的位置都要相同。

## 1. 範圍

- 循序、一次一條（in-order、single-issue）的五級管線：IF、ID、EX、MEM、WB。
- 指令記憶體與資料記憶體固定 1 個週期，沒有快取。
- 只規定時間。暫存器、記憶體、CSR 的值由功能模型決定，和 Spike 的比對不受影響。
- 週期從 1 開始數；程式的第一條指令在週期 1 進 IF。總週期 = 最後一條指令在 WB 的那個週期。

## 2. 五級

| 級 | 做什麼 | 佔幾個週期 |
|---|---|---|
| IF | 用 PC 抓指令 | 1，前面停住時留在原地 |
| ID | 解碼、讀暫存器 | 1，等值的時候留在原地 |
| EX | 運算、算位址、決定分支 | 1；乘法 `mul`、除法 `div` 個週期（第 6 節） |
| MEM | 讀寫資料記憶體 | 1 |
| WB | 寫回暫存器 | 1 |

一級同時只放一條指令。前面那條離開的同一個週期，後面那條可以進來。停下來的只有 IF、ID、EX；MEM、WB 永遠往前走。

**暫存器檔**：前半個週期寫、後半個週期讀。一條指令在 WB 寫的值，同一個週期在 ID 的指令讀得到。

## 3. 指令的分類

| 類別 | 指令 | 讀 | 寫 |
|---|---|---|---|
| 一般 | `add`…`and`（R 格式）、`slli`… | rs1、rs2（立即數的只有 rs1） | rd |
| 一般 | `lui`、`auipc` | 不讀 | rd |
| 一般 | `fence` | 不讀 | 不寫 |
| 乘除 | `mul`、`mulh`、`mulhsu`、`mulhu`；`div`、`divu`、`rem`、`remu` | rs1、rs2 | rd |
| 載入 | `lb`、`lh`、`lw`、`lbu`、`lhu` | rs1 | rd |
| 儲存 | `sb`、`sh`、`sw` | rs1、rs2 | 不寫 |
| 跳躍 | `beq`…`bgeu` | rs1、rs2 | 不寫 |
| 跳躍 | `jal`；`jalr` | 不讀；rs1 | rd |
| 排空 | 六條 CSR 指令、`mret`、`wfi`、`fence.i`，以及發生例外的指令、進中斷 | （見 4.5） | — |

讀寫 `x0` 不算相依。

## 4. 什麼時候停

### 4.1 等值：沒有 forwarding

來源要等寫它的那條指令到 WB，在 ID 才讀得到。所以相隔 1 條等 2 個週期、相隔 2 條等 1 個、相隔 3 條以上不等。

### 4.2 等值：有 forwarding

EX 開始時，來源可以直接從 EX／MEM 或 MEM／WB 之間的管線暫存器拿：

- 運算的結果，EX 結束就有：下一條不用等。
- 載入的值，MEM 結束才有：緊接著的一條要等 1 個週期（load-use）。
- 儲存要存的資料也在 EX 開始時要，沒有往 MEM 的 forwarding。所以 `lw` 後面接存同一個暫存器的 `sw`，照樣等 1 個週期。
- 兩條路徑都有同一個暫存器時，拿比較新的那一條（離得近的）。

等的時候停在 ID，後面的 IF 一起停，EX 收到一個空格（bubble）。

### 4.3 多週期運算

乘除法佔住 EX 好幾個週期，後面的指令不管相不相依都過不去。結果在最後一個週期結束時才有。

### 4.4 跳躍

- 跳不跳、跳去哪，在 EX 的那個週期結束時決定。
- 不預測：一直照 PC + 4 往下抓。沒有跳就不用付代價。跳了，已經在 ID、IF 的 2 條作廢，下一個週期（跳躍指令在 MEM 時）才從目標抓。
- `jal`、`jalr` 也一樣，在 EX 才從目標抓。
- 看的是「下一條是不是 PC + 4」：目標剛好就是下一條時，已經抓進來的是對的，不作廢。
- 作廢的指令不寫任何東西，也不影響別人的時間。

這一節說的是不預測（`predictor = none`，預設）。有預測時照 4.6。

### 4.5 排空

CSR 指令、`mret`、`wfi`、`fence.i` 會改變後面指令的意思（中斷開關、從哪裡抓指令、指令記憶體的內容）。這裡用最簡單的作法：

- 在 ID 等到前面的指令全部寫回，才進 EX。
- 寫回之後的下一個週期，下一條指令才進 IF。

**例外**：發生例外的那條指令照「排空」走完管線，但是不退休（不寫任何東西）；它寫回之後的下一個週期，trap 處理程式的第一條進 IF。**中斷**：當成在被打斷的指令之前插進一條發生例外的指令，時間相同。

`wfi` 停住的那幾步（Step 35）沒有指令，不算進這裡的週期；醒來退休時，它是一條普通的排空指令。

### 4.6 分支預測

只有跳躍指令（分支、`jal`、`jalr`）查表。每一條進 IF 的時候猜一次，得到兩個位址：IF 接著抓哪裡（`at_if`），到 ID 之後改抓哪裡（`at_id`，沒有要改就相同）。真的下一條是 `next`：

| 情況 | 代價 | 下一條最早進 IF 的週期 |
|---|---|---|
| `next = at_id = at_if` | 0 | 這一條進 ID 的週期（和一般指令相同） |
| `next = at_id ≠ at_if` | 最多作廢 1 條 | 這一條第一次進 ID 的下一個週期 |
| `next ≠ at_id` | 作廢 2 條 | 這一條進 MEM 的週期（同 4.4） |

中間那一種：目標在 ID 的第一個週期就算好，不等這一條離開 ID。它如果正好停在 ID，那 1 個週期就藏在停頓裡。

三種作法：

| | `at_if` | `at_id` |
|---|---|---|
| `none` | PC + 4 | PC + 4 |
| `bht` | PC + 4 | 猜跳就是 PC + 立即數，否則 PC + 4。`jal` 一定猜跳；`jalr` 的目標在暫存器裡，一律 PC + 4 |
| `btb` | BTB 查到而且猜跳，就是表裡的目標；否則 PC + 4 | 同 `at_if` |

- **BHT**：256 個 2 位元飽和計數器，用 PC 的 [9:2] 選，沒有 tag。0、1 猜不跳，2、3 猜跳；初值 1。只有條件分支用它。
- **BTB**：64 格，用 PC 的 [7:2] 選，每格記完整的 PC 與目標；PC 不同就是沒查到。條件分支查到之後還要看 BHT；`jal`、`jalr` 查到就猜跳。
- **更新**：在 EX 的那個週期結束時寫表，下一個週期起才進 IF 的看得到。BHT 照「跳了沒有」加一或減一；BTB 只在真的跳了的時候寫（撞到就蓋掉）。跳到 PC + 4 當成沒有跳。
  （只有猜錯的更新會改變下一次的答案，而猜錯之後最早也是下一個週期才進 IF。所以晚一個週期寫會不同，早寫不會。）
- 作廢的指令不查表、不改表。

### 4.7 兩個原因同時發生

取最晚的那一個，不相加：等值的 1 個週期和作廢的 2 個週期如果重疊，總共只多 2 個。前後發生的（先等載入，再決定跳躍）才相加。

## 5. 公式

不用一個週期一個週期走，每一條指令進 EX 的週期可以直接算。對第 i 條（含發生例外的），設上一條進 ID、EX、MEM、WB 的週期是 `ID'`、`EX'`、`MEM'`、`WB'`：

```text
空出來 = MEM'                                 （第一條：3）
走得到 = 重抓的週期 + 2                         （上一條之後要重抓；否則同「空出來」）
拿得到 = 來源裡最晚的 可用週期                    （沒有來源：0）
排空完 = WB' + 1                               （這一條是排空的；否則 0）

EX  = max(空出來, 走得到, 拿得到, 排空完)
MEM = EX + 佔住 EX 的週期
WB  = MEM + 1
IF  = 重抓的週期                       （上一條之後要重抓；第一條：1；否則 ID'）
ID  = max(IF + 1, EX')                  （上一條離開 ID 的同一個週期才進得去）

重抓的週期 = WB + 1（這一條是排空的）、MEM（猜錯；不預測時就是跳了）、ID + 1（到 ID 才知道目標）
可用週期（這一條寫的 rd）= WB + 1（沒有 forwarding）、MEM（有）、MEM + 1（有，而且是載入）
```

總週期 = 最後一條的 WB。

**每一個多出來的週期算在誰頭上**：

```text
總週期 = 退休幾條 + 4 + 資料 + 控制 + 排空 + 多週期

控制、排空：max(0, 走得到 − 空出來)   （猜錯：2；到 ID 才知道：最多 1；上一條是排空的：4）
資料、排空：EX − max(空出來, 走得到)   （這一條是排空的就算排空，否則算資料）
多週期：佔住 EX 的週期 − 1
排空：發生例外的指令自己佔的 1 個週期
```

同時發生時先算重抓的，剩下的才算等值：所以不會加兩次，而且一定加得回總週期。

CPI = 總週期 ÷ 退休幾條。

## 6. 參數

| 名字 | 預設 | 意思 |
|---|---|---|
| `forwarding` | 開 | 4.2；關掉是 4.1 |
| `mul` | 3 | 乘法佔住 EX 幾個週期（四條都一樣） |
| `div` | 34 | 除法與餘數（四條都一樣，和數值無關） |
| `predictor` | `none` | 4.6；`bht`、`btb` |

`mul`、`div` 是這個專案選的數字，不是量哪一顆晶片得到的：34 大約是「一個週期算一個位元，加上頭尾」。

## 7. 手畫的例子

例子檔是 `test/vectors/pipeline_cases.txt`；下面的圖由 `scripts/pipeline_cases.py --write` 從它畫出來，同一支腳本也用第 5 節的公式把每一格重算一次。停著的時候，那一級的名字會重複。

<!-- PIPELINE_CASES_START -->

**例子 1　`no_dependency`**（有沒有 forwarding 都一樣）：誰都不等誰：N 條要 N + 4 個週期。

```text
                1    2    3    4    5    6    7    8
addi x1, x0, 1  IF   ID   EX   MEM  WB
addi x2, x0, 2       IF   ID   EX   MEM  WB
addi x3, x0, 3            IF   ID   EX   MEM  WB
addi x4, x0, 4                 IF   ID   EX   MEM  WB
總週期 8 = 4 + 4
```

**例子 2　`not_a_dependency`**（有沒有 forwarding 都一樣）：寫 x0 不算；lui 沒有來源暫存器（指令字裡剛好像 rs1 = x2 的那幾個位元是立即數）。

```text
                1    2    3    4    5    6    7    8
addi x0, x0, 1  IF   ID   EX   MEM  WB
add x1, x0, x0       IF   ID   EX   MEM  WB
addi x2, x0, 1            IF   ID   EX   MEM  WB
lui x3, 0x10                   IF   ID   EX   MEM  WB
總週期 8 = 4 + 4
```

**例子 3　`distance_1_2_3`**（沒有 forwarding）：沒有 forwarding：相隔 1 條等 2 個週期、相隔 2 條等 1 個、相隔 3 條不用等。

```text
                1    2    3    4    5    6    7    8    9    10   11   12   13   14
addi x1, x0, 1  IF   ID   EX   MEM  WB
add x2, x1, x1       IF   ID   ID   ID   EX   MEM  WB
addi x5, x0, 5            IF   IF   IF   ID   EX   MEM  WB
add x6, x2, x2                           IF   ID   ID   EX   MEM  WB
addi x7, x0, 7                                IF   IF   ID   EX   MEM  WB
addi x8, x0, 8                                          IF   ID   EX   MEM  WB
add x9, x6, x6                                               IF   ID   EX   MEM  WB
總週期 14 = 7 + 4 + 資料 3
```

**例子 4　`distance_1_2_3_forwarded`**（有 forwarding）：同一支程式，打開 forwarding：一個週期都不用等。

```text
                1    2    3    4    5    6    7    8    9    10   11
addi x1, x0, 1  IF   ID   EX   MEM  WB
add x2, x1, x1       IF   ID   EX   MEM  WB
addi x5, x0, 5            IF   ID   EX   MEM  WB
add x6, x2, x2                 IF   ID   EX   MEM  WB
addi x7, x0, 7                      IF   ID   EX   MEM  WB
addi x8, x0, 8                           IF   ID   EX   MEM  WB
add x9, x6, x6                                IF   ID   EX   MEM  WB
總週期 11 = 7 + 4
```

**例子 5　`load_use`**（有 forwarding）：載入的值 MEM 結束才有：緊接著用的要等 1 個週期，再下一條不用。

```text
                1    2    3    4    5    6    7    8
lw x1, 0(x2)    IF   ID   EX   MEM  WB
add x3, x1, x4       IF   ID   ID   EX   MEM  WB
add x5, x1, x1            IF   IF   ID   EX   MEM  WB
總週期 8 = 3 + 4 + 資料 1
```

**例子 6　`load_store`**（有 forwarding）：存的資料也在 EX 開始時要：lw 後面接 sw 照樣等 1 個；算出來的值接 sw 不用等。

```text
                1    2    3    4    5    6    7    8    9
lw x1, 0(x2)    IF   ID   EX   MEM  WB
sw x1, 4(x2)         IF   ID   ID   EX   MEM  WB
addi x3, x0, 3            IF   IF   ID   EX   MEM  WB
sw x3, 8(x2)                        IF   ID   EX   MEM  WB
總週期 9 = 4 + 4 + 資料 1
```

**例子 7　`newest_writer`**（有 forwarding）：兩條都寫 x1，要等的是比較新的那一條（載入）。

```text
                1    2    3    4    5    6    7    8
addi x1, x0, 1  IF   ID   EX   MEM  WB
lw x1, 0(x3)         IF   ID   EX   MEM  WB
add x2, x1, x1            IF   ID   ID   EX   MEM  WB
總週期 8 = 3 + 4 + 資料 1
```

**例子 8　`branch`**（有沒有 forwarding 都一樣）：沒有跳：不用付代價；跳了：已經抓進來的 2 條作廢，第 6 個週期才抓到對的。

```text
                        1    2    3    4    5    6    7    8    9    10
bne x0, x0, 0x8000000c  IF   ID   EX   MEM  WB
addi x1, x0, 1               IF   ID   EX   MEM  WB
beq x0, x0, 0x80000014            IF   ID   EX   MEM  WB
addi x2, x0, 2                                   IF   ID   EX   MEM  WB
總週期 10 = 4 + 4 + 控制 2
```

**例子 9　`load_branch`**（有 forwarding）：分支先等載入 1 個週期，決定要跳之後再作廢 2 條：前後兩件事，相加。

```text
                        1    2    3    4    5    6    7    8    9    10
lw x1, 0(x2)            IF   ID   EX   MEM  WB
beq x1, x1, 0x8000000c       IF   ID   ID   EX   MEM  WB
addi x3, x0, 3                                   IF   ID   EX   MEM  WB
總週期 10 = 3 + 4 + 資料 1 + 控制 2
```

**例子 10　`jump_hides_dependency`**（沒有 forwarding）：相隔 2 條本來要等 1 個週期，但作廢的那 2 個週期裡值已經寫回：同時發生的只算一次。

```text
                    1    2    3    4    5    6    7    8    9
addi x1, x0, 1      IF   ID   EX   MEM  WB
jal x0, 0x8000000c       IF   ID   EX   MEM  WB
add x2, x1, x1                          IF   ID   EX   MEM  WB
總週期 9 = 3 + 4 + 控制 2
```

**例子 11　`jump_to_next`**（有沒有 forwarding 都一樣）：目標就是下一條：已經抓進來的那條剛好是對的，不用作廢。

```text
                    1    2    3    4    5    6
jal x1, 0x80000004  IF   ID   EX   MEM  WB
addi x2, x0, 1           IF   ID   EX   MEM  WB
總週期 6 = 2 + 4
```

**例子 12　`loop_bht`**（有 forwarding、BHT）：迴圈四圈，只有 BHT：第一次還不認得（錯，2 個），中間猜對但到 ID 才知道去哪（各 1 個），離開時錯（2 個）。

```text
                        1    2    3    4    5    6    7    8    9    10   11   12   13   14   15   16   17   18   19
addi x1, x1, -1         IF   ID   EX   MEM  WB
bne x1, x0, 0x80000000       IF   ID   EX   MEM  WB
addi x1, x1, -1                             IF   ID   EX   MEM  WB
bne x1, x0, 0x80000000                           IF   ID   EX   MEM  WB
addi x1, x1, -1                                            IF   ID   EX   MEM  WB
bne x1, x0, 0x80000000                                          IF   ID   EX   MEM  WB
addi x1, x1, -1                                                           IF   ID   EX   MEM  WB
bne x1, x0, 0x80000000                                                         IF   ID   EX   MEM  WB
addi x2, x0, 2                                                                                IF   ID   EX   MEM  WB
總週期 19 = 9 + 4 + 控制 6
```

**例子 13　`loop_btb`**（有 forwarding、BHT 加 BTB）：同一個迴圈，加上 BTB：中間兩次在 IF 就知道去哪，一個週期都不丟。

```text
                        1    2    3    4    5    6    7    8    9    10   11   12   13   14   15   16   17
addi x1, x1, -1         IF   ID   EX   MEM  WB
bne x1, x0, 0x80000000       IF   ID   EX   MEM  WB
addi x1, x1, -1                             IF   ID   EX   MEM  WB
bne x1, x0, 0x80000000                           IF   ID   EX   MEM  WB
addi x1, x1, -1                                       IF   ID   EX   MEM  WB
bne x1, x0, 0x80000000                                     IF   ID   EX   MEM  WB
addi x1, x1, -1                                                 IF   ID   EX   MEM  WB
bne x1, x0, 0x80000000                                               IF   ID   EX   MEM  WB
addi x2, x0, 2                                                                      IF   ID   EX   MEM  WB
總週期 17 = 9 + 4 + 控制 4
```

**例子 14　`jump_while_waiting`**（有 forwarding、BHT、乘法 3 個週期）：jal 在 ID 等乘法時就改抓目標了：那 1 個週期藏在等待裡，不另外付。

```text
                    1    2    3    4    5    6    7    8    9
mul x1, x2, x3      IF   ID   EX   EX   EX   MEM  WB
jal x0, 0x8000000c       IF   ID   ID   ID   EX   MEM  WB
addi x4, x0, 1                     IF   IF   ID   EX   MEM  WB
總週期 9 = 3 + 4 + 多週期 2
```

**例子 15　`multiply`**（有 forwarding、乘法 3 個週期）：乘法佔住 EX 三個週期：後面不相依的也過不去。

```text
                1    2    3    4    5    6    7    8    9
mul x1, x2, x3  IF   ID   EX   EX   EX   MEM  WB
addi x4, x0, 1       IF   ID   ID   ID   EX   MEM  WB
add x5, x1, x4            IF   IF   IF   ID   EX   MEM  WB
總週期 9 = 3 + 4 + 多週期 2
```

**例子 16　`multiply_then_wait`**（沒有 forwarding、乘法 3 個週期）：先是乘法佔住 EX 2 個週期，再等它寫回 2 個週期：前後兩件事，相加。

```text
                1    2    3    4    5    6    7    8    9    10
mul x1, x2, x3  IF   ID   EX   EX   EX   MEM  WB
add x5, x1, x1       IF   ID   ID   ID   ID   ID   EX   MEM  WB
總週期 10 = 2 + 4 + 資料 2 + 多週期 2
```

**例子 17　`divide`**（有 forwarding、除法 5 個週期）：除法也一樣，只是更久（這裡設 5 個週期才畫得下，預設是 34）；結果在最後一個週期結束時才有。

```text
                1    2    3    4    5    6    7    8    9    10
div x1, x2, x3  IF   ID   EX   EX   EX   EX   EX   MEM  WB
add x4, x1, x1       IF   ID   ID   ID   ID   ID   EX   MEM  WB
總週期 10 = 2 + 4 + 多週期 4
```

**例子 18　`csr_drains`**（有沒有 forwarding 都一樣）：CSR 指令：等前面全部寫回才進 EX，下一條等它寫回之後才開始抓。

```text
                        1    2    3    4    5    6    7    8    9    10   11   12   13
addi x1, x0, 8          IF   ID   EX   MEM  WB
csrrw x2, mscratch, x1       IF   ID   ID   ID   EX   MEM  WB
add x3, x2, x2                                                  IF   ID   EX   MEM  WB
總週期 13 = 3 + 4 + 排空 6
```

**例子 19　`trap`**（有沒有 forwarding 都一樣）：ecall 自己走完管線但不退休，它佔的那 1 個週期也算在排空裡。

```text
                1    2    3    4    5    6    7    8    9    10   11   12   13
addi x1, x0, 1  IF   ID   EX   MEM  WB
ecall                IF   ID   ID   ID   EX   MEM  WB
addi x5, x0, 5                                          IF   ID   EX   MEM  WB
總週期 13 = 2 + 4 + 排空 7
```

<!-- PIPELINE_CASES_END -->

## 8. 和課本、和真的晶片不同的地方

| 這份規格 | 常見的另一種 |
|---|---|
| 分支在 EX 決定，作廢 2 條 | 課本後半常搬到 ID，作廢 1 條，但是要多一組比較器和往 ID 的 forwarding |
| `sw` 的資料在 EX 就要 | 多一條往 MEM 的 forwarding，`lw` 接 `sw` 就不用等 |
| CSR、例外一律排空 | 真的核心會讓大部分 CSR 照走，只在會影響後面的時候清空 |
| 記憶體固定 1 個週期 | 真的有快取，沒中要等幾十到幾百個週期 |
| 除法固定 34 個週期 | 很多設計看數值提早結束 |
| `wfi` 停住的時間不算 | 真的核心那段時間時脈照走（或關掉省電），`mcycle` 怎麼算由實作決定 |
| `jalr` 用 BTB 猜「和上次一樣」 | 副程式的返回通常另外有一個堆疊（return address stack） |
| 作廢的指令不影響表 | 真的硬體在 IF 還不知道會作廢，查表、改表都可能發生 |

## 9. 變更紀錄

| 版本 | 日期 | 內容 |
|---|---|---|
| 1.0 | 2026-12-24 | 初版（Step 31） |
| 1.1 | 2026-12-24 | 加上分支預測（4.6、第 5 節的重抓週期、參數 `predictor`、例子 12–14）（Step 34） |
