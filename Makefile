# Tether build entry points. M1 adds build, verify-host, verify-qnx, bench and docs-check.
.PHONY: doctor
doctor:
	@scripts/doctor.sh
