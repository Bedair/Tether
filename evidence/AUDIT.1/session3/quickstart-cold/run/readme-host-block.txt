scripts/nodes_up.sh          # boot whichever node is down, wait for SSH, sync clocks, name node B
make doctor                  # SDK, qcc, QEMU, both nodes, clocks, disk; prints a fix for each problem
make build                   # qcc for x86_64 (make build ARCH=aarch64: compile check, not run)
scripts/deploy.sh            # copy the binaries to both nodes over SSH
scripts/node_setup.sh        # users, keys made on each node (tether keygen), policies, demo data
scripts/tether_up.sh start   # demo devices and tetherd on both nodes, non-root; waits for the link
ssh -i ~/.ssh/qnx_qemu_ed25519 -o UserKnownHostsFile=~/.ssh/known_hosts_qnxqemu qnxuser@$(cat logs/ip_a)
