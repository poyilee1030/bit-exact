// npu_core 與 dma 的斷言（bind 的說明見 rtl/sva/bind_gemm.sv）。
bind dma dma_sva u_sva (.*);
bind npu_core npu_core_sva #(
    .N    (N),
    .CFG_W($bits({use_ppu, average, filter_h, out_h, record_addr, in_addr, out_addr, record_bytes, header_bytes, in_bytes, in_whole, out_bytes,
                  dim_p, dim_k, dim_m, groups, in_h, in_w, out_w, filter_w, filter_c, stride_h, stride_w, first_iy, first_ix, first_org,
                  pixel_step, row_step, org_dx, org_dy, weights_at, weight_dk, weight_dm, out_channels, in_zp, out_zp, act_min, act_max, dma_base, dma_limit}))
) u_sva (
    .cfg({use_ppu, average, filter_h, out_h, record_addr, in_addr, out_addr, record_bytes, header_bytes, in_bytes, in_whole, out_bytes,
          dim_p, dim_k, dim_m, groups, in_h, in_w, out_w, filter_w, filter_c, stride_h, stride_w, first_iy, first_ix, first_org,
          pixel_step, row_step, org_dx, org_dy, weights_at, weight_dk, weight_dm, out_channels, in_zp, out_zp, act_min, act_max, dma_base, dma_limit}),
    .*
);
