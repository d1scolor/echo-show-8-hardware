# Power and CPU idle

## At the wall

Readings from one wall meter on one unit, so treat small differences as noise. Idle readings alone
drifted by 0.06 W.

| State | Watts |
| --- | ---: |
| Idle, backlight off | about 2.0 |
| Idle, full brightness | about 4.5 |
| Same, reading raw 1080p60 camera frames | 4.9 |
| Same, camera and ISP making 720p60 video | 5.4 |

## Deep CPU idle

The PSCI idle states (`cpu-sleep`, `cluster-sleep`) hang the unit within seconds if they are simply
enabled. They work after two steps, which the stock kernel also takes at boot.

**1. Start the SPM's power program** with three secure calls, in this order:

| Call | Arguments | |
| --- | --- | --- |
| `0xC2000228` | 0, 2 | choose the program the bootloader left in memory |
| `0xC2000220` | 0, 0 | initialise |
| `0xC2000220` | 1, 0x8418 | run, with memory and core voltage scaling left off |

**2. Tell the idle controller about the cores.** In mailbox 3 at `0x10480000`, where slot N is at
4 x N: write 0 to slot 12 (isolated cores), then 0xff to slot 7 (available cores).

With both done, all eight cores spent about 95% of an idle period in `cpu-sleep`, and
`cluster-sleep` worked on both clusters. This was tested with a trial module. No driver for it is
included here, because **the saving is small**. Switching idle off and on, on one unit with its software
running:

| | Idle off | Idle on | Saving |
| --- | ---: | ---: | ---: |
| Screen off | 2.00, 2.00 W | 1.95, 1.94 W | about 0.055 W |
| Screen on, full brightness | 4.46, 4.39 W | 4.40, 4.32 W | about 0.03 W, within the noise |

The cores were in deep idle 70 to 76% of the time. It ran for about 10 minutes without a hang, so
long-term stability is not known.

**CPU hotplug is one-way.** A core can be taken offline, but bringing it back times out after about
5 seconds, even with the steps above. The secure firmware reports success and the core never runs
the kernel's code. Leave all cores online and use deep idle.

## Temperature readings

The secure firmware hides the calibration fuses from Linux, so mainline's thermal driver reads
several degrees off. The bootloader leaves a copy in `/chosen` as `atag,devinfo`. TECHO5 has a patch
that uses it.
