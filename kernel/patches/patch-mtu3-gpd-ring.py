#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""mtu3: room for a USB camera's requests in an endpoint's queue.

An endpoint's ring holds 64 descriptors, one kept free. The UVC function queues a request for
every microframe of a picture, and 32 more: 299 at 30 pictures a second, 566 at 15. The 64th is
refused with EAGAIN, which f_uvc does not try again: the request is lost, and with it the word
that its picture is done, so the video stops at the first pictures. With 1024, all of them fit
(16 bytes each: 16 KB an endpoint).

Usage: patch-mtu3-gpd-ring.py KTREE   (idempotent)
"""
import sys

path = sys.argv[1] + "/drivers/usb/mtu3/mtu3_qmu.h"
s = open(path).read()
old = "#define MAX_GPD_NUM		64\n"
notice = "/* Modified by d1scolor on 2026-12-23 for Athena USB video. */\n"
new = "/* athena: room for f_uvc's requests, one a microframe */\n#define MAX_GPD_NUM		1024\n"
if new not in s:
    assert s.count(old) == 1
    open(path, "w").write(s.replace(old, notice + new))
print("patched")
