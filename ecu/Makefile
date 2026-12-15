# Apex ECU stack. Build for QNX SDP 8.0 x86_64:  source ~/qnx800/qnxsdp-env.sh && make
# Build for the Linux host (testing only):       make CC=cc LIBS=-lm
QCC    ?= qcc -Vgcc_ntox86_64
CFLAGS ?= -Wall -Wextra -O2 -D_QNX_SOURCE -Iinclude
LIBS   ?= -lsocket -lm
OUT    := build
BINS   := $(addprefix $(OUT)/,canbus engine_ecu abs_ecu tc_ecu gateway_ecu vif supervisor)
all: $(BINS)
$(OUT):
	mkdir -p $(OUT)
$(OUT)/%: src/%.c src/common.c include/ecu.h | $(OUT)
	$(QCC) $(CFLAGS) -o $@ src/$*.c src/common.c $(LIBS)
clean:
	rm -rf $(OUT)
