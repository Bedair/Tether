# Confining tetherd with a QNX security policy

QNX 8.0 security policies let the kernel decide, per process **type**, which paths a process may attach,
which channels it may connect to, and which abilities it has. That holds even for root. Tether uses one
to put a second fence around `tetherd`, in addition to its own `policy.yaml` checks. If `tetherd` had a
bug, or `policy.yaml` exported the wrong thing, the kernel would still enforce the limits below.

Policy: `config/secpol/tether.pol` (compiled by `make build` with the SDK's `secpolcompile` into
`build/x86_64/etc/tether-secpol.bin`). Test: `tests/qnx/M7.2.sh`, evidence `evidence/M7.2/`.

## What the policy enforces (all measured on the two QEMU nodes)

| Type | Started with | Allowed | Refused (with a control run without the type) |
|---|---|---|---|
| `tetherd_proxy_t` (node A) | `on -T tetherd_proxy_t -u tether tetherd ...` | attach exactly `/net/qnxqemu-b` (channel labelled `default`, so unchanged programs can open it); connect to ordinary services; sockets | attaching any other path, **even as root**: a policy with an extra peer `rogue` makes `tetherd` exit 1 with `cannot attach /net/rogue: Permission denied ... fix: add allow_attach tetherd_proxy_t /net/rogue default;` |
| `tetherd_exp_t` (node B, listener and forked workers) | `on -T tetherd_exp_t -u tether tetherd ...` | switch to uids 901-902 / gids 900-902 only; connect to ordinary (untyped) devices; sockets | a peer mapped to `qnxuser` (uid 1000), **even when started as root**; connecting to a typed service (`secret_t`) that `policy.yaml` exports by mistake: the remote open gets `EPERM` and is audited |
| `secret_t` (node B, demo) | `on -T secret_t -u 21:21 demo-sensor -n demo_secret` | attach `/dev/demo_secret`; used by `secret_client_t` only | any other path; any other type, `tetherd_exp_t` included |

With a type, `tetherd` needs no `on -A` abilities at all: the policy grants them.

## Policy off against policy on (AUDIT.3)

`tests/qnx/AUDIT.3.sh` (`evidence/AUDIT.3/`) runs right after a boot, when no policy is active
(`/proc/boot/secpol.bin` does not exist and `on -T` cannot open a policy). With the policy **off**, the same
`tetherd` binary started by root attaches `/net/rogue`, serves a peer mapped to `qnxuser` as uid 1000, and
lets A read a local service that `policy.yaml` exports by mistake. After `secpolpush`, the same commands
with the types (`on -T`) are refused: exit 1 naming the `allow_attach` rule, `setgroups failed: Operation
not permitted` naming the rule, and `EPERM` for the typed service (which still works on B for its own
client type). The binary's checksum is the same in both runs. The pushed policy stays active until reboot.

## Running it

```sh
make build                                               # also compiles the policy
scp build/x86_64/etc/tether-secpol.bin qnxuser@<node>:/tmp/
# on the node (root):
cp /tmp/tether-secpol.bin /data/tether/secpol.bin && chmod 0444 /data/tether/secpol.bin
secpolpush /data/tether/secpol.bin
ln -sP /data/tether/secpol.bin /proc/boot/secpol.bin     # `on -T` reads the policy from here
on -T tetherd_exp_t -u tether /data/tether/bin/tetherd -c /data/tether/etc/policy.yaml     # node B
on -T tetherd_proxy_t -u tether /data/tether/bin/tetherd -c /data/tether/etc/policy.yaml   # node A
sudo pidin -f a_nU                                       # shows the type of each process
```

`tests/qnx/M7.2.sh` runs these steps on both nodes. The policy is compiled as mutable (`secpolcompile -m`),
so a corrected policy can be pushed without a reboot. It stays active until the node reboots.

## Findings on QNX 8.0 (not obvious from the docs)

1. **Once any policy is pushed, attaching a path or creating a procmgr symlink needs a rule, even for an
   untyped root process.** Without the rules `allow_attach default /...;` and `allow_link default /...;`,
   untyped root got `Permission denied` for `resmgr_attach()` and `ln -sP`, and a re-link of
   `/proc/boot/secpol.bin` failed. This policy keeps those two rules so the untyped quick-start image keeps
   working (the full test suite passes with the policy active). A product system types every process
   (`mkqnximage --secpol=secure` with a policy made by `secpolgenerate`) and drops the two rules.
2. **Typed processes need the custom ability `network/jailroot` to create sockets.** io-sock checks it,
   and without it `socket()` fails with `EPERM`. Found with `secpolmonitor -a -p -O -o <file>`.
3. **Rules for `default` as the connecting type did not let untyped processes connect to a typed
   channel.** `allow default secret_t:channel connect;` had no effect: untyped processes got `EPERM`. A
   channel that untyped programs must reach is relabelled instead, as the proxy's is
   (`allow_attach tetherd_proxy_t /net/qnxqemu-b default;`).
4. **`secpol_get_type_name(NULL, id)` fails with `EINVAL`**, although the docs allow a NULL handle.
   `tetherd` opens the policy with `secpol_open(NULL, 0)` first (`src/tetherd/log.c` `sec_type_name()`).
5. A typed process, even root, has no `iofunc/read` override. The policy file therefore lives in a
   world-readable place (`/data/tether/secpol.bin`, mode 0444), not in the 0700 `/data/tether/etc`.

## Limits

- Node and path names in `config/secpol/tether.pol` are those of the test nodes. A deployment writes its
  own rules for its peers (one `allow_attach` per peer mount point) and its mapped uids.
- This is a policy for Tether's processes on an otherwise unconfined development image, not a
  whole-system policy. The untyped image can still attach any path, `/net/<peer>` included.
- Pushed at run time on the QEMU nodes; a product image puts a non-mutable policy in its IFS and pushes it
  at boot (`mkqnximage --secpol=secure --policy=<file>`).
