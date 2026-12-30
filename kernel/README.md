# Kernel code

Modules and patches for mainline Linux 6.18 on the Echo Show 8, 2nd generation. They build against
[TECHO5's athena kernel](https://github.com/HuskerMinion/techo5/tree/main/tools/linux/athena/kernel),
not a plain kernel.org tree. We used 6.18.68; TECHO5 was at 6.18.56 when we took its patches.

| Module | From | |
| --- | --- | --- |
| `dip_lab` | `modules/dip` | the camera's image processor: raw frames in, NV12 out ([how](../docs/camera-isp.md)) |
| `dip_status` | `modules/dip` | prints the ISP's state after a stall |
| `ov13855_lab` | `modules/ov13855_lab` | the sensor driver with 1920 x 1080 and 1024 x 768 modes |
| `vdec_compat`, `venc_lab` | `modules/vcodec` | the video decoder and encoder, for Fire OS's codec libraries ([how](../docs/video-codecs.md)) |
| `vpu_catalog` | `modules/vpu` | the neural accelerator ([how](../docs/vpu.md)) |

| Folder | |
| --- | --- |
| `patches/` | our changes to the kernel: the SCP switched on, and three USB device fixes ([why](../docs/usb.md)) |
| `camera/` | TECHO5's OV13855 driver, which `ov13855_lab` is generated from |
| `panel/` | TECHO5's panel patches and panel selection, for reference. Its kernel has them already |

## Build

1. Get TECHO5 and apply the device tree change for the ISP. The path in the patch is TECHO5's:

       git apply /path/to/kernel/patches/scp-on.patch

2. Build its kernel, and keep the built tree. For the USB fixes, run each `patches/patch-*.py KTREE`
   on the unpacked tree first.
3. Build the modules on Linux with an aarch64 cross compiler:

       kernel/modules/build.sh KTREE OUT

**Load the modules only on the kernel built from that same tree.** They copy private structures from it,
and a mismatch can hang the unit.

The configuration needs `MTK_SCP`, `RPMSG_MTK_SCP` and the camera options that TECHO5 sets. MDP3 is
built from a changed copy, so leave the kernel's own off.

## Load the camera path

The SCP's firmware is `mediatek/mt8183/scp.img` from
[linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git), under
MediaTek's licence there. Put it in `/lib/firmware/mediatek/mt8183/`. We used tag `20260916`.

    tools/make-isp-files.py isp-files        # on your computer; copy the folder to the unit

    # on the unit, with nothing using the camera
    insmod ov13855_lab.ko
    echo 2-0036 > /sys/bus/i2c/drivers/ov13855/unbind
    echo 2-0036 > /sys/bus/i2c/drivers/ov13855_lab/bind
    insmod mtk_scp_ipi.ko; insmod mtk_rpmsg.ko; insmod mtk_scp.ko
    cat /sys/class/remoteproc/remoteproc0/state        # wait for "running"
    insmod mtk-cmdq-helper.ko; insmod mtk-mdp3.ko
    insmod dip_lab.ko stream=1 tone_curve=$PWD/isp-files/tone-curve.bin calibration_dir=$PWD/isp-files

`dip_lab` refuses to load without a tone curve. If it reports a stall, reboot; do not unload it.

## Licence

This README and `modules/build.sh` are MIT licensed. The remaining kernel files are GPL-2.0-only.
If you distribute built modules or a kernel, one way to comply with
[GPLv2 section 3](../LICENSES/GPL-2.0-only.txt) is to include the complete corresponding source,
including the matching upstream sources, configuration, patches and build and installation scripts.
This repository alone does not contain the full kernel source. Credits are in [PROVENANCE.md](../PROVENANCE.md).
