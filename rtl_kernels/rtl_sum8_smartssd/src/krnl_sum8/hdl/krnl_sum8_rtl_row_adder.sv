// Accumulates 8 sequential input values per row and outputs the sum.
// Every 8 inputs produce 1 output. Counter-driven accumulator.

`default_nettype none

module krnl_sum8_rtl_row_adder #(
  parameter integer C_DATA_WIDTH   = 32,
  parameter integer C_ROW_SIZE     = 8,
  parameter integer C_ROW_BITS     = 3
)
(
  input  wire                     aclk,
  input  wire                     areset,

  input  wire                     s_tvalid,
  output wire                     s_tready,
  input  wire [C_DATA_WIDTH-1:0]  s_tdata,

  output wire                     m_tvalid,
  output wire [C_DATA_WIDTH-1:0]  m_tdata,
  input  wire                     m_tready
);

timeunit 1ps;
timeprecision 1ps;

logic [C_ROW_BITS-1:0]          elem_cnt;
logic [C_DATA_WIDTH-1:0]        acc;
logic                           last_elem;
logic                           m_tvalid_r;

assign last_elem = (elem_cnt == (C_ROW_SIZE - 1));

always_ff @(posedge aclk) begin
  if (areset) begin
    elem_cnt <= '0;
  end else if (s_tvalid & s_tready) begin
    elem_cnt <= last_elem ? '0 : elem_cnt + 1'b1;
  end
end

always_ff @(posedge aclk) begin
  if (areset) begin
    acc <= '0;
  end else if (s_tvalid & s_tready) begin
    if (elem_cnt == '0) begin
      acc <= s_tdata;
    end else if (last_elem) begin
      acc <= '0;
    end else begin
      acc <= acc + s_tdata;
    end
  end
end

// Register output data so m_tdata stays valid when m_tvalid asserts
// (m_tvalid asserts 1 cycle after last_elem, when acc already reset)
logic [C_DATA_WIDTH-1:0] m_tdata_r;

always_ff @(posedge aclk) begin
  if (s_tvalid & s_tready & last_elem) begin
    m_tdata_r <= acc + s_tdata;
  end
end

assign m_tdata = m_tdata_r;

always_ff @(posedge aclk) begin
  if (areset) begin
    m_tvalid_r <= 1'b0;
  end else if (s_tvalid & s_tready & last_elem) begin
    m_tvalid_r <= 1'b1;
  end else if (m_tvalid & m_tready) begin
    m_tvalid_r <= 1'b0;
  end
end

assign m_tvalid = m_tvalid_r;
assign s_tready = ~m_tvalid_r | m_tready;

endmodule : krnl_sum8_rtl_row_adder

`default_nettype wire
