# Echo Show 8 (2nd generation) hardware notes

What we learned about the hardware of the Amazon Echo Show 8, 2nd generation (2021, codename
"athena", MediaTek MT8183) while running mainline Linux on it, and the kernel modules that came
out of that: hardware camera processing, video decoding and encoding, and the neural accelerator.

This is a companion to [TECHO5](https://github.com/HuskerMinion/techo5), which did the kernel port
these modules build on and has the installer. Start there if you want Linux on a unit. This
repository does not cover unlocking.

| Read | About |
| --- | --- |
| [Board](docs/board.md) | chips, connectors, test points, power input, photos |
| [Display and light sensor](docs/display.md) | panels, a backlight trap, GPU, the TCS3400 |
| [Audio](docs/audio.md) | four microphones, echo reference, amplifier |
| [Camera and ISP](docs/camera-isp.md) | sensor modes, driving the ISP through ChromeOS's firmware |
| [Video codecs](docs/video-codecs.md) | why mainline's decoder driver fails here, and what works |
| [VPU](docs/vpu.md) | booting the accelerator, running jobs on it |
| [Power and CPU idle](docs/power.md) | deep idle, wall measurements |
| [USB](docs/usb.md) | device mode as a sound card and camera, host mode without 5 V |
| [Kernel code](kernel/README.md) | what each module does, how to build and load it |

## State of the code

These are lab drivers, written for one board and one kernel version. They use fixed addresses,
private kernel structures and polling, and some failures need a reboot. They ran on real units.
This edition of the ISP module was changed for publication (it loads its tone curve from a file).
Its self-tests pass on a unit, but it has **not yet developed live camera pictures** in this form.

Everything here is at your own risk. A wrong write to a boot partition can leave a unit that
cannot be recovered.

## What is not here

No Amazon software, firmware, tuning, sounds or images, and no tools to extract them. Where a part
needs such a file, the page says so and you supply your own:

- **ISP tone curve and lens shading:** [tools/make-isp-files.py](tools/make-isp-files.py) makes
  neutral ones, or takes your own curve.
- **Video codec modules:** they serve the codec libraries from a unit's own Fire OS.
- **Speaker tuning:** TECHO5's installer reads it from the unit.

## Licences

There is no single licence for the whole repository:

- **MIT** ([LICENSE](LICENSE)): all Markdown documentation, the board photos, `tools/` and `kernel/modules/build.sh`.
- **GPL-2.0-only** ([text](LICENSES/GPL-2.0-only.txt)): everything else under `kernel/`, as part of or
  derived from the Linux kernel.

[PROVENANCE.md](PROVENANCE.md) says where each part came from, and credits the projects behind it.

Not affiliated with, or endorsed by, Amazon or MediaTek. Product names are their owners'
trademarks and are used only to say which hardware this is about.
