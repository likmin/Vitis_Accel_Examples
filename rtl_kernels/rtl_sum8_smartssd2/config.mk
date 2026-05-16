VIVADO := $(XILINX_VIVADO)/bin/vivado
$(TEMP_DIR)/sum8.xo: src/krnl_sum8/package_kernel.tcl src/krnl_sum8/gen_xo.tcl src/krnl_sum8/hdl/*.sv src/krnl_sum8/hdl/*.v
	mkdir -p $(TEMP_DIR)
	$(VIVADO) -mode batch -source src/krnl_sum8/gen_xo.tcl -tclargs $(TEMP_DIR)/sum8.xo $(TARGET) $(PLATFORM) $(XSA)

# For hw target on U2 SmartSSD, add NVMe path for P2P
ifeq ($(findstring u2_, $(PLATFORM)), u2_)
ifeq ($(TARGET),$(filter $(TARGET),hw))
CMD_ARGS += /dev/nvme0n1
endif
endif
