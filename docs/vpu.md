# VPU: the neural accelerator

The MT8183 has a Cadence DSP with two cores that Fire OS uses for face detection.
[`kernel/modules/vpu`](../kernel/modules/vpu) boots core 0 under mainline Linux and runs jobs on it.

The module carries no firmware. The bootloader loads the unit's own VPU firmware into reserved
memory, and the module finds it through the device tree (`/vpu_core0`).

## How it starts

1. The bootloader's `bin-phy-addr` and `bin-size` must match a `no-map` reservation. A directory of
   the programs starts at offset `0x29e0000`.
2. Power domain 13 and five clocks go on. The core's registers are at `0x19180000`.
3. The secure call `0xc200051e` is made before and after the reset, and the core is released.
4. Commands go through mailbox registers from `0x150`, four bytes each:

| Command | |
| --- | --- |
| 0x40 | set up the log area |
| 0x01 | load a program |
| 0x22 | run a request |

**Wait for word 17 to acknowledge each command.** The interrupt bit alone gave false completions.
Leave 500 to 750 microseconds between that and stalling the core.

## Loading the module

`stage` sets how far it goes, so a new board can be tried one step at a time: 0 only reads the
directory, 1 powers the core, 2 boots it, 3 loads a program, 4 asks for its buffer sizes, and
5 registers a device.

| | `stage=5` | `stage=5 apunn=1` |
| --- | --- | --- |
| Device | `/dev/vpu-face` | `/dev/vpu-apunn` |
| Program | face detector | neural network runner (APUNN) |
| Write | 567,000 bytes: a 630 x 300 RGB image pyramid | a compiled job, below |
| Read | 790,400 bytes: 40 x 19 x 520 signed 16-bit scores | the reply and results |

Turning a picture into the pyramid, and scores into boxes, is done by a library in Fire OS that is not
here. The APUNN route runs your own networks, but you need something to compile them into commands.

`policy` decides when the core powers down: 0 rebuilds everything for each job, 1 powers down after
each, 2 after 2.5 s idle and 3 (the default) after 0.5 s idle.

## APUNN jobs

Open the device once, as root with `CAP_SYS_RAWIO`. One write is one job, little-endian 32-bit
words with no padding:

1. flags (0 or 4), command bytes, reply bytes, number of mappings
2. 16 bytes of options
3. the command
4. for each mapping: kind (1 input or output, 3 workspace or constants), length, then its data

A command or reply can be 1 MiB, with up to 512 mappings, all within 8 MiB. Read back the reply, then
each mapping in order. The device also has a shorter form for repeating a job: with a 4-byte reply and
all the kind 1 mappings at the end, later writes hold only the first one's data (the input), and reads
return the 4-byte reply and the others.

**Run only jobs you trust.** The commands are opaque, and the module cannot check what memory the DSP
touches.

## Measured

| Face detection, one frame | Time | CPU time |
| --- | ---: | ---: |
| Core kept on (policies 2 and 3) | 15 ms | 4 to 5 ms |
| Power cycled each frame (policy 1) | 33 to 35 ms | 14 to 15 ms |

At five frames a second it added 0.02 to 0.09 W, which is close to the meter's noise. Starting the core
sometimes fails, for reasons we have not found, so frequent power cycling is less reliable.
