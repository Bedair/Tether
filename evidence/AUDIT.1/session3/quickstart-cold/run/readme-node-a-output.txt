hello from node B
PEER             STATE          FOR_MS     RTT_US  LOSSES IN_FLIGHT  WAITING  LAST_ERROR
qnxqemu-b        up                695       2141       0         0        0  -
exports of qnxqemu-b that this node may use (the operations allowed are in qnxqemu-b's policy):
  /dev/zero                        char device  mode 0666 uid 0
  /dev/null                        char device  mode 0666 uid 0
  /dev/demo_sensor                 char device  mode 0666 uid 0
  /dev/spike_demo                  char device  mode 0666 uid 0
  /dev/spike_slow                  char device  mode 0666 uid 0
  /data/share                      directory    mode 0777 uid 0
  /data/tether/secret.txt          file         mode 0600 uid 0
demo_sensor seq=1 temp_c=21.670 rate_hz=10
calibrate: Permission denied (errno 13)
