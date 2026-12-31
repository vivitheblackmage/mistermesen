# snes_crc: the MiSTer SNES core's per-frame netplay CRC from its Verilator
# simulation (the MiSTer project's SNES_MiSTer/sim, built there with
# `make -C SNES_MiSTer/sim save`). Links against that build; changes nothing in it.
#
#   make -C tools/snes_crc [SIM=~/netplay/SNES_MiSTer/sim]

SIM  ?= $(HOME)/netplay/SNES_MiSTer/sim
OBJ  := $(SIM)/obj_save
VL   ?= $(shell sed -n 's/^VERILATOR_ROOT = //p' $(OBJ)/Vsim_top.mk)
OUT  := build

CXXFLAGS := -Os -I$(OBJ) -I$(VL)/include -I$(VL)/include/vltstd -DVERILATOR=1 -DVM_COVERAGE=0 -DVM_SC=0 \
            -DVM_TIMING=0 -DVM_TRACE=0 -DVM_TRACE_FST=0 -DVM_TRACE_VCD=0 -DVM_TRACE_SAIF=0 -DVM_VPI=0 \
            -DSAVABLE -faligned-new -fcf-protection=none -w -DSNES_SIM_CPP='"$(SIM)/snes_sim.cpp"'

$(OUT)/snes_crc: snes_crc.cpp $(SIM)/snes_sim.cpp $(OBJ)/Vsim_top__ALL.a
	mkdir -p $(OUT)
	g++ $(CXXFLAGS) -o $@ snes_crc.cpp $(OBJ)/bsx_feed.o $(OBJ)/verilated.o $(OBJ)/verilated_save.o \
		$(OBJ)/verilated_threads.o $(OBJ)/Vsim_top__ALL.a -pthread -latomic

clean:
	rm -rf $(OUT)
.PHONY: clean
