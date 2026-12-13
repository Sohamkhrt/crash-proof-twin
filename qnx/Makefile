# Crash-proof vehicle twin - QNX side.
# Build:  source ~/qnx800/qnxsdp-env.sh && make -C qnx
# Target: QNX SDP 8.0, x86_64 (QEMU), qcc / GCC 12.2.
QCC     ?= qcc -Vgcc_ntox86_64
CFLAGS  ?= -Wall -Wextra -O2 -D_QNX_SOURCE -Iinclude
OUT     := build

ECUS    := sensor_ecu brake_ecu steering_ecu powertrain_ecu
BINS    := $(addprefix $(OUT)/,$(ECUS) supervisor hog)

all: $(BINS)

$(OUT):
	mkdir -p $(OUT)

# ECUs share the framework in common.c.
$(OUT)/sensor_ecu: src/sensor_ecu.c src/common.c include/vehicle.h | $(OUT)
	$(QCC) $(CFLAGS) -o $@ src/sensor_ecu.c src/common.c -lsocket -lm
$(OUT)/brake_ecu $(OUT)/steering_ecu $(OUT)/powertrain_ecu: $(OUT)/%: src/%.c src/common.c include/vehicle.h | $(OUT)
	$(QCC) $(CFLAGS) -o $@ src/$*.c src/common.c -lsocket -lm
$(OUT)/supervisor: src/supervisor.c src/vehicle_rm.c src/common.c include/vehicle.h | $(OUT)
	$(QCC) $(CFLAGS) -o $@ src/supervisor.c src/vehicle_rm.c src/common.c -lsocket
$(OUT)/hog: src/hog.c | $(OUT)
	$(QCC) $(CFLAGS) -o $@ src/hog.c

clean:
	rm -rf $(OUT)

.PHONY: all clean
