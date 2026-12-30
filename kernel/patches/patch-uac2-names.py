#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""f_uac2: name the streaming interfaces after the function.

The USB sound function names its streaming interfaces "Playback Inactive", "Playback Active",
"Capture Inactive" and "Capture Active", whatever configfs says. macOS shows a sound device by the
name of its streaming interface, so any device made of this function is listed there as "Playback
Inactive". They take function_name (configfs) instead, which is the device's own name.

Usage: patch-uac2-names.py KTREE   (idempotent)
"""
import re
import sys

path = sys.argv[1] + "/drivers/usb/gadget/function/f_uac2.c"
s = open(path).read()
if "athena: named after the function" not in s:
    s, n = re.subn(r'(strings_fn\[STR_AS_(?:OUT|IN)_ALT[01]\]\.s = )"(?:Playback|Capture) (?:Ina|A)ctive";',
                   r"\1uac2_opts->function_name;", s)
    assert n == 4, n
    first = "\tstrings_fn[STR_AS_OUT_ALT0].s"
    assert s.count(first) == 1
    s = s.replace(first, "\t/* Modified by d1scolor on 2026-12-23 for athena: named after the function, as macOS shows these */\n" + first)
    open(path, "w").write(s)
print("patched")
