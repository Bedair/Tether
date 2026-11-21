# Tether build entry points.
#   make doctor        environment check with fix hints (stops below 10 GB free disk)
#   make build         build every QNX binary with qcc (ARCH=x86_64 default, ARCH=aarch64 compile check)
#   make verify-host   lint, host unit tests, protocol fuzz smoke (required by the pre-push gate)
#   make verify-qnx    build, deploy to both QEMU nodes over SSH, run tests/qnx/*.sh, save evidence
#                      (EVIDENCE_ROOT=evidence default; TESTS="M1.3 M3.1" runs a subset)
#   make bench         latency per operation, throughput, failure detection on the two nodes
#                      (BENCH_OUT=logs/bench default; raw samples and summary.txt; QEMU, not representative)
#   make docs-check    check that every repository path named in the docs exists
#   make clean         remove build/
ARCH          ?= x86_64
EVIDENCE_ROOT ?= evidence
TESTS         ?=
BENCH_OUT     ?= logs/bench

.PHONY: doctor build verify-host verify-qnx bench docs-check clean

doctor:
	@scripts/doctor.sh

build:
	@scripts/with_qnx.sh $(MAKE) --no-print-directory -f mk/qnx.mk ARCH=$(ARCH)

verify-host:
	@scripts/verify_host.sh

verify-qnx:
	@EVIDENCE_ROOT="$(EVIDENCE_ROOT)" TESTS="$(TESTS)" scripts/verify_qnx.sh

bench:
	@scripts/bench.sh "$(BENCH_OUT)"

docs-check:
	@scripts/docs_check.sh

clean:
	rm -rf build
