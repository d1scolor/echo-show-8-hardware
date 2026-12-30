# Display and light sensor

## Panels

An 8-inch 800 x 1280 panel on four DSI lanes. Units ship with different panels, driven by an ILI9881C or
a JD9365 controller, on glass from several makers. The bootloader passes the panel's name to the
kernel, so one image can serve all units.
[`panel-athena-select.c`](../kernel/panel/panel-athena-select.c) (TECHO5's) picks the driver by it, and
the [patches](../kernel/panel) beside it hold the start-up tables.

The device tree is in TECHO5. It runs the link at 478 Mbit/s a lane, as the stock kernel does.

## The backlight can get stuck bright

The backlight is the MT8183's display PWM (`/sys/class/backlight/backlight-lcd0`, 0 to 1023) on
GPIO43, feeding an LED driver chip. That chip chooses its mode each time it comes on from off:

- If the PWM is **full** for a moment first, it follows the PWM from then on.
- If it sees a partial level **straight away**, it stays at one bright level whatever you write,
  until the backlight goes to 0 again. sysfs and the PWM registers show the new level; the light
  does not change.

So, whenever the backlight comes back from 0:

1. write 1023
2. wait 30 ms (TECHO5 uses 10 ms)
3. write the level you want

The kernel also turns the backlight on by itself when a program takes the display, straight at
the last level. After your program starts, write 0, wait 50 ms, then do the three steps above.

We found this on an ILI9881C unit. TECHO5 found the same on JD9365 units
([issue 253](https://github.com/HuskerMinion/techo5/issues/253)).

## GPU

A Mali-G72 MP3, on mainline's `panfrost` with Mesa. Drawing a full-screen animation with Skia held
58.6 frames a second at 51% of one big core, with the GPU at its lowest clock (300 MHz). An idle
screen repainting once a second cost about 1%.

## Light sensor

An AMS TCS3400. It keeps the register addresses of the TCS3472, which mainline supports, with these
differences:

| | TCS3472 | TCS3400 |
| --- | --- | --- |
| Address auto-increment | command bit 5 | always; that bit must stay clear |
| Clear an interrupt | special command | write 0 to AICLEAR (0xe7) |
| Gains | 1, 4, 16, 60 | 1, 4, 16, 64 |
| Integration step | 2.4 ms | 2.78 ms |
| ID register | | 0x90 or 0x93; this board reads 0x93 |

TECHO5 has the patch for mainline's `tcs3472` driver.
