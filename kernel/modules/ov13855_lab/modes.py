# SPDX-License-Identifier: GPL-2.0
"""Generate an out-of-tree Athena OV13855 trial driver. Never modify upstream."""
from pathlib import Path
import re
import sys

src, dst = map(Path, sys.argv[1:])
driver = (src / 'ov13855.c').read_text()
tables = (src / 'ov13855-tables.inc').read_text()
preview = tables.split('ov13855_2112x1568_regs[] = {')[1].split('};')[0]
base = {int(a,16): int(b,16) for a,b in re.findall(
    r'CCI_REG8\((0x\w+)\), (0x\w+)', preview)}

# Refuse to synthesize modes from a different preview clock or readout.
if [base[r] for r in (0x0302, 0x0303, 0x380c, 0x380d, 0x3814, 0x4837)] != [
        0x5a, 1, 4, 0x62, 3, 0x1c]:
    raise ValueError("unexpected preview table")
if driver.count('.name = "ov13855"') != 1 or '2244, .vts = 0x0c89' not in driver:
    raise ValueError("unexpected sensor driver")

# Copyright (C) 2015 MediaTek Inc., GPL-2.0: ov13855mipiraw_Sensor.c, hs_video_setting vs preview_setting
# jxlarrea/android_kernel_amazon_mt8183 @ 51ff70e90e7331e953bcb56fac3f495212a4c836
# Keep the working 24 MHz preview PLL, HTS, 270 MHz link and D-PHY timing.
# 96.3 k lines/s yields approximately 120 or 60 fps at 804 or 1605 lines.
fast = {
    0x3501:0x20, 0x3662:0x08, 0x3714:0x30, 0x37c2:0x2c,
    0x37d9:0x06, 0x37e4:0x36, 0x3801:0x40, 0x3803:0x40,
    0x3805:0x5f, 0x3807:0x5f, 0x3811:4, 0x3813:4, 0x3814:7,
    0x3816:7, 0x3820:0xac, 0x3827:0x48, 0x3829:3, 0x4009:5,
    0x4050:2, 0x4051:5, 0x4902:2,
}
# Centered crop of the 2x2 mode. Keep the original optical margins.
hd = {0x3501:0x40}
for reg, value in [(0x3800,192),(0x3802,8+488),(0x3804,0x109f-192),
                   (0x3806,0xc4f-488)]:
    hd.update({reg:value>>8, reg+1:value&255})

modes = ''
for w,h,vts,changes in [(1024,768,804,fast),(1920,1080,1605,hd)]:
    regs = base | changes
    for reg,value in [(0x3808,w),(0x380a,h),(0x380e,vts)]:
        regs[reg],regs[reg+1] = value>>8, value&255
    name = f'ov13855_{w}x{h}_regs'
    tables += f'\nstatic const struct cci_reg_sequence {name}[] = {{\n'
    for reg,value in regs.items():
        tables += f'\t{{ CCI_REG8(0x{reg:04x}), 0x{value:02x} }},\n'
    tables += '};\n'
    modes += f'''
    {{
        .width = {w}, .height = {h}, .line = 2244, .vts = {vts},
        .link_freq_index = 1, .regs = {name}, .num_regs = ARRAY_SIZE({name}),
    }},'''
idx = driver.index('\n};',driver.index('ov13855_modes[]'))
driver = driver[:idx] + modes + driver[idx:]
driver = driver.replace('.name = "ov13855"', '.name = "ov13855_lab"')
notice = '/* Modified by d1scolor on 2026-12-15 and 2026-12-16 to add Athena trial modes. */'
for name, source in [('ov13855_lab.c', driver), ('ov13855-tables.inc', tables)]:
    # Keep the upstream SPDX identifier on the first line.
    (dst/name).write_text(source.replace('\n', '\n' + notice + '\n', 1))
(dst/'Makefile').write_text('obj-m := ov13855_lab.o\n')
