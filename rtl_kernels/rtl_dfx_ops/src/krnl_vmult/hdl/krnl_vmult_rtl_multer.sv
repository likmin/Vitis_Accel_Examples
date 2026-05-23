////////////////////////////////////////////////////////////////////////////////
// Description: Basic Multiplier. C = A * B. Combinatorial.
////////////////////////////////////////////////////////////////////////////////

`default_nettype none

module krnl_vmult_rtl_multer #(
  parameter integer C_DATA_WIDTH   = 32,
  parameter integer C_NUM_CHANNELS = 2
)
(
  input wire                                         aclk,
  input wire                                         areset,

  input wire  [C_NUM_CHANNELS-1:0]                   s_tvalid,
  input wire  [C_NUM_CHANNELS-1:0][C_DATA_WIDTH-1:0] s_tdata,
  output wire [C_NUM_CHANNELS-1:0]                   s_tready,

  output wire                                        m_tvalid,
  output wire [C_DATA_WIDTH-1:0]                     m_tdata,
  input  wire                                        m_tready

);

timeunit 1ps;
timeprecision 1ps;

/////////////////////////////////////////////////////////////////////////////
// Logic
/////////////////////////////////////////////////////////////////////////////

assign m_tvalid = &s_tvalid;
assign m_tdata = s_tdata[0] * s_tdata[1];

assign s_tready = m_tready & m_tvalid ? {C_NUM_CHANNELS{1'b1}} : {C_NUM_CHANNELS{1'b0}};

endmodule : krnl_vmult_rtl_multer

`default_nettype wire
