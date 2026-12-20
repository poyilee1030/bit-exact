/* fw/apps/npu_demo.c — 在 RV32 核心上用 NPU 跑完小 CNN（Step 18）。
 *
 * 模型檔與測試影像用 .incbin 連結進 ELF（npu_blobs.S），格式見 docs/model-format.md。每張影像：
 *   逐層把層紀錄、輸入、輸出的位址交給驅動（fw/drivers/npu.c），兩塊緩衝區輪流當輸入與輸出；
 *   每層的輸出接著算進那一層的 CRC-32；最後一層輸出最大的通道（同分取小的）就是預測。
 * 印出的格式和 scripts/npu_fw_reference.py 一樣，tests/test_npu_fw.sh 逐行比對。
 *
 * 同一份程式建四種（fw/CMakeLists.txt 的 -D）：
 *   NPU_DEMO_WAIT_IRQ  等中斷（沒定義就輪詢）
 *   NPU_DEMO_BAD       第 0 層故意把 IN_C 寫錯：要讀到 ERR_SHAPE、印出來、以非 0 結束
 *   NPU_DEMO_CPU_ONLY  不碰 NPU：只做純 CPU 的部分（解析、搬層紀錄、CRC、argmax），拿去和 Spike 逐指令比 */
#include <stdint.h>

#include "fwlib.h"
#include "npu.h"

#ifndef NPU_DEMO_IMAGES
#define NPU_DEMO_IMAGES 100
#endif
#define MAX_LAYERS 16
#define MAX_TENSOR 4096       /* 小 CNN 最大的一層是 8×8×8 = 512 位元組 */
#define MAX_RECORDS 8192      /* 層紀錄搬到對齊的位置後的總長 */

extern const uint8_t model_blob[], model_blob_end[];   /* npu_blobs.S */
extern const uint8_t images_blob[], images_blob_end[];

static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* 層紀錄搬到 4 位元組對齊的位置（NPU 要求 LAYER_ADDR 對齊，規格 7.2；檔案裡的 B 不一定是 4 的倍數）。 */
static uint32_t record_arena[MAX_RECORDS / 4];
static const void* layer_rec[MAX_LAYERS];
static int32_t layer_out_zp[MAX_LAYERS]; /* 這一層輸出的 zero point = 下一層輸入的 */
static int8_t buf[2][MAX_TENSOR];
static uint32_t crc[MAX_LAYERS];
static uint32_t out_shape[MAX_LAYERS][3];

/* CRC-32（和 zlib.crc32 相同：多項式 0xEDB88320，反射，初值與結果都取反）。一次一個位元，不用查表。 */
static uint32_t crc32_update(uint32_t c, const uint8_t* p, uint32_t n) {
    c = ~c;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

#ifndef NPU_DEMO_CPU_ONLY
/* 這一層輸出最多幾個位元組（stride ≥ 1，輸出的高、寬不會超過輸入）：啟動之前先確認放得進緩衝區，
 * 因為 NPU 的 DMA 在完成時才寫輸出，那時再檢查就已經蓋過頭了。 */
static uint64_t out_bound(const uint8_t* rec, uint32_t h, uint32_t w, uint32_t c) {
    const uint32_t type = rd32(rec);
    const uint8_t* body = rec + 8;
    if (type == 1) return (uint64_t)h * w * rd32(body + 12);     /* conv2d：C_out */
    if (type == 2) return (uint64_t)h * w * c * rd32(body + 12); /* depthwise：C_in × M */
    if (type == 6) return rd32(body + 4);                        /* 全連接：C_out */
    return (uint64_t)h * w * c;                                  /* 池化、ReLU */
}
#endif

static int fail(const char* why) {
    fw_puts("npu_demo: ");
    fw_puts(why);
    fw_putchar('\n');
    return 2;
}

int main(void) {
    const uint8_t* m = model_blob;
    const uint32_t model_size = (uint32_t)(model_blob_end - model_blob);
    if (model_size < 32 || rd32(m) != 0x4E4E5842u) return fail("bad model magic"); /* "BXNN" */
    const uint32_t layers = rd32(m + 8);
    const uint32_t in_h = rd32(m + 12), in_w = rd32(m + 16), in_c = rd32(m + 20);
    const int32_t in_zp = (int32_t)rd32(m + 28);
    if (layers == 0 || layers > MAX_LAYERS) return fail("too many layers");

    /* 逐層：搬到對齊的位置；記下輸出的 zero point（conv2d、depthwise 在內容的第 10 個 i32，全連接在第 5 個；
     * 池化與 ReLU 不變，docs/model-format.md）。 */
    uint8_t* arena = (uint8_t*)record_arena;
    uint32_t used = 0, pos = 32;
    int32_t zp = in_zp;
    for (uint32_t k = 0; k < layers; ++k) {
        if (pos + 8 > model_size) return fail("model truncated");
        const uint32_t type = rd32(m + pos), size = 8 + rd32(m + pos + 4);
        if (size > model_size - pos) return fail("model truncated");
        if (used + size > MAX_RECORDS) return fail("records too large");
        for (uint32_t i = 0; i < size; ++i) arena[used + i] = m[pos + i];
        layer_rec[k] = arena + used;
        if (type == 1 || type == 2) zp = (int32_t)rd32(m + pos + 8 + 36);
        if (type == 6) zp = (int32_t)rd32(m + pos + 8 + 16);
        layer_out_zp[k] = zp;
        used += (size + 3u) & ~3u;
        pos += size;
    }

#ifdef NPU_DEMO_CPU_ONLY
    fw_puts("npu_demo: cpu-only\n");
#elif defined(NPU_DEMO_WAIT_IRQ)
    fw_puts("npu_demo: irq\n");
    npu_init(NPU_WAIT_IRQ);
#else
    fw_puts("npu_demo: poll\n");
    npu_init(NPU_WAIT_POLL);
#endif

    /* 影像檔的形狀要和模型的輸入相同；張數與長度都要夠。 */
    const uint32_t img_bytes = in_h * in_w * in_c;
    const uint32_t images_size = (uint32_t)(images_blob_end - images_blob);
    if (images_size < 24 || rd32(images_blob) != 0x4E495842u) return fail("bad images magic"); /* "BXIN" */
    if (rd32(images_blob + 12) != in_h || rd32(images_blob + 16) != in_w || rd32(images_blob + 20) != in_c)
        return fail("image shape differs from the model input");
    if (img_bytes > MAX_TENSOR) return fail("input too large");
    if (rd32(images_blob + 8) < NPU_DEMO_IMAGES ||
        (uint64_t)NPU_DEMO_IMAGES * (1 + img_bytes) > images_size - 24)
        return fail("not enough images");
    char pred[NPU_DEMO_IMAGES + 1];
    uint32_t correct = 0, npu_cycles = 0;
    uint32_t instret0;
    __asm__ volatile("csrr %0, minstret" : "=r"(instret0));

    for (uint32_t n = 0; n < NPU_DEMO_IMAGES; ++n) {
        const uint8_t* img = images_blob + 24 + n * (1 + img_bytes);
        const uint32_t label = img[0];
        for (uint32_t i = 0; i < img_bytes; ++i) buf[0][i] = (int8_t)img[1 + i];
        uint32_t h = in_h, w = in_w, c = in_c, cur = 0;
        int32_t zin = in_zp;
#ifdef NPU_DEMO_CPU_ONLY
        /* 沒有 NPU：「每一層」都只是把輸入原封不動算進 CRC（純 CPU 的部分照樣跑）。 */
        for (uint32_t k = 0; k < layers; ++k) crc[k] = crc32_update(crc[k], (const uint8_t*)buf[0], h * w * c);
        (void)zin;
        (void)npu_cycles;
        (void)cur;
#else
        for (uint32_t k = 0; k < layers; ++k) {
            npu_job_t job = {layer_rec[k], buf[cur], buf[cur ^ 1u], h, w, c, zin};
#ifdef NPU_DEMO_BAD
            if (n == 0 && k == 0) job.c = c + 1; /* 和層紀錄的 C_in 對不上：ERR_SHAPE */
#endif
            if (out_bound(layer_rec[k], h, w, c) > MAX_TENSOR) return fail("tensor too large");
            npu_result_t r;
            const int err = npu_run(&job, &r);
            npu_cycles += r.cycles;
            if (err) {
                fw_puts("npu error ");
                fw_print_udec((uint32_t)err);
                fw_puts(" (");
                fw_puts(npu_error_name(err));
                fw_puts(") at image ");
                fw_print_udec(n);
                fw_puts(" layer ");
                fw_print_udec(k);
                fw_putchar('\n');
                return err;
            }
            h = r.h, w = r.w, c = r.c;
            cur ^= 1u;
            zin = layer_out_zp[k];
            crc[k] = crc32_update(crc[k], (const uint8_t*)buf[cur], h * w * c);
            out_shape[k][0] = h, out_shape[k][1] = w, out_shape[k][2] = c;
        }
#endif
        /* 預測：最後的輸出裡最大的通道，同分取小的。一張印一個數字，所以最多 10 類
         * （純 CPU 版拿輸入當「最後的輸出」，不檢查）。 */
#ifndef NPU_DEMO_CPU_ONLY
        if (h * w * c > 10) return fail("more than 10 classes");
#endif
        const int8_t* last = buf[cur];
        uint32_t best = 0;
        for (uint32_t i = 1; i < h * w * c; ++i)
            if (last[i] > last[best]) best = i;
        pred[n] = (char)('0' + best % 10);
        correct += best == label;
    }

    uint32_t instret1;
    __asm__ volatile("csrr %0, minstret" : "=r"(instret1));
    for (uint32_t k = 0; k < layers; ++k) {
        fw_puts("layer ");
        fw_print_udec(k);
        fw_putchar(' ');
        fw_print_udec(out_shape[k][0]);
        fw_putchar('x');
        fw_print_udec(out_shape[k][1]);
        fw_putchar('x');
        fw_print_udec(out_shape[k][2]);
        fw_puts(" crc 0x");
        for (int s = 28; s >= 0; s -= 4) fw_putchar("0123456789abcdef"[(crc[k] >> s) & 0xFu]);
        fw_putchar('\n');
    }
    pred[NPU_DEMO_IMAGES] = 0;
    fw_puts("pred ");
    fw_puts(pred);
    fw_puts("\ncorrect ");
    fw_print_udec(correct);
    fw_putchar('/');
    fw_print_udec(NPU_DEMO_IMAGES);
    fw_putchar('\n');
#ifndef NPU_DEMO_CPU_ONLY
    fw_puts("stats npu_cycles ");
    fw_print_udec(npu_cycles);
    fw_puts("\nstats irqs ");
    fw_print_udec(npu_irq_count());
    fw_putchar('\n');
#endif
    fw_puts("stats core_instret ");
    fw_print_udec(instret1 - instret0);
    fw_putchar('\n');
    return 0;
}
