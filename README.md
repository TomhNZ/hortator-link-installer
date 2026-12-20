# hortator-link installer

The web installer for hortator-link: Hortator firmware for the M-VAVE FM-1, with Ableton Link over Wi-Fi in place of
every other sync. The page installs a firmware file (`.fwsc`) over USB MIDI. It holds no firmware itself.

Open the page: https://tomhnz.github.io/hortator-link-installer/

1. Open the page in Chrome on an Android phone, or in Chrome or Edge on a computer. iPhone browsers cannot reach USB
   MIDI.
2. Connect the FM-1 with a USB data cable. On a phone, use USB-C to USB-C or an OTG adapter. The phone powers the FM-1.
3. Choose the firmware file, then press Install. Keep the page open until it says Done.

Installing custom firmware is at your own risk. Recovery: Hortator's
[recovery guide](https://github.com/DeadActive/hortator/blob/main/docs/RECOVERY.md). Back to the official firmware:
M-VAVE's updater M-UPGRADE.

The page is `index_pkg.html` from [Hortator](https://github.com/DeadActive/hortator) by DEADACTIVE, built on
[Felucca](https://github.com/hugelton/felucca) by Leo Kuroshita (Hügelton Instruments), with its scripts inlined and
a file picker added. GPL-3.0-only, see LICENSE. The page's source is the page itself.
