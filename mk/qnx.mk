# QNX build, run through scripts/with_qnx.sh (sets QNX_HOST/QNX_TARGET). Output in build/$(ARCH)/.
ARCH    ?= x86_64
VARIANT_x86_64  = gcc_ntox86_64
VARIANT_aarch64 = gcc_ntoaarch64le
VARIANT = $(VARIANT_$(ARCH))
ifeq ($(VARIANT),)
$(error unknown ARCH '$(ARCH)': use ARCH=x86_64 or ARCH=aarch64)
endif
CC      = qcc -V$(VARIANT)
CFLAGS  = -std=gnu17 -Wall -Wextra -Werror -O2 -g
OUT     = build/$(ARCH)

.PHONY: all spike
all: spike

# M0 spike, kept for the record and as a regression of the M0 results.
spike:
	@$(MAKE) --no-print-directory -s -C spike ARCH=$(VARIANT) OUT=$(CURDIR)/$(OUT)/spike
	@echo "build: spike -> $(OUT)/spike"
