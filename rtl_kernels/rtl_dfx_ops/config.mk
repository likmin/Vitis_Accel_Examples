VIVADO := $(XILINX_VIVADO)/bin/vivado

$(TEMP_DIR)/vadd.xo: src/krnl_vadd/package_kernel.tcl src/krnl_vadd/gen_xo.tcl src/krnl_vadd/hdl/*.sv src/krnl_vadd/hdl/*.v
	mkdir -p $(TEMP_DIR)
	$(VIVADO) -mode batch -source src/krnl_vadd/gen_xo.tcl -tclargs $(TEMP_DIR)/vadd.xo $(TARGET) $(PLATFORM) $(XSA)

$(TEMP_DIR)/vsub.xo: src/krnl_vsub/package_kernel.tcl src/krnl_vsub/gen_xo.tcl src/krnl_vsub/hdl/*.sv src/krnl_vsub/hdl/*.v
	mkdir -p $(TEMP_DIR)
	$(VIVADO) -mode batch -source src/krnl_vsub/gen_xo.tcl -tclargs $(TEMP_DIR)/vsub.xo $(TARGET) $(PLATFORM) $(XSA)

$(TEMP_DIR)/vmult.xo: src/krnl_vmult/package_kernel.tcl src/krnl_vmult/gen_xo.tcl src/krnl_vmult/hdl/*.sv src/krnl_vmult/hdl/*.v
	mkdir -p $(TEMP_DIR)
	$(VIVADO) -mode batch -source src/krnl_vmult/gen_xo.tcl -tclargs $(TEMP_DIR)/vmult.xo $(TARGET) $(PLATFORM) $(XSA)
