# Audio

The kernel side (AFE patches, machine driver, device tree) is TECHO5's.

| Part | |
| --- | --- |
| Microphones | four, through a TI ADC5140 converter |
| Speakers | TI TAS5805M stereo class-D amplifier, I2C address 0x2d |

| ALSA device (TECHO5's kernel) | |
| --- | --- |
| `hw:0,0` | playback |
| `hw:0,1` | what is being sent to the amplifier: the reference for echo cancelling |
| `hw:0,2` | the four microphones: 4 channels, 32-bit, 96 kHz |

## Microphones

Seen from the front (TECHO5's finding): channel 3 is front left and channel 2 front right, under the
two holes in the button strip. Channels 0 and 1 are back left and back right, under the fabric. The four
form a rectangle about 20 mm wide and 22 mm deep.

- Speech across a room arrives about 20 dB quieter than people expect of a recording. It needs
  levelling before anyone listens to it.
- The mute button cuts the microphones in hardware. Software can see it (`SW_MUTE_DEVICE`) but
  cannot undo it.

**With WebRTC's AEC3,** delay the microphones by 20 ms. The reference is captured in step with them, and
AEC3's delay search fails when the delay is close to zero.

## Amplifier

- It needs a register set-up for the speakers. The factory one is Amazon's, so it is not here.
  TECHO5's installer reads it from the unit. Without it the amplifier stays off.
- **Its driver loads that set-up over I2C each time a stream starts, and about 280 ms of sound is
  lost.** Start the stream early with silence, or keep it open. We wait 500 ms and keep it warm
  for 30 s.
- The digital volume control runs in 0.5 dB steps, with 110 as 0 dB.
