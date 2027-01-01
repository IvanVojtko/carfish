# Carfish

**A phone-side [Android Auto](https://www.android.com/auto/) implementation for [Sailfish OS](https://sailfishos.org/).**

Carfish turns a Sailfish OS phone into the *phone* end of an Android Auto
session: it speaks the Android Auto protocol to a car's head unit and projects
its own car-optimised UI (map, now-playing, apps, dialer) onto the car screen,
with touch, audio and navigation flowing both ways. It is an independent,
clean-room-style reimplementation built from protocol analysis — it is **not**
affiliated with, endorsed by, or derived from Google's Android Auto app.

> ⚠️ **Read [Certificates & the law](#certificates--the-law) first.**
> Google-certified head units require a TLS client certificate that Google only
> issues to licensed partners. Carfish never bundles or extracts Google key
> material, and there is **no legal consumer way** to obtain such a certificate.
> Carfish is fully usable against open/developer head units and the included
> simulator with a self-signed certificate.

---

## What it does

Carfish runs as an ordinary app plus a small root helper. It implements the
Android Auto Protocol (AAP) end to end and renders a native QML dashboard that
is streamed to the car as H.264 video.

### Transport & protocol

The protocol and both transports live in
**[carfish-lib](https://github.com/IvanVojtko/carfish-lib)**, a separate library
shared with other phone-side projects; its [`docs/`](https://github.com/IvanVojtko/carfish-lib/tree/main/docs)
describe the protocol in detail. Carfish adds the car UI, media and apps.

- **Wireless** — Bluetooth RFCOMM bring-up (Wi‑Fi Projection Protocol), joins the
  car's Wi‑Fi access point, then AAP over TCP.
- **USB** — Android Open Accessory. When the car asks for Android Auto, the root
  helper rebuilds the phone's USB gadget as an accessory (`18d1:2d00`, FunctionFS)
  and AAP runs over its bulk endpoints. Older head units (protocol below 1.6) get
  the same handshake as a stock Android phone, and Hyundai/Kia (Mobis) units get
  one AAP frame per USB transfer, which they require. A dropped wired session
  reconnects on its own.
- **Automatic start** — a small user service (`carfish-autostartd`) starts
  Android Auto when a car connects, even with Carfish closed: wired when a USB
  cable is plugged into a car, wireless when a paired car connects over
  Bluetooth (per car: wireless or do nothing). A cable takes over from
  wireless; when the car disconnects, Android Auto stops and Carfish closes if
  it was opened for the car.
- **TCP server** — for testing against a simulator on `:5277`.
- **MirrorLink (experimental, not yet seen working in a car)** — picked under
  *Protocol* on the main screen, for cars without Android Auto. The root
  helper turns the phone's USB into a CDC-NCM network adapter with a DHCP
  server; the car finds the phone over UPnP and shows the same car UI over VNC
  (raw pixels, only what changed). No certificate exists for it any more, so
  the car shows the phone only while parked; sound stays on Bluetooth.
  Automatic start over USB follows the chosen protocol. *CarPlay* is listed as
  coming soon.
- **AAP** — TLS (phone acts as the TLS server with mutual auth), version/auth
  negotiation, service discovery, per-channel open, ping, teardown; framed
  `[channel][flags][len][msgId][protobuf]`.

### Media & UI (projected to the car)
- **Video** — the QML car UI is rendered offscreen at the head unit's resolution
  and H.264-encoded with a **bundled software openh264 encoder** (Constrained
  Baseline), so the RPM is self-contained and needs no device H.264 codec.
  Frames are drawn and encoded when the screen changes (up to 30 a second),
  not all the time, and the encoding runs on a thread of its own.
  Where the phone has a hardware H.264 encoder Carfish can use, that one
  makes the picture instead; if it gives a car no picture, Carfish goes back
  to its own encoder and switches *Hardware video encoder* on the main
  screen off (the switch also turns it off by hand).
- **Audio** — captures the phone's active playback (PulseAudio sink monitor) and
  streams it as 48 kHz stereo media audio, following whichever app is actually
  playing.
- **Microphone** — the car's microphone channel is supported, but nothing uses it
  yet, so the voice button leaves the microphone closed. For testing, set
  `recordMicrophone=true` in Carfish's settings file: the button then records
  up to 30 seconds to `~/carfish-mic.wav`.
- **Touch & buttons** — car touch events map onto the UI; steering-wheel / media
  keys drive playback.
- **Car dashboard** (`app/carqml/`) — built from Sailfish Silica components,
  in the colours of the phone's ambience: a navigation rail, the map under
  glass cards, a now-playing panel, an app launcher and a dialer; reflows
  landscape/portrait; the car's day/night mode picks the light or dark colour
  scheme; left- or right-hand drive, and the menu bar on whichever edge suits
  the car; the music player can be kept off the map; touch-sized controls on
  small (800×480) screens. Its design reference, with a still of every screen, is the static
  page in [`docs/car-ui/`](docs/car-ui/).
- **Now playing on the car's own screens** — track, artist, cover art and play
  state go to the instrument cluster and other displays when the car supports it.

### Navigation (OpenStreetMap, integrated — no external nav app)
- Slippy map from OSM tiles with live GPS (QtPositioning / geoclue). Tiles are
  cached on the phone (up to 1 GB), so the map appears at once and survives
  patchy coverage. A coarser backdrop and the previous zoom level stay under
  the tiles that are still loading, so the map doesn't blank on the move.
  At night the map switches to the provider's night style where there is
  one, and is dimmed otherwise. Where the provider has double-resolution
  tiles the map uses them to draw text and roads twice the size.
  The compass button steps through north-up, heading-up and a 3D view: the
  map laid back and seen from behind the car.
  Tiles are loaded with a margin that leans ahead of the car, and with a
  provider whose terms allow it, along the next minute and a half of the
  route.
  Drag the map to look around (a button brings it back to the car), long-press
  a place to route there, and see the whole remaining route with one tap.
  A tap on the full map puts its buttons away for more room; another tap
  brings them back.
- **Destination search** via Nominatim (saved Home/Work and recent places first)
  and **routing** via OSRM, or via TomTom with live traffic (see below), drawn
  as a route line with a turn card; rerouting when you leave the route.
  A destination first shows its routes (up to three, with time, length and
  arrival) to choose from; the first starts by itself after 10 seconds.
  The car's Settings can keep routes off toll roads, motorways and ferries
  (with TomTom routing).
- **Destinations from the phone** — type one on the phone (*Destination* on
  the main screen) or open a `geo:` link with Carfish: the car screen shows
  the routes there, now or when the car connects.
- **A choice of maps** — OpenStreetMap (default), OpenStreetMap France,
  Humanitarian, OpenTopoMap, basemap.at (Austria), and with your own API key
  Stadia Maps, Thunderforest, TomTom and CARTO; or any tile server with
  `{z}/{x}/{y}` URLs (API key in the URL). Picked on the phone's main screen.
- **Offline maps** — download a country, a region or a town to the phone
  (*Offline maps* on the main screen): search the area, pick the detail, and
  the car map draws it from storage with no connection. Where the downloaded
  detail runs out, the coarser level is shown enlarged instead of a blank map.
  Downloads follow each provider's terms: they work with your own tile
  server, basemap.at and (up to 100 MB) Stadia Maps. OpenStreetMap's own
  servers and most free providers forbid them; the app says so instead of
  downloading.
- **Whole countries with no connection** — choose *OSM Scout Server* as the map
  to have the map drawn on the phone from the data of
  [OSM Scout Server](https://github.com/rinigus/osmscout-server) (from Chum).
  It needs that app's default profile (vector tiles) and the countries
  downloaded there. Carfish draws the map itself, by day and by night, and
  starts the server when needed. Tested with version 4.
- **Your own routing server** — any OSRM-compatible server. Default: the public
  OSRM demo server; FOSSGIS routing (routing.openstreetmap.de) is one tap away.
- **Live traffic** from TomTom, with your own free API key: the roads on the
  map are coloured by how the traffic flows, and routes come from TomTom's
  routing, so the route and the arrival time take the traffic into account,
  the trip card shows the delay ahead, and a faster route is offered when one
  turns up. *Routing* on the main screen switches back to an OSRM server.
- **Speed limits** from OpenStreetMap, with country defaults where a road has none.
- **Petrol stations nearby**, or chargers for an electric car, as stops on the way.
- **EV help** — nearby charging stations, a low-battery warning on long trips,
  charging stops, battery-at-arrival on the cluster.
- Turn-by-turn pushed to the car's **instrument cluster** over the AAP
  navigation-status service (up to 3 steps, lanes, roundabout exits).

### Media control & telephony
- **MPRIS** metadata + transport controls for native and Android-App-Support
  players (e.g. Spotify) — now-playing pane, play queue, and on-screen /
  steering-wheel buttons. You pick which music player opens when Android Auto
  starts (or none); the car shows whichever player is playing, else that one.
- **Dialer** — contacts (with search), recent calls with caller names, and a
  keypad, using the Sailfish `voicecall` daemon; call audio rides the car's
  Bluetooth hands-free. Calls can show in the car's Android Auto call screen.
  A call that comes in while the map is showing docks as a bar along the top
  (answer, decline, mute, hang up) and leaves the map and the next turn on
  screen.
- **Ambient lights** *(experimental)* — Bluetooth LED kits of the "LED LAMP"
  family (LEDCAR-/LEDBLE-), controlled from the car's Settings screen.

### Root helper (`carfish-helper`)
A small D-Bus system service so the unprivileged app works on **stock** Sailfish
OS:
- drives connman to join the car's Wi‑Fi and **pins the default route to
  cellular**, so you keep internet (maps, streaming) while the car's
  uplink-less AP carries only the projection traffic;
- switches the USB gadget to an Android Auto accessory for wired sessions (or
  to MirrorLink's USB network), and puts the phone's normal USB mode back
  afterwards;
- reads the address book, which Sailfish keeps in a database ordinary apps
  can't open, and hands names and numbers to Carfish only.

---

## Status

Verified on real cars (Ford Mustang Mach‑E / SYNC 4.0 wireless; Hyundai i30N,
Android Auto protocol 1.0, wired) unless noted.

| Area | State |
|---|---|
| Wireless bring-up (RFCOMM + WPP + Wi‑Fi join + TCP) | ✅ working on car |
| AAP (TLS, auth, discovery, channels) | ✅ working on car |
| H.264 video (bundled openh264) | ✅ working on car |
| Hardware H.264 encoder (default where the phone has one) | ✅ working on car (Hyundai, wired) |
| Touch input mapping | ✅ working on car |
| Media audio to car (follows the playing sink) | ✅ working on car |
| Media buttons + metadata (MPRIS) | ✅ working (verified live) |
| OSM map + GPS on the car screen | ✅ working on car (needs Location enabled) |
| Search (Nominatim) + routing (OSRM) + turn card | ✅ verified via desk preview |
| Instrument-cluster turn-by-turn | ⚙️ implemented, simulator-verified |
| Internet kept on cellular while projecting | ✅ working on car |
| Dialer — contacts, caller names, recent calls, keypad | ⚙️ contacts read via the root helper |
| USB (AOA) transport | ✅ working on car (Hyundai i30N) |
| Guidance/system audio, H.265 | ❌ not implemented |

---

## Known gaps & limitations

- **Certified cars need a Google certificate** that cannot be obtained legally by
  individuals — see [below](#certificates--the-law). Open/developer head units
  and the simulator work with a self-signed cert.
- **Call placement** from the dialer is not yet confirmed on a device (the dial
  path now logs its outcome to `~/carfish.log` for diagnosis).
- **Routing and tiles** default to free shared servers (OSRM demo, OpenStreetMap)
  that can be slow or limit heavy use; set your own on the main screen. Routing
  and search need a connection (no offline routing yet), also when the map
  itself is offline.
- **Guidance and system audio** (spoken turn instructions) are not sent to the
  car yet.
- **Location must be enabled** (Settings → Location) for the map to centre and the
  car-position arrow to appear.
- Large parts work only because of a user-supplied TLS certificate; without one
  Carfish refuses to start (with a clear message, not a raw TLS error).

---

## Certificates & the law

Android Auto uses **mutual TLS**. A Google-**certified** head unit will only
complete the handshake if the phone presents a client certificate that chains to
Google's *"Google Automotive Link"* (GAL) root certificate.

**Google issues GAL-chained certificates only to licensed partners** (phone
OEMs, and Google's own Android Auto app). There is **no public, self-service, or
consumer program** to obtain one for a third-party app. The private key used by
the official app is embedded and obfuscated inside that app.

Carfish's position is deliberate and non-negotiable:

- It **never bundles, embeds, or extracts** Google's key material, and this
  project will not accept contributions that do. Extracting the key from Google's
  app would violate Google's terms of service and may implicate anti-circumvention
  law in some jurisdictions.
- The app loads **only certificate/key files you supply**, by path, from your own
  phone storage (editable on the main screen). It inspects them and tells you
  whether they parse, match, are in date, and whether they chain to Google's root
  — so you know in advance whether a given car will accept them — **without ever
  shipping a key**.

### How to legally get a usable certificate

1. **Open / developer head units** — OpenAuto / aasdk, openDsh, and similar
   open-source head-unit stacks, plus the simulator in this repo, do **not**
   verify the phone against the GAL root. A self-signed certificate is enough:

   ```sh
   openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -subj "/CN=carfish" \
       -keyout phone-key.pem -out phone-cert.pem
   ```

2. **Non-certified / aftermarket units, or a unit in a documented
   developer/engineering mode** may accept any certificate. Only do this on
   hardware you own, and follow the unit's own documentation.

3. **Licensed partners** — if you are (or work with) an Android Auto OEM/partner,
   obtain the certificate through your official Google partner channel, under the
   terms of your agreement.

For a stock, Google-certified car there is, honestly, **no legal path** for an
independent app today. Carfish is built so that everything *except* that final
certified-car handshake can be developed, tested and used legitimately.

---

## Build

Carfish is a Sailfish OS RPM. See [`app/README.md`](app/README.md) for full
developer notes; the short version:

```sh
# Device RPM (aarch64) via the Sailfish OS SDK, shadow build
mkdir -p build-aarch64 && cd build-aarch64
~/SailfishOS/bin/sfdk -c target=SailfishOS-5.1.0.11-aarch64 build ../app
# -> build-aarch64/RPMS/carfish-<version>-1.aarch64.rpm

# Headless desktop binary for protocol/media testing (no Silica)
cmake -S app -B build-host -DDESKTOP_BUILD=ON && make -C build-host -j
```

The car UI itself needs Sailfish Silica, so the desktop binary cannot show it:
give it a plain QtQuick scene with `--car-qml`, and look at the real UI on a
phone or in the SDK's emulator (see *Test without a car*).

The build needs [carfish-lib](https://github.com/IvanVojtko/carfish-lib). CMake
looks for it as the git submodule `app/external/carfish-lib`
(`git submodule update --init`), then as a checkout next to this repository
(`../carfish-lib`), then as an installed package; `-DCARFISH_LIB_DIR=<path>`
overrides. It is built static and linked into the app, so the RPM is unchanged.

**Continuous integration** builds the device RPM on every push — see
[`.github/workflows/build-rpm.yml`](.github/workflows/build-rpm.yml). A second
workflow, [`pages.yml`](.github/workflows/pages.yml), publishes the car screen's
design page (`docs/`) to GitHub Pages on every push to main. The RPMs
are uploaded as workflow artifacts (and attached to GitHub Releases on tags).

## Install & run

Download the RPM from [Releases](https://github.com/IvanVojtko/carfish/releases)
(or build it), then:

```sh
scp carfish-<version>-1.aarch64.rpm defaultuser@<phone-ip>:/home/defaultuser/
ssh defaultuser@<phone-ip> 'devel-su rpm -U --force /home/defaultuser/carfish-<version>-1.aarch64.rpm'
# installs and starts carfish-helper.service

# then launch "Carfish", point the cert/key fields at your PEM files, press Start
```

Headless / over SSH:

```sh
carfish --headless --mode wireless|usb|tcp-server --cert phone-cert.pem --key phone-key.pem
carfish --headless --preview     # render the car UI to ~/carfish-preview.png (no car)
carfish --headless --test-hw-encoder   # try the phone's hardware H.264 encoder (changes no setting)
```

The durable log is at `~/carfish.log` (rotated to `carfish.log.1` at 1 MB). GPS
positions are replaced by `<location>` in it; set `logLocation=true` in
`~/.config/carfish/carfish.conf` to keep them. During a session it records
stats every 10 s, the car's USB events and, if Carfish crashes, a backtrace.

## Test without a car

- `tools/fake_hu.py` (in carfish-lib) — a scriptable head unit over TCP
  (records the H.264 stream, taps the screen, toggles night mode).
- `app/tools/run_sim.sh` — starts the desktop build with carfish-lib's
  **windowed** simulator (`tools/hu_sim.py`), which shows the projected UI live,
  sends touch on click/drag, and plays the media audio; presets mimic real cars
  (resolution, margins, touch space).
- `carfish --headless --preview` — snapshot the UI to a PNG on the desk.
- `app/tools/shots/carshots.sh` — stills of every car screen from a real
  build: runs the preview on the SDK's emulator (or a phone) with sample data
  and a fixed sample position, once per screen size, day and night, and
  fetches one PNG per state. Its scene (`CarShots.qml`) can also tap the UI
  the way the car's touch screen does (`taps` in the plan) and reports what
  reacted. `app/tools/shots/designpage.py` turns a folder of those stills
  into the design page in `docs/car-ui/`.
- `carfish --headless --mode mirrorlink-local` with carfish-lib's
  `tools/fake_ml_hu.py --url http://127.0.0.1:8080/description.xml` — a
  scripted MirrorLink car; saves what the car would show as a PNG.

See [`app/README.md`](app/README.md) for details.

## Repository layout

```
app/            the app: C++/Qt sources, QML (phone UI + carqml/ projected UI),
                the root helper (helper/), packaging (rpm/, config/), icons,
                vendored openh264 (thirdparty/), and dev tools (tools/)
app/external/carfish-lib   the protocol + USB/wireless library (git submodule)
.github/workflows/         CI that builds the RPM
```

## Security & privacy

- No Google (or any third-party) key material is bundled or extracted; the app
  uses only certificate/key files you provide.
- The root helper does three fixed jobs (car Wi‑Fi + routing, the USB gadget
  switch, reading contacts) and exposes no general privilege. It serves
  only the Carfish executable, run by the phone's primary user (and root):
  the helper checks every caller and refuses anyone else.
- Map tiles, search, speed limits and routing go to the servers you configure
  (OpenStreetMap, Nominatim and OSRM by default). Nothing goes to TomTom
  unless you add a key; with one, the traffic layer asks it for the area on
  screen, and routing (unless switched to an OSRM server) sends it where the
  car is, the destination and, for traffic updates, the rest of the route.
- The dialer only places/tracks calls through the system voicecall daemon; call
  audio is carried by the car's Bluetooth hands-free, not by Carfish.

## License

Carfish is licensed under the **GPLv3**. The vendored encoder under
`app/thirdparty/openh264` is Cisco's OpenH264 (BSD‑2‑Clause); see that directory
for its license and notices. `app/thirdparty/gecko-camera` holds two interface
headers of Sailfish OS's gecko-camera (LGPL‑2.1‑or‑later), used to reach the
phone's hardware encoder; the library itself is not bundled.

"Android Auto" is a trademark of Google LLC. This project is independent and not
affiliated with Google.
