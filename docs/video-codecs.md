# Video codecs

The MT8183 has a video decoder (`0x16000000`) and an encoder (`0x17020000`).

## Why mainline's decoder driver does not work here

`mtk-vcodec-dec` lets the SCP co-processor program the decoder. On this board, with ChromeOS's SCP
firmware running, **the SCP's writes to the decoder's registers never arrive, while the main CPU's
do.** Power, clocks, IOMMU and the SCP's address mapping are all correct. The likely reason is a bus
rule set by the secure firmware, which Linux cannot change.

Fire OS drives the decoder from the main CPU instead, in a 32-bit user-space library. That route works.

## What works

[`vdec_compat.c`](../kernel/modules/vcodec/vdec_compat.c) gives those libraries the `/dev/Vcodec`
they expect: hardware lock, interrupt wait, power, register mapping and DMA buffers. Built a second
time with `VENC_COMPAT`, it does the same for the encoder as `/dev/VencLab`.

**You need the codec libraries from your own unit's Fire OS. They are not here and must not be
shared.** They also need a 32-bit Android runtime in a chroot, and a small replacement for `libion`
over this module's `'V'` ioctls. We do not publish ours at present.

- The addresses the library calls "physical" are the IOMMU addresses this module returns. A buffer
  is mapped at an `mmap` offset equal to its address.
- The libraries identify the chip from `/proc/device-tree/chosen/atag,devinfo`. A chroot that mounts
  only `/proc` leaves that link broken, and the process then crashes at random near address
  `0xddeeaadd`. Bind that file into the chroot, read-only. Crashes at start went from 31 of 120 to
  0 of 120 for the decoder, and from 10 of 83 to 0 of 83 for the encoder.
- For H.265, put the compressed input in uncached memory. With cached input, slices failed at random.

## Limits and speed

| | |
| --- | --- |
| Decode, H.264 and H.265 | up to 2048 x 1088 |
| Encode, H.264 | up to 1920 x 1088; larger sizes never finish |
| Decode speed, H.264, one stream | 640x360: 182 fps; 720p: 125 fps; 1080p: 80 fps |
| Encode speed, 1080p, every frame a key frame | about 14.4 ms a frame, so 60 fps is just possible |
| Encode speed, 1080p, groups of 60 | 44 to 50 fps |

**Output format:** NV12 in tiles. Brightness tiles are 16 x 32 pixels, and the interleaved colour
tiles 16 x 16, in row order, after the padded brightness plane. After untiling, test clips matched
FFmpeg byte for byte.

## Is it worth it?

Often not. Ten small camera streams decoded faster on the CPU than on the decoder, and four streams
drew about the same power: 5.01 W by hardware, 4.96 W by CPU. With FFmpeg on the CPU and drawing by
the GPU, 1080p30 plays without drops in both formats. The encoder is the more useful half: it made
1080p60 possible.

## JPEG

The JPEG encoder works on mainline's `mtk-jpeg` driver, with a fix in TECHO5.
