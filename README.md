# hortator-link

hortator-link is Hortator firmware for the M-VAVE FM-1 with Ableton Link over Wi-Fi in place of every other sync. The
FM-1 follows the tempo and the beat of a Link peer on the same Wi-Fi network. It is a test build. Installing it is at
your own risk.

- **Firmware:** the latest release, https://github.com/TomhNZ/hortator-link-installer/releases/latest. Each release
  holds the firmware file (`.fwsc`) and links the source it was built from.
- **Source:** the [source](source/) folder of this repo, the source of the current build. `source/BUILD.txt` names it.
- **Installer page:** https://tomhnz.github.io/hortator-link-installer/
- **Editor page:** https://tomhnz.github.io/hortator-link-installer/editor/

## Install the firmware

1. Download the `.fwsc` file from the latest release onto the phone or computer.
2. Open the installer page in Chrome on an Android phone, or in Chrome or Edge on a computer. iPhone browsers cannot
   reach USB MIDI.
3. Connect the FM-1 with a USB data cable. On a phone, use USB-C to USB-C or an OTG adapter. The phone powers the FM-1.
4. Choose the firmware file, then press Install. Keep the page open until it says Done.

Projects saved by Hortator 1.0.1 open in hortator-link. Recovery: Hortator's
[recovery guide](https://github.com/DeadActive/hortator/blob/main/docs/RECOVERY.md). Back to the official firmware:
M-VAVE's updater M-UPGRADE.

## Load samples and edit in the browser

The editor page loads your own samples into the FM-1 and edits its sounds, presets, projects and patterns over USB.

1. Stop playback on the FM-1. Connect it with a USB data cable.
2. Open the editor page in Chrome on an Android phone, or in Chrome or Edge on a computer. iPhone browsers cannot reach
   USB MIDI.
3. Press Connect. Allow MIDI when the browser asks.
4. To load a sample, open Samples and press "Load a sound file". Pick the file, choose the set USR1, USR2 or USR3, then
   press Add.
5. On the FM-1, set the track's MODEL to SAMPL. SET picks the set and SLOT the sample.

Projects and Patterns show only with a firmware that has the TUNE pages. Build 82e16aa shows Sound, Presets and Samples.
Samples stay on the FM-1 through a firmware update.

## Set up Wi-Fi and Link, step by step

The FM-1 and the Link peer must be on the same Wi-Fi network. The steps below use an Android phone's hotspot. Any
2.4 GHz WPA2 network works the same way.

### What you need

- The FM-1 with hortator-link installed.
- A Wi-Fi network on 2.4 GHz with WPA2. The FM-1's radio has no 5 GHz. Open networks and WPA3-only networks do not
  join.
- A Link peer on the same network: any device or app with Ableton Link.

### 1. Make the network: the phone's hotspot

1. On the Android phone, open Settings, then Network & internet, then Hotspot & tethering, then Wi-Fi hotspot. The
   names differ a little between phones.
2. Set the security to WPA2-Personal. WPA2/WPA3 also works. WPA3 only does not.
3. Set the band to 2.4 GHz. On some phones this is called "Extend compatibility".
4. Set a password of 8 characters or more. Letters and digits are quickest to type on the FM-1.
5. Turn off "Turn off hotspot automatically", if the phone has it.
6. Turn the hotspot on.

Mobile data can stay off: Link works without internet. Some Link peers warn when the network has no internet. Link
keeps working.

### 2. Join the network on the FM-1

1. Hold HOME for the menu. Turn SELECT to NETWORK and press OCT+.
2. On the WI-FI row, press OCT+ to turn Wi-Fi ON. The status line shows STARTING THE RADIO, then SCANNING.
3. Turn SELECT to the hotspot's name and press OCT+. The PASSWORD screen opens.
4. Type the password:
   - Each white key types a group of letters, as on an old phone. Tap the same key again for the next letter of the
     group.
   - D# switches between UPPER, LOWER, 123 and #+=.
   - KNOB 1 moves the cursor. KNOB 2 steps through every character at the cursor.
   - F# and A# move left and right. G# types a space. C# deletes.
   - Lower case shows as small capitals.
5. Press OCT+ to join. The status line shows JOINING, GETTING AN ADDRESS, then JOINED with the FM-1's address.
6. Press OCT- to leave the page.

The top bar shows three Wi-Fi bars once joined. The FM-1 remembers the network and that Wi-Fi is on. After a
power-off it joins again by itself.

### 3. Turn on Link on the Link peer

1. Join the Link peer to the same network.
2. Turn on Ableton Link in its settings.

### 4. Check that the FM-1 follows

1. Tap GLO and turn SELECT to GLOBAL 1/7. The page path at the bottom shows the page. KNOB 3 is CLK. It must read
   LINK, which is the default.
2. Look at the top bar. After the tempo there is a ring. It fills once the FM-1 finds a Link peer, and the number after
   it counts the peers. The tempo is the session's, to 0.1 BPM.
3. The NETWORK page shows LINK 1 PEER, or more, in its status line.

While the FM-1 follows Link, its BPM knob shows CLK LINK and cannot be turned.

### 5. Play

1. Start the Link peer playing.
2. Press PLAY on the FM-1. It starts on the next bar of the session.
3. Tempo changes on the Link peer follow at once. The PLAY LED flashes on the session's beats.

- **Start and stop stay on the FM-1.** It follows the tempo and the beat only. Stopping the Link peer does not stop the
  FM-1.
- **Link lost:** when the last peer leaves, the FM-1 goes on at once on its own clock, at the session's last tempo.

### 6. Line up the beat: OFS

The FM-1 may sound a little early or late against the Link peer's audio, for example when one runs through a mixer.

1. Tap GLO and turn SELECT to GLOBAL 3/7.
2. Turn KNOB 3, OFS, between -50 and +50 ms. A negative value plays the FM-1 earlier.

Many Link peers have a Link offset setting of their own.

### If it does not connect

| The FM-1 shows | What to do |
| --- | --- |
| OFF: A RADIO START FAILED | Turn WI-FI off and on again on the NETWORK page. |
| WPA2 NETWORKS ONLY, or OPEN NETWORKS: NOT SUPPORTED | Set the hotspot's security to WPA2-Personal. |
| The hotspot is not in the list | Set the hotspot's band to 2.4 GHz. Hidden networks are not listed. |
| WRONG PASSWORD? | Join again and check the password. If the network shows SAVED, forget it with REC first. |
| NO ANSWER or NETWORK LOST | Bring the FM-1 closer to the phone. Check that the hotspot is still on. |
| LINK NO PEERS | Turn on Link on the other device. Check that both are on the same network. |
| The ring stays empty | Check that CLK is LINK on GLOBAL 1/7. |

## What else changed from Hortator 1.0.1

- **Removed:** Bluetooth, the TRS MIDI jack, MIDI notes and CCs in, MIDI out and clock out, note routing, MIDI LEARN,
  10-channel USB audio and the STUT effect. The FM-1's radio runs Wi-Fi instead of Bluetooth.
- **Kept:** MIDI clock in over USB, as CLK USB. USB audio with 2 channels.
- **Added:** LINE +6DB, KNOB 2 on the SYSTEM page, GLOBAL 2/7. Ghost steps: hold OCT- and tap a step. One REC mode
  on every page.
- **Screen:** the knob cells sit at the bottom, in the ACID colours.

## Source and licence

The firmware is GPL-3.0-only, see LICENSE. The [source](source/) folder holds the complete source of the current
build, and each release has the source of its firmware as a zip. Building it needs the JieLi AC79 toolchain and SDK:
see `source/BUILDING.md`.

hortator-link is built on [Hortator](https://github.com/DeadActive/hortator) by DEADACTIVE, which is built on
[Felucca](https://github.com/hugelton/felucca) by Leo Kuroshita, Hügelton Instruments. The Wi-Fi and Link code comes
from [fm1-base](https://github.com/charlesvestal/fm1-base): Henri David, with parts by Optimist. The Ableton Link
protocol is by Ableton AG. Full credits: MENU, ABOUT on the FM-1, and `LICENSING.md` in the source.

The installer page is `index_pkg.html` from Hortator, with its scripts inlined and a file picker added. The page's
source is the page itself. The editor page is Hortator's editor, adapted to hortator-link. Its scripts are inside the
page as readable source.

hortator-link is independent firmware. It is not affiliated with or supported by M-VAVE, Ableton,
DEADACTIVE or Hügelton Instruments. M-VAVE and FM-1 are trademarks of their owners.
