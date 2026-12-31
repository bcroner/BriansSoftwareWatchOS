# BriansSoftwareWatchOS

Clean-room, GNU AGPL-3.0-or-later wearable operating system and watch shell for
ARM64, running bare-metal on QEMU's `virt` machine.

![Screens](docs/screens.png)

## Build and boot

macOS: `brew install aarch64-elf-gcc qemu` ·
Ubuntu: `sudo apt install gcc-aarch64-linux-gnu qemu-system-arm qemu-system-gui`

```bash
git clone --recurse-submodules https://github.com/bcroner/BriansSoftwareWatchOS.git
cd BriansSoftwareWatchOS
./scripts/build_watch_image.sh
./scripts/run_qemu.sh
```

Click the QEMU window so that it receives your keys. CMake also works:
`cmake -S . -B cmake-build && cmake --build cmake-build`.

Both builds use a `BriansSoftwareNet` checkout next to this folder if there is
one, and the pinned submodule otherwise.

## Controls

| Key | Watch control | Does |
| --- | --- | --- |
| Space / Tab | Side button | Face → apps → activity → network; from an app, back to the grid |
| W / Up, S / Down | Crown | Theme, selection, lap/reset, minutes |
| Enter | Tap | Open, start/pause, clear, change |
| Q / Esc | Power | Shut down |

The same keys work in the terminal that started QEMU (letters, Space and Enter).

**Apps:** Heart Rate, Workout, Network, Messages, Stopwatch, Timer, Activity,
TV Remote, Vision, Settings (theme, 12/24-hour clock, UTC offset, brightness, power off).
**TV Remote** works [BriansSoftwareTVOS](https://github.com/bcroner/BriansSoftwareTVOS)
1.6 or newer. On the TV, turn on Settings → Watch as a remote; the watch then finds
it by itself and shows what is playing. W/S move up and down, A/D left and right,
Enter selects, B goes back, P plays or pauses, - and + change the volume, M opens
the TV's menu. Every press is confirmed by the TV and repeated if it gets lost.

**Vision** works [BriansSoftwareVisionOS](https://github.com/bcroner/BriansSoftwareVisionOS)
0.3 or newer. The watch looks for the headset from the moment it starts. The first
time, open Watch in the headset and allow the code that this screen shows. From then
on W/S choose a control, Enter pinches, A/D turn your head, K/J scroll, - and + change
immersion, B goes home and R recenters; the watch shows what you are looking at.
The headset shows the watch's messages, heart rate, activity, workout and timer, and
can work them, send notes, and make the watch flash. X turns the link off until the
next start or until you press it again. Before the headset allows it, the watch sends
its id and nothing else.

Stopwatch, timer and workout keep running while you use other screens. Finishing
a workout adds its whole minutes to the exercise ring.

## Companion protocol

One UTF-8 datagram per message, to UDP port 5555:

| Datagram | Effect |
| --- | --- |
| `text` or `title\|body` | Notification (the 8 newest are kept) |
| `@TIME\|<unix utc>\|<minutes east of UTC>` | Sets the clock |
| `@HR\|<bpm>` | Heart-rate reading, shown for 60 seconds |
| `@ACT\|<kcal>\|<exercise min>\|<stand hours>` | Today's activity totals; reset at local midnight |

The Watch app in [BriansSoftwareiOS](https://github.com/bcroner/BriansSoftwareiOS)
sends all of these. Without a phone, `tools/companion_send.py` plays the part:

```bash
python3 tools/companion_send.py time
python3 tools/companion_send.py notify "MESSAGES: SOPHIE" "Lunch at 12:30 PM?"
python3 tools/companion_send.py demo      # made-up data on every screen
```

## Vision link

`link/` is shared with BriansSoftwareVisionOS and must be the same in both
repositories. The watch sends to UDP 5558 on the network and on its gateway, which
in QEMU is this computer, and listens on 5559. `link/bs_link.h` describes the
datagrams and `ui/vision_link.c` lists what they say. `make watch-test` in
BriansSoftwareVisionOS boots both systems and has them use each other.

## Tests

`./tests/run.sh` runs the unit tests, then boots the image in QEMU and drives it
through the virtual keyboard and network (about 90 seconds; needs Python 3).
CI does the same on every push to `main` and on pull requests.

## Limits

- Only QEMU `virt` (GICv2, kernel entered at EL1) is supported. No physical
  watch has a port yet.
- There is no sensor or battery driver. Heart rate and activity come from the
  companion and read `--` or zero without it. The moving trace is a stylised
  beat at the reported rate, not an ECG.
- There is no storage: settings, notifications and totals are lost at power-off.
- A message that arrives while the TV Remote is open brings up Messages, as anywhere
  else.
- Companion messages are not authenticated or encrypted, and there are no
  acknowledgements. `run_qemu.sh` accepts them from this computer only.
- The Vision link is not encrypted or authenticated either. The watch goes along with
  any headset on its network that says it is allowed.
- The network check blocks the watch until it finishes or times out. Up to four
  companion messages that arrive meanwhile are held and shown afterwards.

## License

Copyright (C) 2026 Brian Croner / Brians Software. AGPL-3.0-or-later; see
[LICENSE](LICENSE).
