# Camera and ISP

The camera is an OmniVision OV13855 on four CSI-2 lanes. TECHO5's kernel receives its raw frames
through CAMSV, which writes them to memory and skips the image processor (ISP). Developing them on the
CPU takes about six cores at 1080p. This page is about using the ISP instead.

| 1080p output | Frame rate | CPU |
| --- | ---: | ---: |
| CPU | 45 | 617% |
| ISP | 60 | 118% |

Both rows include reading the sensor and metering, where 100% is one core.

## Sensor modes

[`modes.py`](../kernel/modules/ov13855_lab/modes.py) adds two modes to TECHO5's sensor driver:

| Mode | Measured | |
| --- | ---: | --- |
| 4224 x 3136 | 14 to 15 fps | full sensor (TECHO5) |
| 2112 x 1568 | 28 to 30 fps | binned 2 x 2 (TECHO5) |
| 1920 x 1080 | 60 fps | centre of the binned picture (ours) |
| 1024 x 768 | 120 fps | 4 x 4 sampling (ours) |

## The route through the ISP

The part used here is the DIP, at `0x15022000`. A frame passes through these steps:

1. The SCP co-processor runs **ChromeOS's** firmware, `mediatek/mt8183/scp.img` from linux-firmware.
   Amazon's own is not used. `scp-on.patch` gives it its memory.
2. `dip_lab` asks the SCP to plan a frame. The answer is a tile layout and a list of commands.
3. The module checks the plan, adds lens shading, and reuses the plan for every frame.
4. Linux's command queue (GCE) runs it. The result leaves through the display scaler as NV12.

Things that took time to find:

- **The message layout differs from mainline's.** The firmware expects ChromeOS 5.10's structures.
  `kukui.sed` and `response.sed` make the changes.
- **Routing entries come back with subsystem 0.** The queue needs 1 there for the MMSYS registers.
- **The plan reserves no lens-shading input.** Add the table's address to the command list, set DMA
  enable bit 2 and layout bit 3 (at `0x58`), and add two words to each tile. The strength register at
  `0x1350` must not be 0, or a varying table does nothing.
- **Every memory port must go through the IOMMU.** One left out reads the wrong memory.
- **After a timeout, reboot.** The module keeps its memory on purpose, since the hardware may still be
  using it.

### Queue start-up values

`dip_init_queue()` writes a few dozen values before the first frame if the firmware has not. They are
set-up for the ISP's 25 DMA channels: how much of each buffer (32, 64 or 128 entries) to use, and how
empty or full it may get before the channel asks for priority on the memory bus. They keep data
flowing in time and have no effect on how the picture looks.

## Using the module

Load it with `stream=1`, `tone_curve=` and `calibration_dir=` (see [the kernel page](../kernel/README.md)).
`/dev/athena-isp` then takes one user at a time:

| Call | |
| --- | --- |
| `ioctl 'D' 0`, value 720, 768 or 1080 | start, with that output height |
| `mmap` | the NV12 output, read-only |
| `ioctl 'D' 1` | develop one raw frame: address, shading table 26 to 32, gains, colour matrix |
| `ioctl 'D' 2` | settings for the optional blocks, as register and value pairs |
| `ioctl 'D' 3` | a 384 x 216 brightness map for local contrast |

- **Input** is packed 10-bit BGGR: 1920 x 1080 for the 720 and 1080 outputs, 1024 x 768 for 768.
- **Gains** are four values where 512 is 1, in BGGR order.
- **The colour matrix** is nine signed values where 512 is 1, in RGB rows.
- **Output** is full range. Convert it if your encoder expects limited range.

The module sets no white balance, exposure or colour: your program must. The structures are in
`stream.inc` and `blocks.inc`.

### You supply the curve and the lens tables

    tools/make-isp-files.py isp-files                      # sRGB curve, no lens correction
    tools/make-isp-files.py isp-files --curve mine.txt     # your own 193 points

| File | Contents, after an 8-byte name |
| --- | --- |
| `tone-curve.bin` | `ATHTONE1`, then 193 16-bit values, 0 to 1023, never falling |
| `lens-shading.bin` | `ATHLSC01`, one table (number 32), then 14,720 bytes used only by the self-test |
| `lens-shading-ratios.bin` | `ATHLSR01`, six tables, for numbers 26 to 31 |

A table is a 16 x 16 grid. Each cell has four colours in BGGR order, and each colour has 12 16-bit
words: eleven polynomial terms and a constant, where 4096 is a gain of 1. The polynomial is written out in
`channel()` in `calibration.inc`. The seven tables let you use less correction as the sensor's gain,
and so its noise, goes up.

Seven tables of a constant 4096 correct nothing. The corners will be darker, which is normal for this lens.

### Optional blocks

`blocks.inc` lists the registers a program may set, for noise, sharpening, demosaicing, grain and local
contrast. All but demosaicing are off until set. We publish no settings for them: ours came from Fire OS.

- For grain, also set the two seed words at `0x529c` and `0x52a0`. The module replaces the low 16 bits
  of the first in every frame.
- For local contrast, also set the four brightness steps at `0x2118` and `0x211c`, two to a word.
- Settings chosen before the start decide the tile layout, since each filter widens the overlap.
- Each noise filter waits for its lens-distance block. Without it the frame never ends.
- The filter that compares with the previous frame needs two more buffers. The module makes them.

### The demosaicing word at `0x1588`

The SCP firmware sets it to `0x35`, which overexposes the picture: a grey ramp came out up to
99 of 255 levels off.
We tried all 256 values of its low byte on made-up grey pictures (a ramp, sharp edges and noise):

- 136 values keep the ramp within 1 level. All but 8 of them have bit 5 clear.
- Bits 6 and 7 change nothing, nor does any higher bit when set alone.
- Of the values that work, `0x02` gave the least false colour, so the module uses it. The best few differ
  by very little.
- The low byte of the word at `0x1594` changed nothing, with `0x1588` at 0.

On a detailed photo and a test chart sent through the ISP, `0x02` stayed close to the original. We have not
compared values on live camera scenes. A program can set the word itself.

## Self-tests

Loaded with `stream=0 plan=1 packet=1 execute=1`, the module develops made-up frames, with no camera,
and checks them against the curve you loaded. Add `lens=1` for the shading grid, and `frames=600` for timing.
The original measured 5.0 ms a frame for 1080p in and 720p out, and 5.2 ms with real lens tables.
