# Where everything came from

| Path | Origin | Licence |
| --- | --- | --- |
| All Markdown files (including `kernel/README.md`) and board photos | Ours. Facts first found by TECHO5 are marked in the text | MIT |
| `tools/make-isp-files.py` | Ours | MIT |
| `kernel/modules/build.sh` | Ours; follows the layout of TECHO5's kernel build | MIT |
| `kernel/modules/dip/direct.inc` | Adapted from ChromiumOS 5.10 (`mtk-mdp3-comp.c`, `mtk-mmsys.c`; MediaTek and the ChromiumOS authors). The queue set-up values are what MediaTek's MT8183 SCP firmware writes | GPL-2.0-only |
| `kernel/modules/dip/*.sed` | Edits to Linux's MDP3 driver; the message layouts follow ChromiumOS 5.10 `mtk-img-ipi.h` | GPL-2.0-only |
| `kernel/modules/dip/mutex.inc`, `watch.inc`, `verify.inc` | Ours, inserted into Linux's MDP3 driver (MediaTek) | GPL-2.0-only |
| `kernel/modules/dip/`, the rest | Ours. Request layout and constants from ChromiumOS 5.10 `isp_50/dip`; register facts from tests on the hardware and from studying how the original software programs it | GPL-2.0-only |
| `kernel/modules/vcodec/vdec_compat.c` | New code. Ioctl numbers and behaviour follow MediaTek's GPL driver `drivers/misc/mediatek/videocodec` | GPL-2.0-only |
| `kernel/modules/vpu/` | New code. Boot sequence and mailbox registers from MediaTek's GPL driver `drivers/misc/mediatek/vpu`, read in [jxlarrea/android_kernel_amazon_mt8183](https://github.com/jxlarrea/android_kernel_amazon_mt8183) | GPL-2.0-only |
| `kernel/modules/ov13855_lab/modes.py` | Ours. Sensor register values from MediaTek's GPL driver `ov13855mipiraw_Sensor.c`, in the same kernel tree | GPL-2.0-only |
| `kernel/camera/ov13855.c` | TECHO5, unchanged | GPL-2.0-only |
| `kernel/camera/ov13855-tables.inc` | TECHO5, unchanged. Register tables from Rockchip's kernel, `develop-6.1`, Copyright (C) 2021 Rockchip Electronics Co., Ltd. | GPL-2.0-only |
| `kernel/panel/` | TECHO5, unchanged. The panel start-up tables are from Amazon's published GPL-2.0 kernel for this device | GPL-2.0-only |
| `kernel/patches/scp-on.patch` | Ours, against TECHO5's device tree | GPL-2.0-only |
| `kernel/patches/patch-*.py` | Ours, against Linux's USB drivers | GPL-2.0-only |

## Source references

The eight files under `kernel/camera/` and `kernel/panel/` match the Git blobs in TECHO5's
[camera sources](https://github.com/HuskerMinion/techo5/tree/b6bce01a2311ba7052cf81ec889148bf61283186/tools/linux/athena/kernel/src/camera),
[panel selector](https://github.com/HuskerMinion/techo5/tree/b6bce01a2311ba7052cf81ec889148bf61283186/tools/linux/athena/kernel/src/panel) and
[panel patches](https://github.com/HuskerMinion/techo5/tree/b6bce01a2311ba7052cf81ec889148bf61283186/tools/linux/athena/kernel/patches/panel).
The C sources and register tables carry GPL-2.0 identifiers. The five patches have no
individual licence headers; TECHO5's
[NOTICE](https://github.com/HuskerMinion/techo5/blob/b6bce01a2311ba7052cf81ec889148bf61283186/NOTICE)
puts them under GPL-2.0, like the kernel they modify.

The following revisions identify reference material. Only `modes.py` records the exact
MediaTek revision used. The ChromiumOS and Rockchip links are comparison snapshots.

- ChromiumOS 5.10 [mtk-mdp3-comp.c](https://chromium.googlesource.com/chromiumos/third_party/kernel/+/9a19722e722f595a7b788ec4549eccbbd9efddf9/drivers/media/platform/mtk-mdp3/mtk-mdp3-comp.c)
  and [mtk-mmsys.c](https://chromium.googlesource.com/chromiumos/third_party/kernel/+/9a19722e722f595a7b788ec4549eccbbd9efddf9/drivers/soc/mediatek/mtk-mmsys.c) are the basis for `direct.inc`.
  The [mtk-img-ipi.h](https://chromium.googlesource.com/chromiumos/third_party/kernel/+/9a19722e722f595a7b788ec4549eccbbd9efddf9/drivers/media/platform/mtk-mdp3/mtk-img-ipi.h) layout is
  Copyright (c) 2021 MediaTek Inc. (Holmes Chiou and Ping-Hsun Wu).
- Rockchip [OV13855 driver](https://github.com/rockchip-linux/kernel/blob/77168c8d5ab82399f65a80e9f807b50ba37cf483/drivers/media/i2c/ov13855.c)
  is the source of the tables imported via TECHO5.
- MediaTek [sensor source](https://github.com/jxlarrea/android_kernel_amazon_mt8183/tree/51ff70e90e7331e953bcb56fac3f495212a4c836/drivers/misc/mediatek/imgsensor/src/common/v1_1/ov13855_mipi_raw/ov13855mipiraw_Sensor.c),
  [video codecs](https://github.com/jxlarrea/android_kernel_amazon_mt8183/tree/51ff70e90e7331e953bcb56fac3f495212a4c836/drivers/misc/mediatek/videocodec) and [VPU](https://github.com/jxlarrea/android_kernel_amazon_mt8183/tree/51ff70e90e7331e953bcb56fac3f495212a4c836/drivers/misc/mediatek/vpu) are in the Amazon kernel mirror.

## Thanks

- [TECHO5](https://github.com/HuskerMinion/techo5) (HuskerMinion and contributors): the athena
  kernel port, installer and much of the board knowledge. Its non-kernel code is MIT
  ([text](LICENSES/MIT-TECHO5.txt)).
- [techo5-athena](https://github.com/HuskerMinion/techo5-athena): board photos and the serial pads.
- [vpavlin/mt8183-camera](https://github.com/vpavlin/mt8183-camera) and BayLibre: the MT8183
  camera receive drivers TECHO5's kernel uses, which our camera work runs on.
- [ChromiumOS](https://chromium.googlesource.com/chromiumos/third_party/kernel/) and MediaTek: the
  published MT8183 ISP, MDP and VPU drivers, and the SCP firmware in linux-firmware.
- [jxlarrea](https://github.com/jxlarrea/android_kernel_amazon_mt8183): the device's GPL kernel source.
- Rockchip, for the published OV13855 tables.

## Method

Some register facts came from studying how the original software drives the hardware. Only what
the hardware itself needs is stated, in our own words and code. No disassembly, decompiled code,
tuning tables or files from Fire OS are included.

Think something here is miscredited or should not be here? Please open an issue.
