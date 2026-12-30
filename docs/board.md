# Board

Taken from one unit, opened in December 2026: the main board (both sides, tape off), the microphone board and the power and USB board. The board photos in [techo5-athena](https://github.com/HuskerMinion/techo5-athena) ("upstream" below) show the same layout.

Confidence: **read** = marking or silkscreen legible; **software** = known from the device tree or a running unit; **upstream** = from that project; **inferred** = from position, package or routing, not measured.

Board marks (read): `KC18 MLB Rev:4.2`, `PN:30-006125-00`, `HD5 94V-0`, `E253117`, date code `22 15` (probably week 15 of 2022). Orientation below: silkscreen upright, antennas on the right.

## Photos

Turned so that most labels read upright. The black squares cover codes that may hold serial numbers.

| Photo | Shows |
| --- | --- |
| [Main board in the case](board/main-in-case.jpg) | Where the ribbons, tape and thermal pads belong. Use it for reassembly |
| [Main board, front left](board/main-front-left.jpg) | SoC, eMMC, J2000, J39, J43, J50 |
| [Main board, front right](board/main-front-right.jpg) | Amp, power and Wi-Fi shields, antennas, J46 |
| [Main board, back](board/main-back.jpg) | Test pads, including the serial pair, and empty footprints |
| [J46 close-up](board/j46-close-up.jpg) | J46, U3015 and the parts between them |
| [LCD and touch corner](board/lcd-touch-connectors.jpg) | J39, J30, backlight and LCD bias supplies |
| [eMMC](board/emmc.jpg) | Chip marking, camera connector J2000 |
| [Microphone board](board/mic-board.jpg) | ADC5140, MK1, MK4 |
| [Power/USB board](board/power-usb-board.jpg) | DC input, micro-USB, empty audio jack footprint |

## Parts

| Ref | Part | Basis |
| --- | --- | --- |
| U500 | MediaTek MT8183V SoC, `2150-ZAMAH` (probably week 50 of 2021), seen through the window in shield CSC1. Blue thermal paste | read |
| U1600 | Samsung KLM8G1GETF-B041, 8 GB eMMC. Bare: the pads for its shield (CSC2) are empty | read |
| U3010 | TI TAS5805M stereo class-D amp (TI logo, 28 pins; marking faint). I2C 0x2d | software + position |
| L2817, L2820, L2819 and one more | 10 uH output filters, two per speaker channel | inferred |
| under PSC1 | probably the MT6358 power chip | inferred |
| under RSC1 | MT7663 Wi-Fi/Bluetooth (all three antenna lines lead here) | software + routing |
| U3009, L2822 (4.7 uH) | step-down converter, marked `BAX N49 801` | inferred |
| U1607, L20, D18 | LCD backlight boost | inferred |
| U1608, L21 | TI TPS65132B2, LCD bias supply | read |
| U3007 | small regulator, probably for the camera | inferred |
| under CSC1 | LPDDR4X RAM, beside the SoC. This shield is soldered; PSC1 and RSC1 look like clip-on lids | inspection |

## Connectors

| Ref | Goes to | Basis |
| --- | --- | --- |
| J39 (ribbon marked `39 ... TO MLB`) | LCD: five differential pairs (DN7-DN11) = 4-lane DSI + clock | inferred |
| J2000 | camera (OV13855): filters DN4-DN6 on its pairs | inferred |
| J50 | speakers: next to the amp's filters | inferred |
| J30, 9 pins | touch panel, by its size and place beside the LCD connector | inferred, weak |
| J46 | power/USB board (its J4, 31 pins) | measured: the port's 5 V line reaches it |
| J43 | microphone board (ribbon marked `TO MLB ... MIC2`) | inferred |

## Other boards

**Microphone board** (read): U1701 is the TI ADC5140 microphone ADC. MK1 and MK4 are on this side; the other two microphones were not seen. A second ribbon leads on to another board, not identified.

**Power/USB board** (read unless noted):

| Ref | Part |
| --- | --- |
| J5 | DC power input |
| J2 | micro-USB. Data goes through filter L13; 5 V through FB1, with C354 beside it (measured) |
| J4 | 31-pin ribbon connector to the main board |
| J1 | **Empty footprint, shaped like a 3.5 mm audio jack**: five slots, traces to J4 through empty resistor positions |
| C9174 | empty position for a second large capacitor |

## Test points and empty footprints

- Antennas: three printed on the board. Each line has a test pad with ground on both sides (TP1433/1453, TP1435/1454, TP1434/1455) and an empty RF connector footprint (S2600, S2601, S2602), bridged by a small part.
- Unlabelled or half-hidden pads by the SoC, inside the CSC1 window. Function unknown.
- TP401, TP1700 (by the eMMC), TP2502, TP2503, TP2815 (by the amp): function unknown.
- Empty on the front: U3015, U1, U3013 (by J43), U38 with its small parts (by J46, perhaps the audio jack's circuit), and an unlabelled footprint by RSC1.
- Empty on the back: U3005 (64-pin, about 9 mm square), U3006 (15 balls), U3011 (16-pin), U13 (about 24-pin), U1914 with coil L505 (laid out like a step-up converter), U3014. No function known.
- U3005 has eight pads at the board edge (TP2777-TP2784), seemingly routed as pairs. That suggests a high-speed interface for development, such as Ethernet, a USB hub or video. Without the chip's identity the footprint is not usable.
- The back has dozens of other labelled pads. Only the serial pair below and TP61 (the USB port's 5 V line) are identified.

## Upgrades

What looks possible. We have done none of these.

| Idea | State |
| --- | --- |
| Larger eMMC | Plausible: the chip is exposed, and larger eMMC 5.1 parts come in the same 153-ball, 11.5 x 13 mm package. Needs BGA rework and off-board programming of boot0, boot1 and the user area. RPMB does not copy; its effect is unchecked |
| RAM | Not worth it: the shield is soldered, and a wrong chip leaves the unit unable to start. 4 GB is impossible, because the signed bootloader has no entry for it. 3 GB only with a Micron or Samsung dual-rank part, and `boot_para` invalidated first |
| External Wi-Fi antenna | Plausible: solder at an S260x footprint or test pad, and disconnect the printed antenna |
| Speakers | The amp has headroom; the supply voltage and speaker impedance need measuring |
| Cooling | Easy: fresh paste, a better spreader |

## More connections

| Interface | State |
| --- | --- |
| USB host on the existing port | Works with a changed kernel, tested on one unit. The port gives no 5 V, so it must come from outside: see [USB](usb.md) |
| Serial console | On the back: **TP103** = TX from the Show, **TP104** = RX to the Show, ground = a screw ring. **1.8 V only** (3.3 V can damage the board), 921600 8N1. Upstream; we have not tried it. It carries the boot log. Recovery does not need it: that uses the preloader's USB port, which appears briefly at boot. The log helps only if a unit hangs before USB comes up or a new kernel dies very early |
| 3.5 mm audio jack | The socket (J1) is left out, and so are its resistors and probably its circuit on the main board. Fitting a socket alone will not work. A USB sound card over USB host is simpler |
| I2C0 | GPIO82 SDA, GPIO83 SCL. No known devices, so probably free. Pads not located |
| SPI5 | GPIO13-16. Stock had a spidev here, perhaps for the mic DSP. Pads not located |
| PCIe, SATA | The SoC has none |

## Power input

Recorded 26 December 2026. **Rated 18 V, 1.67 A (30 W). 12 V also worked** (load and duration not recorded). 15 V, a standard USB PD level between the two, should work but has not been tried.

| Item | Value | Basis |
| --- | --- | --- |
| Input | plain DC. No voltage negotiation or battery found, and no input-voltage sensor in the device tree | software + inferred |
| Main step-down converter | range unknown: the marking `BAX N49 801` (U3009) could not be identified. Estimated 12-20 V | inferred |
| Input capacitors | marked `220 E ZR`, taken as 220 uF 25 V. **Do not use 24 V** | marking read, rating inferred |
| Amp supply (PVDD) | the TAS5805M accepts 4.5-26.4 V. Probably fed straight from the input, so a lower input means less maximum volume | datasheet; feed inferred |
| Reverse polarity, overvoltage | no protection confirmed: assume none | not checked |
| Power drawn, at the wall | about 2.0 W backlight off, 4.5 W idle at full brightness, 5.4 W with camera and ISP. Loud sound not measured | [Power](power.md) |

Too low a voltage should only stop it starting, reset it or distort loud sound. Repeated resets can corrupt the eMMC, so go back to 18 V if it starts resetting.

**Factory plug** (measured): outer diameter 6.26 mm, hole 2.5 mm, barrel depth 9.4 mm, cable 3.3 mm. A ring-shaped groove near the tip (detent groove) seems to be what holds it firmly in the jack.

- Not a common size. Sellers list it as **6.5 x 2.5 mm**.
- 5.5 x 2.5 mm powers the unit but fits loosely. 6.3 x 3.0 mm has too wide a hole.
- Easiest source: a spare Show 8 2nd gen adapter (18 V, 1.67 A), used for its cable.

## Working on the board

- Put back both grey thermal pads and the black tape, and renew the SoC's thermal paste.
- For eMMC work: the small parts behind it on the back normally stay put if nothing touches or blows on them while hot. The plastic connectors J2000 and J39 and the shielded SoC and RAM are at more risk.
