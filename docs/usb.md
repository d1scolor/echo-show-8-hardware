# USB

One micro-USB port, on the MT8183's MTU3 controller.

## Device mode

The port can be a serial port, network card, keyboard, sound card or camera for a computer, through
Linux's USB gadget functions. TECHO5's kernel has the patch that makes device mode start at all: the board
senses the 5 V on a GPIO, so the controller never sees a connection.

A sound card and a camera needed three more fixes, in [`kernel/patches`](../kernel/patches):

| Patch | Problem it fixes |
| --- | --- |
| `patch-uac2-names.py` | macOS lists the sound card as "Playback Inactive" |
| `patch-mtu3-gpd-ring.py` | camera video stops at once: up to 566 requests are queued, and the ring held 64 |
| `patch-mtu3-ep0-hold.py` | whether a computer could start the camera was a race |

They also need `CONFIG_USB_CONFIGFS_F_UAC2=y` and `CONFIG_USB_CONFIGFS_F_UVC=y`. None of the three is
specific to this board, apart from the comments.

## Host mode

**The data side works, but the port supplies no 5 V.**

- An OTG cable pulls the ID pin (GPIO41) low.
- With the kernel built for both roles, write `host` or `device` to
  `/sys/class/usb_role/11201000.usb-role-switch/role`. It returns to device at a restart.
- One Show 8 recognised another as a USB device at 480 Mbit/s, and its sound, keyboard and mouse
  drivers loaded. Storage and playing sound were not tested.

The stock device tree names GPIO150 as the 5 V switch. The pin goes high, but the port stays at 0 V,
measured on two units. The port's 5 V line runs from the micro-USB through FB1 and C354 on the USB
board to J46, and to **TP61** on the back of the main board. None of the empty footprints we
tested connects directly to it: U3015, U1914 with L505, U3014, Q3004, Q3005.

So the attached device or hub needs 5 V from outside, for example through an OTG Y-cable with a
power lead. We have not tried one yet. A self-powered hub on a plain OTG cable may not connect,
since many wait for 5 V from the host.

**Never connect a port that is being fed 5 V to a computer.**
