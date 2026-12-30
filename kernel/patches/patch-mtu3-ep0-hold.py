#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""mtu3: hold a control request's data until the function asks for it.

The data of a control-OUT request comes right after its setup packet. The driver stalled the
endpoint if the function had not queued a request for it by then. A function that answers from
userspace (f_uvc, for the camera's probe and commit) queues it some 100 us later, so whether the
computer could start the camera was a race. The packet now stays in the FIFO, which makes the
controller NAK the host, and is read when the request is queued. A stall in the meantime takes the
packet away with it.

Usage: patch-mtu3-ep0-hold.py KTREE   (idempotent)
"""
import sys

base = sys.argv[1] + "/drivers/usb/mtu3/"


def patch(name, pairs):
    s = open(base + name).read()
    for old, new in pairs:
        if new in s:
            continue
        assert s.count(old) == 1, (name, old, s.count(old))
        s = s.replace(old, new)
    notice = "/* Modified by d1scolor on 2026-12-23 for Athena control requests. */"
    if "for Athena control requests. */" not in s:  # whatever date it carries
        s = s.replace("\n", "\n" + notice + "\n", 1)
    open(base + name, "w").write(s)


patch("mtu3.h", [(
    "	unsigned delayed_status:1;\n",
    "	unsigned delayed_status:1;\n	unsigned ep0_rx_held:1; /* athena: OUT data waits for its request */\n",
)])
patch("mtu3_gadget_ep0.c", [
    (
        "	/* read packet and ack; or stall because of gadget driver bug */\n	if (req) {\n",
        "	/* athena: not asked for yet: the FIFO keeps it (NAK) until ep0_queue() */\n"
        "	if (!mreq) {\n		mtu->ep0_rx_held = 1;\n		return;\n	}\n	mtu->ep0_rx_held = 0;\n\n"
        "	/* read packet and ack; or stall because of gadget driver bug */\n	if (req) {\n",
    ),
    (
        "	/* clean up any leftover transfers */\n",
        "	mtu->ep0_rx_held = 0;\n\n	/* clean up any leftover transfers */\n",
    ),
    (
        "	if (mtu->ep0_state == MU3D_EP0_STATE_TX)\n		ep0_tx_state(mtu);\n",
        "	if (mtu->ep0_state == MU3D_EP0_STATE_TX)\n		ep0_tx_state(mtu);\n"
        "	else if (mtu->ep0_state == MU3D_EP0_STATE_RX && mtu->ep0_rx_held)\n		ep0_rx_state(mtu);\n",
    ),
])
s = open(base + "mtu3_gadget_ep0.c").read()
head = s.index("static void ep0_stall_set(")
body = s.index("{\n", head)
end = s.index("\n}\n", body)
print(s[head:end])
line = "	csr = mtu3_readl(mbase, U3D_EP0CSR) & EP0_W1C_BITS;\n"
held = "	/* athena: the held packet goes with the stall */\n	if (set && mtu->ep0_rx_held) {\n		pktrdy |= EP0_RXPKTRDY;\n		mtu->ep0_rx_held = 0;\n	}\n"
if held not in s:
    assert s[body:end].count(line) == 1
    at = s.index(line, body)
    s = s[:at] + held + s[at:]
    open(base + "mtu3_gadget_ep0.c", "w").write(s)
print("patched")
