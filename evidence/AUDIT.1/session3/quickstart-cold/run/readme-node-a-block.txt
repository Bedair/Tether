cat /net/qnxqemu-b/data/share/hello.txt                       # a file that exists only on B
/data/tether/bin/tether status                                # link state, RTT, errors
/data/tether/bin/tether ls qnxqemu-b                          # what B lets this node use
/data/tether/bin/demo-client /net/qnxqemu-b/dev/demo_sensor read
/data/tether/bin/demo-client /net/qnxqemu-b/dev/demo_sensor calibrate 5   # refused by B's policy
