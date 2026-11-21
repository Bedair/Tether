/* SPDX-License-Identifier: Apache-2.0 */
/* tether CLI: one function per subcommand, each returns the process exit status. */
#ifndef TETHER_CLI_H
#define TETHER_CLI_H

int cmd_check_policy(int argc, char **argv);
int cmd_keygen(int argc, char **argv);
int cmd_fingerprint(int argc, char **argv);
int cmd_audit(int argc, char **argv);
int cmd_status(int argc, char **argv);
int cmd_ls(int argc, char **argv);
int cmd_ping(int argc, char **argv);

#endif
