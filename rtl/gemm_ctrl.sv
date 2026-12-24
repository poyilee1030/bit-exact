// 一次矩陣乘法的控制（docs/npu-spec.md 4.2）：決定每個週期陣列在做什麼、做到第幾塊。
//
//   for mt（輸出通道的塊）:  for kt（K 的塊）: 載入 N ─▶ 流過 P ─▶ 排空 2N−2
//                            全部 kt 做完: 再量化 P
//
// 狀態機的寫法固定分兩半：「目前狀態」是正反器（always_ff），「下一個狀態」是組合邏輯（always_comb）。
// 每個狀態停留幾個週期由計數器 cnt 決定：cnt 從 0 數到「長度 − 1」，那個週期就是這個狀態的最後一個週期。
module gemm_ctrl #(
    parameter int unsigned N   = npu_pkg::ARRAY_N,
    parameter int unsigned P_W = npu_pkg::P_W,
    parameter int unsigned K_W = npu_pkg::K_W,
    parameter int unsigned M_W = npu_pkg::M_W
) (
    input  logic           clk,
    input  logic           rst_n,
    input  logic           start,     // ready = 1 的那個週期看到 1，下一個週期就是這次的週期 0
    input  logic [P_W-1:0] dim_p,     // P、K、M：都要 >= 1，忙的時候不能變
    input  logic [K_W-1:0] dim_k,
    input  logic [M_W-1:0] dim_m,
    output logic           ready,     // 閒著，或這是最後一個週期：可以接下一次，中間不空週期
    output logic           done,      // 最後一個週期
    output logic           loading,   // 載入：把第 k_base + cnt 列的權重放進陣列第 cnt 列
    output logic           streaming, // 流過：送進第 cnt 個輸入向量
    output logic           requant,   // 再量化：第 cnt 個輸出位置
    output logic [P_W-1:0] cnt,       // 這個狀態的第幾個週期
    output logic [K_W-1:0] k_base,    // 這一塊的第 0 列是第幾個 k（kt × N）
    output logic [M_W-1:0] m_base     // 這一塊的第 0 行是第幾個 m（mt × N）
);
  typedef enum logic [2:0] {
    IDLE,
    LOAD,
    STREAM,
    DRAIN,
    REQUANT
  } state_t;
  state_t state, next;

  // 這是最後一塊 K／M 嗎？加法多留 1 位元，免得加到溢位又繞回小的數。
  logic last_k, last_m;
  assign last_k = (K_W + 1)'(k_base) + (K_W + 1)'(N) >= (K_W + 1)'(dim_k);
  assign last_m = (M_W + 1)'(m_base) + (M_W + 1)'(N) >= (M_W + 1)'(dim_m);

  // 這個狀態的最後一個週期？
  logic last;
  always_comb begin
    case (state)
      LOAD:            last = cnt == P_W'(N - 1);
      STREAM, REQUANT: last = cnt == dim_p - 1'b1;
      DRAIN:           last = cnt == P_W'(2 * N - 3);  // 2N − 2 個週期
      default:         last = 1'b0;
    endcase
  end

  assign done  = state == REQUANT && last && last_m;
  assign ready = state == IDLE || done;

  always_comb begin
    next = state;
    case (state)
      LOAD:    if (last) next = STREAM;
      STREAM:  if (last) next = DRAIN;
      DRAIN:   if (last) next = last_k ? REQUANT : LOAD;
      REQUANT: if (last) next = last_m ? IDLE : LOAD;
      default: next = IDLE;
    endcase
    if (ready && start) next = LOAD;
  end

  always_ff @(posedge clk) begin
    if (!rst_n) begin
      state  <= IDLE;
      cnt    <= '0;
      k_base <= '0;
      m_base <= '0;
    end else begin
      state <= next;
      // 換狀態時計數器歸零。LOAD 之後可能又是別人的 LOAD，所以看 last，不看「狀態有沒有變」。
      cnt   <= (last || state == IDLE) ? '0 : cnt + 1'b1;
      if (state == DRAIN && last) k_base <= last_k ? '0 : k_base + K_W'(N);
      if (state == REQUANT && last) m_base <= last_m ? '0 : m_base + M_W'(N);
    end
  end

  assign loading   = state == LOAD;
  assign streaming = state == STREAM;
  assign requant   = state == REQUANT;
endmodule
