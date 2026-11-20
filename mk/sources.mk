# Portable Tether modules: plain C17 + POSIX, no QNX headers. Built for the host (unit tests, fuzzing)
# and with qcc for the targets.
PORTABLE_SRCS = src/tetherd/proto.c src/tetherd/policy.c
PORTABLE_HDRS = src/tetherd/proto.h src/tetherd/policy.h examples/demo-sensor/demo_sensor.h
PORTABLE_INC  = -Isrc/tetherd -Iexamples/demo-sensor
