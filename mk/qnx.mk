# QNX build, run through scripts/with_qnx.sh (sets QNX_HOST/QNX_TARGET). Output in build/$(ARCH)/.
include mk/sources.mk
ARCH    ?= x86_64
VARIANT_x86_64  = gcc_ntox86_64
VARIANT_aarch64 = gcc_ntoaarch64le
VARIANT = $(VARIANT_$(ARCH))
ifeq ($(VARIANT),)
$(error unknown ARCH '$(ARCH)': use ARCH=x86_64 or ARCH=aarch64)
endif
CC      = qcc -V$(VARIANT)
CFLAGS  = -std=gnu17 -Wall -Wextra -Werror -O2 -g $(PORTABLE_INC) -Isrc/tether
OUT     = build/$(ARCH)
BIN     = $(OUT)/bin

TETHER_SRCS  = src/tether/main.c src/tether/check_policy.c src/tether/keygen.c src/tether/audit.c src/tether/net.c
TETHERD_SRCS = src/tetherd/main.c src/tetherd/proxy.c src/tetherd/exporter.c src/tetherd/log.c
LIBS         = -lssl -lcrypto -lsocket

.PHONY: all spike
all: $(BIN)/tether $(BIN)/tetherd $(BIN)/demo-sensor $(BIN)/demo-client $(OUT)/tests/evil-peer $(OUT)/tests/fifo-busy $(OUT)/tests/notify-probe $(OUT)/tests/tether-bench $(OUT)/tests/test-wire-layout $(OUT)/etc/tether-secpol.bin spike
	@echo "build: $(ARCH) -> $(BIN): $(notdir $(filter-out spike,$^))"

$(BIN):
	mkdir -p $@

$(BIN)/tether: $(TETHER_SRCS) src/tether/cli.h $(PORTABLE_SRCS) $(PORTABLE_HDRS) $(NET_SRCS) $(NET_HDRS) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $(TETHER_SRCS) $(PORTABLE_SRCS) $(NET_SRCS) $(LIBS)

$(BIN)/tetherd: $(TETHERD_SRCS) $(wildcard src/tetherd/*.h) $(PORTABLE_SRCS) $(NET_SRCS) | $(BIN)
	$(CC) $(CFLAGS) -o $@ $(TETHERD_SRCS) $(PORTABLE_SRCS) $(NET_SRCS) $(LIBS) -lslog2 -lsecpol

$(BIN)/demo-sensor: examples/demo-sensor/demo_sensor.c examples/demo-sensor/demo_sensor.h | $(BIN)
	$(CC) $(CFLAGS) -o $@ examples/demo-sensor/demo_sensor.c -lm

$(BIN)/demo-client: examples/demo-sensor/demo_client.c examples/demo-sensor/demo_sensor.h | $(BIN)
	$(CC) $(CFLAGS) -o $@ examples/demo-sensor/demo_client.c

# Test tools (deployed to ~/tether/tests, not installed).
$(OUT)/tests/evil-peer: tests/tools/evil_peer.c $(PORTABLE_SRCS) $(NET_SRCS) | $(BIN)
	mkdir -p $(OUT)/tests
	$(CC) $(CFLAGS) -o $@ tests/tools/evil_peer.c $(PORTABLE_SRCS) $(NET_SRCS) $(LIBS)

$(OUT)/tests/fifo-busy: tests/tools/fifo_busy.c | $(BIN)
	mkdir -p $(OUT)/tests
	$(CC) $(CFLAGS) -o $@ tests/tools/fifo_busy.c

$(OUT)/tests/notify-probe: tests/tools/notify_probe.c | $(BIN)
	mkdir -p $(OUT)/tests
	$(CC) $(CFLAGS) -o $@ tests/tools/notify_probe.c

$(OUT)/tests/tether-bench: bench/tether_bench.c examples/demo-sensor/demo_sensor.h | $(BIN)
	mkdir -p $(OUT)/tests
	$(CC) $(CFLAGS) -o $@ bench/tether_bench.c

# Wire-format layout test (M7.1): the host unit test, built with qcc for each architecture.
$(OUT)/tests/test-wire-layout: tests/unit/test_wire_layout.c tests/unit/unit.h $(PORTABLE_SRCS) $(PORTABLE_HDRS) | $(BIN)
	mkdir -p $(OUT)/tests
	$(CC) $(CFLAGS) -Itests/unit -o $@ tests/unit/test_wire_layout.c $(PORTABLE_SRCS)

# Security policy (M7.2): compiled with the SDK's secpolcompile. -m makes it mutable, so the test nodes can
# push a corrected policy without a reboot (a product image puts a non-mutable one in its IFS).
$(OUT)/etc/tether-secpol.bin: config/secpol/tether.pol
	mkdir -p $(OUT)/etc
	secpolcompile -m -o $@ config/secpol/tether.pol

# M0 spike, kept for the record and as a regression of the M0 results.
spike:
	@$(MAKE) --no-print-directory -s -C spike ARCH=$(VARIANT) OUT=$(CURDIR)/$(OUT)/spike
