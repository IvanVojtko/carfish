# Changelog

Carfish: phone-side Android Auto (projection) for Sailfish OS. Each release
has an aarch64 RPM on its [GitHub release](https://github.com/IvanVojtko/carfish/releases)
page. Built and tested for Sailfish OS 5.1.0.11.

## Unreleased

### New features
- **Car screen adjustments.** For a head unit that describes its screen
  wrongly, *Car screen* on the main screen sets the margins by hand and picks
  how its touches map. The settings are kept per car and apply at once while
  connected: while the page is open, the car screen shows a red frame at the
  edges of the picture and a circle where each tap landed.

### Fixes
- **Touch on head units that copy their picture size into the touch panel**
  (e.g. a SmartScreen Tcar with a 1280x475 visible picture): taps landed
  above the finger, by up to 160 px at the bottom of the screen.
- **App names with accents** (e.g. "Čítačka") showed garbled in the car's
  app list.

## 0.6.0 (2026-12-13)

### New features
- **A new car screen, laid out like Android Auto.** The map fills the
  screen, and everything else floats over it as dark rounded cards: a slim
  rail with the time and the apps, round map buttons, and a now-playing card
  with the album art. It reflows for wide, tall and very wide (1920x640)
  head units.
- **Lane guidance.** When the route knows the lanes at the next turn, the
  turn card shows them above the arrow: the lanes to use in white, the
  others dimmed. Lane data comes from the routing server and exists only at
  some junctions.
- **Compact navigation cards.** The turn and trip cards are smaller and no
  longer grow on tall screens such as the Ford's 1042x1080.
- **More road ahead while navigating.** The car sits off-centre, clear of
  the cards (and lower down in heading-up mode), as in Android Auto.
- **Closer zoom while navigating:** street level in town, a step out at
  higher speed. Zooming by hand pauses this for 30 seconds.
- **Wired Android Auto on Honda head units.** A Honda (protocol 1.0) kept
  its own screen until the phone sent its Bluetooth address; wired sessions
  now send it. The phone also answers the car's Bluetooth pairing request
  ([carfish-lib#58](https://github.com/IvanVojtko/carfish-lib/pull/58)) and
  can import or generate its phone identity
  ([carfish-lib#59](https://github.com/IvanVojtko/carfish-lib/pull/59)),
  both contributed by [jdarowski](https://github.com/jdarowski).
- **The running build is shown** on the main page, in the car's Settings
  and in the log, so testers' logs say which version produced them.

### Fixes
- **Contact names in recent calls.** Recent calls in the car showed bare
  numbers: the contacts helper refused every car session.
- **The speed limit follows the road.** It stayed on the first value of the
  drive (e.g. 50 km/h from town for the whole trip).
- **Call audio no longer dies mid-call.** Some cars give media focus back
  while a call is still up; Carfish now holds music until the call ends.
- **Music after a call.** Media waits a few seconds after a call ends, and
  a capture that falls silent restarts by itself instead of leaving the car
  without music until the phone is reconnected.
- **The phone's media volume is given back** after a session that ended
  during a call or after the car's Bluetooth went away. Before, it stayed at
  the top. (If yours is still stuck at maximum, set it once by hand.)
- **No empty queue for Spotify.** Players that can't list their queue
  (Android apps through Jolla's App Support) no longer show a queue button.
- **No made-up track without a player:** the now-playing pane shows "No
  music player open" until one opens.
- **Music on non-English phones.** pactl's translated output kept music on
  the phone's speaker; Carfish now reads it in the C locale (thanks
  [hkirn](https://github.com/hkirn)).
- **USB after a wireless attempt.** Stopping a wireless setup now drops its
  Bluetooth link too: a Ford left with it set the phone up as a plain USB
  device. If a car configures the phone without starting Android Auto for
  10 seconds, Carfish replugs the USB connection by itself (up to 3 times).
- **USB reconnects try for longer:** eight attempts over about two minutes
  instead of three in 12 seconds, for cars that take a while after booting.
- Very wide screens: the nav rail's buttons no longer overflow.
- The map's corners are rounded like the other panes.

### Under the hood
- When joining the car's Wi-Fi fails ("No carrier"), the log says whether
  the car's network is in range at all, to tell a car whose access point
  never came up from a joining problem.
- The crash log records the shutdown step, registers and callers, so
  crashes without a backtrace can be traced.
- Hardware video encoding was tried and isn't used: the phone's encoder
  rejects the configuration. Video stays on the software encoder.

## 0.5.0 (2026-12-01)

### New features
- **Automatic start when a car connects.** A small background service starts
  Android Auto when a paired car connects over Bluetooth (wireless) or when a
  USB cable is plugged in (wired). Choose per car under Settings → Automatic
  start: start wireless Android Auto, or do nothing. Headphones, computers and
  watches aren't listed. A cable takes over from a wireless session. When the
  car disconnects, the session stops, and Carfish closes if it was opened just
  for the car. The 0.4 "start when a USB cable is plugged in" setting is now
  the USB rule here.
- **Your own map and routing servers** (Settings → Maps and routing): map
  tiles from OpenStreetMap or a custom URL template, and routing from the OSRM
  demo server, FOSSGIS or any OSRM-compatible server. Custom tiles are cached
  like OpenStreetMap ones, and API keys are never written to the log.
- **Pick the music player** that opens when Android Auto starts, or none
  (Settings → Music player). When several players are open and none is
  playing, the car's music pane shows the one you picked.

### Fixes
- **The car's own status bar no longer covers the top of the Carfish UI.**
  Some head units draw their own bar or rounded corners over part of the
  picture and say so in their video setup; Carfish now keeps its UI clear of
  those areas, also when the car changes them while driving.
- **Contacts in the car: one entry per person.** Each person appeared two or
  three times, and deleted contacts were included. Numbers now carry their
  label (mobile, work, …).
- **Only Carfish can read your contacts** through its helper. Before, the
  check didn't apply and any app could read them.
- **Calls no longer crash the app** (an invalid call path aborted Carfish).
- **Skoda head units:** Carfish's opening message now always goes out in one
  piece; one Skoda head unit ignored it when it was split.
- Wireless start retries joining the car's Wi-Fi on "No carrier" and resets
  the Bluetooth link properly before a retry.
- The media volume stays at the top step while projecting and is restored
  afterwards.
- The crash log records the faulting address, library and thread.

### Under the hood
- The Android Auto protocol, the USB and wireless connections and the
  head-unit simulators now live in
  [carfish-lib](https://github.com/IvanVojtko/carfish-lib), shared with other
  phone-side projects. Carfish builds it in, so the RPM installs the same way.
  The phone's wireless identity is unchanged, so cars still recognise it.

## 0.4.0 (2026-11-27)

### New features
- Start wired Android Auto when a USB cable is plugged in (setting, off by
  default).
- Map tiles are cached (up to 300 MB); the map opens at your last position.
- Automatic USB reconnect when the car drops a running wired session (up to
  3 tries).

### Fixes
- Wired Android Auto on Hyundai/Kia (Mobis) head units: one Android Auto frame
  per USB transfer, no frames larger than a stock phone sends.
- No more freezes or crashes when the car stops reading USB.
- Bigger touch targets on small car screens (e.g. 800×480).

### Privacy and diagnostics
- GPS positions are hidden in all logs; carfish.log rotates at 1 MB.
- Session stats every 10 s, the car's USB events and a crash backtrace in the
  log.

## 0.3.0 (2026-11-23)

### New features
- Settings screen: driving side (LHD / RHD) and day / night mode.
- Ambient lights (experimental): Bluetooth LED kits of the "LED LAMP" family.
- Now playing on the car's own screens (instrument cluster and others).
- Speed limits from OpenStreetMap, with country defaults for several European
  countries.
- EV charging help: nearby chargers in search, a low-battery warning while
  navigating, and charging stops on a trip.
- Saved places: Home, Work and recent destinations in search, offline and
  accent-insensitive.
- Richer turn-by-turn on the instrument cluster: up to 3 steps, roundabout
  exits, lanes, rerouting, battery at arrival.
- Map orientation is remembered; setting for usable battery capacity (kWh).

### Now supported
- Wired (USB) Android Auto on more cars, and more reliable reconnects.
- Older head units (protocol below 1.6, experimental).
- Plug-in hybrids are no longer treated as fully electric.

### Fixes
- Choppy audio, play/pause sync, the cabin microphone leaking onto the media
  channel, rejected calls from the car, search preferring local places, USB
  hangs and a lost USB vendor id after a failed session.

## 0.2.0 (2026-11-21)

### New features
- Steering-wheel buttons (next / previous track).
- Battery left at arrival for electric cars, from the car's energy sensor.
- Navigation ends on arrival; current-speed badge; refreshed map controls.

### Reliability
- Mobile data keeps working after projecting over the car's Wi-Fi.
- Wireless bring-up no longer stalls (keepalive pings during Wi-Fi setup).

### Experimental
- Wired (USB) projection, in-call UI inside Android Auto, contacts and recent
  calls.

## 0.1.0 (2026-11-17)

- First release: wireless Android Auto with self-healing bring-up, an 800×480
  car UI with map and media, reliable audio capture, media player autostart,
  and your own TLS certificate and key loaded by path (no key material
  bundled).
