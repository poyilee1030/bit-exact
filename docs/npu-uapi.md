# `/dev/bitexact-npu`：給一般程式的介面（Step 51）

這份文件是約定：程式照它寫，驅動照它做，測試（`linux/tests/uapi_test.cpp`）照它一條一條檢查。
結構與號碼在 `linux/uapi/bitexact_npu.h`，程式與驅動 include 同一份。NPU 自己的規格是 `docs/npu-spec.md`。

**公布之後就不能改**：已經編好的程式不會跟著重編。要加東西時用 `flags`、`reserved`，或加一個新的 `ioctl`。

## 1. 怎麼用

```c
int fd = open("/dev/bitexact-npu", O_RDWR);
struct bitexact_npu_info info;
ioctl(fd, BITEXACT_NPU_IOC_INFO, &info);
unsigned char *buf = mmap(NULL, info.buffer_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

/* 把層紀錄放在 buf + 0、輸入放在 buf + 256，輸出會寫到 buf + 4096 */
struct bitexact_npu_run run = { .layer = 0, .input = 256, .output = 4096, .in_h = 8, .in_w = 8, .in_c = 1 };
if (ioctl(fd, BITEXACT_NPU_IOC_RUN, &run) != 0) ...   /* 驅動說不行：看 errno */
if (run.error != 0) ...                               /* NPU 說不行：看規格 7.3 */
/* 輸出在 buf + 4096，形狀在 run.out_h、out_w、out_c */
```

一次 `RUN` 做一層，做完才回來。層紀錄的格式是 `docs/model-format.md` 的一筆層；輸入、輸出是 NHWC 的 int8。

## 2. 誰負責什麼

| | 程式 | 驅動 | NPU |
|---|---|---|---|
| 記憶體 | 決定每樣東西放在緩衝區的哪裡 | 配緩衝區、清成 0、最後歸還 | 只碰得到這一塊（規格 7.5 的視窗） |
| 位址 | 只說「第幾個位元組」，看不到也給不了位址 | 換成 NPU 用的位址 | |
| 檢查 | | 參數寫不進暫存器、或會變成別的意思的，擋下來 | 層紀錄、形狀、範圍對不對 |
| 同時使用 | 同一個 `fd` 不要一邊 `RUN` 一邊改緩衝區 | 一次只讓一層進 NPU，其他的排隊，先來先做 | |

一邊算、一邊改緩衝區，結果沒有保證，但是傷不到別人：NPU 照樣只碰得到這一塊。

## 3. 操作

### `open`

每開一次，配一塊自己的緩衝區，全部是 0。看不到別人的，也看不到上一個人留下的。用 `fork` 或傳遞 `fd` 得到的是同一塊。

| errno | 什麼時候 |
|---|---|
| `ENOENT` | 沒有載入驅動，或板子上沒有 NPU |
| `EACCES` | 沒有權限。裝置檔預設只有 root 能開 |
| `ENOMEM` | 配不到記憶體 |

### `mmap`

把緩衝區對應到程式裡。可以只對應前面一段，可以對應好幾次，看到的都是同一塊。用 `O_RDONLY` 開的檔案只能對應成唯讀。

| errno | 什麼時候 |
|---|---|
| `EINVAL` | 位移不是 0；比 `buffer_size` 長；不是 `MAP_SHARED`（私有的對應寫下去會變成自己的一份，NPU 看不到） |
| `EACCES` | 用 `O_RDONLY` 開檔，卻要對應成可以寫 |

`close` 之後對應還在，還能讀寫；`munmap` 之後緩衝區才真的歸還。

### `ioctl(fd, BITEXACT_NPU_IOC_INFO, struct bitexact_npu_info *)`

| 欄位 | 意思 |
|---|---|
| `uapi_version` | 這份約定的版本，現在是 1 |
| `npu_version` | 硬體規格的版本，1.4 是 `0x0104` |
| `array_n` | MAC 陣列是 N×N |
| `buffer_size` | 緩衝區有幾個位元組 |
| `reserved` | 0 |

### `ioctl(fd, BITEXACT_NPU_IOC_RUN, struct bitexact_npu_run *)`

程式填前八個欄位和 `reserved`；驅動填中間五個，進來時是什麼都沒關係。

回傳 0 表示 **NPU 做完了、也回答了**，再看 `error`：0 是算好了；不是 0 就是規格 7.3 的錯誤碼，這時 `out_*` 是 0。

| errno | 什麼時候 |
|---|---|
| `EINVAL` | `layer`、`input`、`output` 沒有在緩衝區裡；`in_h`、`in_w`、`in_c` 大於 1024；`in_zero_point` 不在 −128–127；`flags` 或 `reserved` 不是 0 |
| `EFAULT` | 指標指到不能讀寫的地方 |
| `ETIMEDOUT` | NPU 沒有回應。已經重設，下一層可以照常送；這一層的輸出不保證 |
| `EINTR` | 還在排隊時收到訊號。這一層沒有開始，可以重送（處理函式設了 `SA_RESTART` 時，核心會自己重送） |

開始做之後就不理一般的訊號，做完才回來。要殺掉程式的訊號（`SIGKILL`）例外：驅動馬上讓 NPU 停下來，再歸還緩衝區。

**哪些歸驅動檢查？** 只有「寫進暫存器就變成別的意思」的那幾種：位移加上起點會繞回去、1025 以上的邊長有些會被 11 個位元的欄位截成別的數字、−129 會變成 127。
其餘的（層紀錄沒對齊、種類不認得、邊長是 0、輸出超出緩衝區尾端）NPU 自己會說，驅動不重寫一份它的規則。

### 其他

| 操作 | 結果 |
|---|---|
| 不認得的 `ioctl` 號碼 | `ENOTTY` |
| `read`、`write` | `EINVAL`：這不是一串資料 |
| 還有人開著時卸載驅動 | 核心拒絕（`EWOULDBLOCK`） |

## 4. 現在沒有的

- 送出之後不等（非同步）、`poll()`
- 限制一個程式能開幾塊緩衝區：預設只有 root 能開，所以先不做
- 32 位元的程式用同一組號碼與排列：所有欄位都是 32 位元，沒有會隨平台改變大小的型別
