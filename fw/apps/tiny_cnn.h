/* fw/apps/tiny_cnn.h — 用 NPU 跑連結在 ELF 裡的小 CNN（npu_blobs.S）。
 * npu_demo.c（一般的韌體，Step 18）與 npu_rtos.c（FreeRTOS，Step 38）共用；差別只在 run：一層怎麼等。 */
#ifndef FW_TINY_CNN_H
#define FW_TINY_CNN_H

#include <stdint.h>

#include "npu.h"

typedef int (*cnn_runner_t)(const npu_job_t* job, npu_result_t* result); /* 0 = 成功 */

int cnn_load(uint32_t images);                               /* 解析模型與影像檔；0 = 成功，否則印出原因、回傳 2 */
int cnn_infer(uint32_t n, cnn_runner_t run, uint32_t* pred); /* 第 n 張；0 = 成功，否則印出原因、回傳錯誤碼 */
uint32_t cnn_label(uint32_t n);
uint32_t cnn_layers(void);
uint32_t cnn_npu_cycles(void);                               /* 到目前為止，每一層 CYCLES 的總和 */
/* 印每一層的檢查碼、預測、答對幾張；格式和 scripts/npu_fw_reference.py 一樣。 */
void cnn_report(const char* preds, uint32_t correct, uint32_t images);

#endif
