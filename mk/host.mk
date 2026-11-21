# Host build (gcc, or clang for fuzzing): portable Tether modules, unit tests and fuzzers.
# Used by scripts/verify_host.sh. The same portable sources are built with qcc in mk/qnx.mk.
include mk/sources.mk
HOST_CC   ?= gcc
OUT        = build/host
CFLAGS     = -std=c17 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -Wpedantic -Wshadow -Wconversion \
             -O1 -g -fno-omit-frame-pointer $(PORTABLE_INC)
SAN        = -fsanitize=address,undefined -fno-sanitize-recover=all
CLANG     ?= $(HOME)/.local/llvm20/bin/clang
UNIT_SRCS  = $(wildcard tests/unit/test_*.c)
UNIT_BINS  = $(patsubst tests/unit/%.c,$(OUT)/%,$(UNIT_SRCS))
FUZZ_SRCS  = $(wildcard fuzz/fuzz_*.c)
FUZZ_NAMES = $(patsubst fuzz/%.c,%,$(FUZZ_SRCS))

.PHONY: unit fuzz-bins replay-bins print-fuzzers
unit: $(UNIT_BINS)
	@set -e; for t in $(UNIT_BINS); do echo "unit: $$t"; $$t; done; echo "unit: $(words $(UNIT_BINS)) test program(s) passed"

$(OUT)/test_net_%: tests/unit/test_net_%.c $(PORTABLE_SRCS) $(NET_SRCS) $(PORTABLE_HDRS) $(NET_HDRS) tests/unit/unit.h | $(OUT)
	$(HOST_CC) $(CFLAGS) $(SAN) -Itests/unit -o $@ $< $(PORTABLE_SRCS) $(NET_SRCS) -lssl -lcrypto -lpthread

$(OUT)/test_%: tests/unit/test_%.c $(PORTABLE_SRCS) $(PORTABLE_HDRS) tests/unit/unit.h | $(OUT)
	$(HOST_CC) $(CFLAGS) $(SAN) -Itests/unit -o $@ $< $(PORTABLE_SRCS)

# libFuzzer builds (clang) and corpus-replay builds (gcc + sanitizers, no clang needed).
fuzz-bins: $(patsubst %,$(OUT)/%,$(FUZZ_NAMES))
replay-bins: $(patsubst %,$(OUT)/%_replay,$(FUZZ_NAMES))
print-fuzzers:
	@echo $(FUZZ_NAMES)

$(OUT)/fuzz_%: fuzz/fuzz_%.c $(PORTABLE_SRCS) $(PORTABLE_HDRS) | $(OUT)
	$(CLANG) $(filter-out -Wconversion,$(CFLAGS)) -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -o $@ $< $(PORTABLE_SRCS)

$(OUT)/fuzz_%_replay: fuzz/fuzz_%.c fuzz/replay_main.c $(PORTABLE_SRCS) $(PORTABLE_HDRS) | $(OUT)
	$(HOST_CC) $(CFLAGS) $(SAN) -o $@ $< fuzz/replay_main.c $(PORTABLE_SRCS)

$(OUT):
	mkdir -p $(OUT)

# Host build of the tether CLI (portable commands only), used by tests/host/test_check_policy.sh and test_audit_cli.sh.
CLI_PORTABLE = src/tether/main.c src/tether/check_policy.c src/tether/keygen.c src/tether/audit.c src/tether/net.c
$(OUT)/tether: $(CLI_PORTABLE) src/tether/cli.h $(PORTABLE_SRCS) $(PORTABLE_HDRS) $(NET_SRCS) | $(OUT)
	$(HOST_CC) $(CFLAGS) $(SAN) -Isrc/tether -o $@ $(CLI_PORTABLE) $(PORTABLE_SRCS) $(NET_SRCS) -lssl -lcrypto -lpthread
