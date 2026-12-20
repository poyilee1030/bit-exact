# fw/apps/npu_blobs.S — 把模型檔與測試影像原封不動放進 ELF（npu_demo.c 讀它們）。
# 路徑由 fw/CMakeLists.txt 用 -Wa,-I<models 目錄> 給組譯器。對齊 4：檔頭的 u32 可以直接讀。
    .section .rodata.npu_blobs, "a"
    .balign 4
    .globl model_blob, model_blob_end
model_blob:
    .incbin "tiny_cnn.bin"
model_blob_end:
    .balign 4
    .globl images_blob, images_blob_end
images_blob:
    .incbin "test_inputs.bin"
images_blob_end:
