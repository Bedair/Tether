# Sources

Every claim in the README, Devpost text and video needs a source here. Collected 19-20 Nov 2026; re-check before use.

## Qnet removal and community need
- QNX 8.0 discontinued networking features (Qnet removed with io-pkt): https://www.qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/networking.html
- QNX 8.0 discontinued general features: https://www.qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/general.html
- Hacker News, QNX staff on the decision ("cons outweighed the pros", secondhand): https://news.ycombinator.com/item?id=46398201
- (Removed 2026-11-22, AUDIT.1: https://news.ycombinator.com/item?id=42079460 was cited for "a user calling Qnet's removal a major loss"; it is a 2024 licensing thread and no comment in it mentions Qnet.)
- Matteo Golin, Qnet blog post ("I very much hope they bring it back at some point, since it was an incredibly powerful tool."; read 2026-11-22): https://linguini1.github.io/blog/2025/06/03/qnet.html
- OpenQNX, "QNX 8.0 is free now" (user ger, 20 Nov 2024: "Now, with QNX8 we have lost QNET, and the ability to share IRQ's within one thread"; "A lot has been lost in recent years - things that made QNX unique."; read 2026-11-22): https://forums.openqnx.com/t/topic/47580

## Qnet weaknesses
- QNX Qnet security documentation ("It does no authentication beyond getting a user ID from the incoming connection"; read 2026-11-22): https://www.qnx.com/developers/docs/6.6.0.update/com.qnx.doc.neutrino.user_guide/topic/security_Qnet.html
- CVE-2017-3891 write-up: https://samvartaka.github.io/exploitation/2017/12/08/qnx-qnet
- Recon 2018, Dissecting QNX: https://recon.cx/2018/brussels/resources/slides/RECON-BRX-2018-Dissecting-QNX.pdf
- Qnet architecture (6.4.1): https://www.qnx.com/developers/docs/6.4.1/neutrino/sys_arch/qnet.html
- Networked message-passing differences ("ConnectAttach() returns success regardless of whether the node is alive or not"; "MsgDeliverEvent() isn't guaranteed reliable"; MsgReceive() may not receive all the data; read 2026-11-22): https://qdn.qnx.com/developers/docs/7.1/com.qnx.doc.neutrino.getting_started/topic/s1_msg_netdiff.html
- OpenQNX, MsgReplyv blocked forever over Qnet (2012; cause not found in the thread, not a dead-node case; read 2026-11-22): https://forums.openqnx.com/t/topic/7291
- OpenQNX, MsgDeliverEvent and Qnet: https://forums.openqnx.com/t/topic/28777

## QNX 8.0 APIs relied on
- resmgr_attach (directory flag, abilities): https://qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/r/resmgr_attach.html
- Returning and replying, _RESMGR_NOREPLY: https://qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/read_write_RETURNandREPLY.html
- Handling client unblocking: https://qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/signals_HANDLING_UNBLOCKING.html
- Handling devctl: https://qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.resmgr/topic/messages_HANDLING_devctl.html
- Cryptography for developers (OpenSSL, qcrypto): https://qnx.com/developers/docs/8.0/com.qnx.doc.security.system/topic/manual/crypto_developers.html
- QEMU Quick Start Target Image: https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.target_images/topic/qsti_qemu/getting_started.html
- mkqnximage: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/m/mkqnximage.html
- resmgr_open_bind (uses ctp id and info; thread safe): https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/r/resmgr_open_bind.html
- iofunc_stat, iofunc_stat_format (only _STAT_FORM_T64_2008 on 8.0): https://qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/i/iofunc_stat.html
- Using _NTO_MI_UNBLOCK_REQ: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.getting_started/topic/s1_msg_nto_mi_unblock_req.html
- Quick-start default login (qnxuser/qnxuser): https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.qnxeverywhere/topic/qsti/interacting-with-the-system.html

## Contest
- Official rules: https://qnx.devpost.com/rules
- Press release: https://qnx.software/en/press-release/2026/qnx-launches-global-developer-hackathon
