# M0 spike build. Needs the QNX SDP 8.0 environment: source ~/qnx800/qnxsdp-env.sh
ARCH   ?= gcc_ntox86_64
CC      = qcc -V$(ARCH)
CFLAGS  = -std=gnu17 -Wall -Wextra -Werror -O2 -g
OUT    ?= ../build/spike
PROGS   = proxy exporter demo_dev demo_client ability_probe readdir_probe tls_probe

all: $(addprefix $(OUT)/,$(PROGS))

$(OUT):
	mkdir -p $(OUT)

$(OUT)/proxy: proxy.c backend_local.c backend_tcp.c wire.h | $(OUT)
	$(CC) $(CFLAGS) -o $@ proxy.c backend_local.c backend_tcp.c -lsocket

$(OUT)/exporter: exporter.c backend_local.c wire.h | $(OUT)
	$(CC) $(CFLAGS) -o $@ exporter.c backend_local.c -lsocket

$(OUT)/demo_dev: demo_dev.c demo.h | $(OUT)
	$(CC) $(CFLAGS) -o $@ demo_dev.c

$(OUT)/demo_client: demo_client.c demo.h | $(OUT)
	$(CC) $(CFLAGS) -o $@ demo_client.c

$(OUT)/ability_probe: ability_probe.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ ability_probe.c

clean:
	rm -f $(addprefix $(OUT)/,$(PROGS))

.PHONY: all clean

$(OUT)/readdir_probe: readdir_probe.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ readdir_probe.c

$(OUT)/tls_probe: tls_probe.c | $(OUT)
	$(CC) $(CFLAGS) -o $@ tls_probe.c -lssl -lcrypto -lsocket
