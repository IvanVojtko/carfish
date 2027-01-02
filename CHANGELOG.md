# Changelog

Carfish: phone-side Android Auto (projection) for Sailfish OS. Each release
has an aarch64 RPM on its [GitHub release](https://github.com/IvanVojtko/carfish/releases)
page. Built and tested for Sailfish OS 5.1.0.11.

## Unreleased

### Fixes
- **USB: a car that stopped asking for Android Auto.** A Suzuki (Bosch head
  unit) started Android Auto only when the cable went in while Carfish was
  already waiting. After it had seen the phone any other way (plugged in first,
  or a session ended with the cable still in) it never asked again, over
  replugs and a phone restart. The likely cause: the phone's system answers
  "yes" to a car's request at any time, also when Carfish is not listening, and
  then nothing follows. Three changes:
  - After a session Carfish keeps the phone as the car's accessory for as long
    as the cable is in, as an Android phone does. Normal USB (charging mode,
    file transfer) is back a few seconds after the cable is pulled.
  - A car that has the phone on its USB and does not ask gets Android Auto
    offered anyway, once: after 10 s, or after 3 s when it had asked before
    Carfish was waiting. If the car says nothing to it within 8 s, Carfish goes
    back to waiting.
  - The log says what the car did when it does not start Android Auto.

  Tested with a simulated car only; not in a real one yet.
- **Installing Carfish could cost the Jolla Phone its fingerprint unlock.** The
  install step refreshed the permissions of every system device node of one
  kind instead of only the USB accessory node it needs. On the Jolla Phone
  (2026) that left the fingerprint sensor's service unable to restart, so
  hours or days later fingerprint unlock stopped working, sometimes until the
  fingerprint service was restarted by hand. The install step now touches the
  accessory node only.

## 1.0.0-rc5 (2027-01-01)

The fifth release candidate for 1.0.0: the map works with OSM Scout Server 4,
navigation goes on in tunnels, the car's own GPS can be used, the phone's signal
and battery show under the clock, and the crash on closing the app is gone. It
also has fixes for connecting again, for touch and for the sound at the start,
after reports from several cars. The RPM is `carfish-1.0.0-rc5.aarch64.rpm`.

### Changes
- **More map with a tap.** A tap on the full map puts its buttons away: traffic,
  compass, overview, zoom and the buttons on the trip card. The next turn and
  the trip move to the edge in their place. Another tap brings everything back.
- **One TomTom key.** The TomTom map could keep a key of its own, and went on
  using it when the key under *Live traffic* was replaced: routing worked and
  the map stayed blue. The map, routing and live traffic now use the same key.
  A key that was only given to the map moves to *Live traffic*.
- **The phone's signal and battery under the clock.** One signal meter per SIM
  card, in slot order, with as many bars as the phone's own status bar shows. The
  battery is green while it charges, amber from 20% and red from 10%.
- **The car's own GPS.** Many cars share their position, often a better one than
  a phone's in a pocket. *GPS position* in the car's Settings has three choices:
  *Automatic*, *Always the car's* and *Always the phone's*. Automatic takes the
  car's once it agrees with the phone's, and goes back to the phone's when the
  car's stops, hangs or is somewhere else. With GPS off on the phone it goes by
  the car alone. *Always the car's* switches the phone's GPS off; a car that
  sends no position then has none on the map, and Settings says so.
  Tested with a simulated car; not in a real one yet.
- **Navigation goes on in a tunnel.** Without GPS the map stood still, and the
  rough positions a phone gets from the mobile network could start a new route.
  Carfish now asks the car for its own speed and moves along the route with it:
  the map, the next turn, the car's instrument cluster and the arrival time keep
  counting. The marker is paler while its place is an estimate. TomTom routes
  say where tunnels are and how long; on other routing servers the car's speed
  has to do. A car that doesn't report its speed gets the last GPS speed.
  Tested with simulated drives; not in a real tunnel yet.

### Fixes
- **OSM Scout Server 4 works as the map.** Version 4 no longer draws map
  pictures and only hands out vector tiles, so the map stayed empty. Carfish now
  draws the map from those itself, with a day and a night style of its own, in
  normal and double resolution. The server needs its default profile and the
  countries downloaded; the map data is current now, where the old pictures came
  from 2023. If the server is closed during a drive, Carfish starts it again and
  the map fills in. An older server that only has the pictures should still be
  used for those. Tested with version 4.0.1 in the emulator; not with a real
  older version, and not in a car yet.
- **No more blue map when a key is refused.** When the map provider refuses the
  API key, the car shows OpenStreetMap instead, and the settings page says so.
  The key is tried again at the next start.
- **The log says why map tiles fail**: the HTTP status the server answered
  with, and when the map changes to another provider.
- **Wireless Android Auto connects again after the first session.** An app
  opened from the car's launcher (or anything else Carfish started during a
  wireless session) kept the Bluetooth channel to the car open after the
  session had ended. Every new try then failed at once
  (`br-connection-create-socket` in the log) until the car dropped Bluetooth.
  Seen on a Jeep with Uconnect 5; not confirmed in the car yet.
- **Touches land where the finger is on a Jeep Uconnect 5.** The car names a
  touch panel of 800x480 and reports touches in the pixels of the picture it
  shows (1920x640). Taps were off until one near the right and one near the
  bottom edge had shown the panel to be too small.
- **A wired session ends with a goodbye.** Over USB, Stop (or closing the app)
  dropped the last messages, so to the car the phone vanished in the middle of
  Android Auto. A Suzuki with a Bosch head unit did not start Android Auto
  again after that, over replugs and a phone restart. This may be why; not
  confirmed in the car yet.
- **Touches land where the finger is on that Suzuki.** The car names its
  800x480 touch panel as 480x800. Until now *Car screen* had to be set to
  *video frame* by hand.
- **No burst of loud music from the phone.** Every song that started while the
  car was connected first played on the phone's own speaker for about a quarter
  of a second, at full volume, before it moved to the car. It now moves at once.
  Music that already plays when the car connects goes quiet on the phone while
  the car is asked for its speakers, instead of playing on until it answers; if
  the car says no, or nothing for 3 seconds, it is back on the phone.
- **No pops when the car's audio starts.** The car got a fraction of a second of
  sound and then nothing for up to 2 seconds, and the music began and ended in
  the middle of a wave. Now nothing is sent until the sound runs steadily, a
  little silence goes ahead of it, and it fades in. Measured on a phone with a
  simulated car; not confirmed in a real one yet.
- **No more crash when the app is closed.** After a session Carfish crashed on
  almost every exit: Sailfish's graphics plugin gives the phone's pages and the
  car screen one shared object, and Qt deleted it twice. Closing it during a
  session had a crash of its own, because the car screen was taken down after
  the phone's pages.
- **The log says why.** *Bluetooth is off on the phone* instead of BlueZ's code
  alone, every start with its connection (wireless or USB), the Stop button,
  and the status a car gives when it is asked for its WiFi too early.

### Known problems
- **No sound in a second call made right after the first**, over wireless
  Android Auto. The phone's sound server (PulseAudio) can crash as a call ends,
  and a call started before it is back stays silent in the car and on the
  phone. Wait about five seconds between calls. Seen on a Jolla Phone with
  Sailfish OS 5.2.0.23; Carfish does not work around it yet.

## 1.0.0-rc4 (2026-12-25)

The fourth release candidate for 1.0.0: it fixes a crash that kept Carfish from
starting in the car at all on some phones, keeps the turns right where a route
passes close to itself, looks for petrol stations when the car is not electric,
and can keep the music player off the map. The RPM is
`carfish-1.0.0-rc4.aarch64.rpm`.

### Changes
- **Petrol stations for cars that burn fuel.** The third button on the trip card
  always looked for chargers. It now looks for petrol stations, unless the car
  says that it is electric. *Where to?* lists what fits the car, and both for a
  plug-in hybrid or a car that does not say what it runs on.
- **The map without the music player.** With *Hide the music player* in the car's
  Settings on, the map has the whole screen. The music button in the menu bar
  shows the player, and a tap on the map hides it again.

### Fixes
- **No more crash on connecting on some phones** (#4). Carfish could close by
  itself just as the car opened its input channel, every time and before
  anything showed on the car's screen. A debugging aid of the protobuf library
  was built into Carfish and shared a few bytes of memory with the phone's
  graphics driver. It is no longer built in. Reproduced and fixed on a test
  phone; not confirmed yet by those who reported it.
- **A loose cable no longer closes Carfish.** Opened by the car and then
  disconnected, Carfish closes itself after a moment. When the car came back
  within that moment, it closed all the same and took the new connection with
  it.
- **Turns are no longer skipped where the route comes back close by.** With the
  position some 20 m off, a parallel road or a loop that the route takes later
  could count as reached: the turns in between were gone, and the trip could
  end early. The car is now followed along the route, only as far as it can
  have driven.
- **Distance and time left go by the road,** not by the straight line to the
  next turn. On winding roads both were too low, and before the first position
  the first stretch counted twice.
- **A stop without a route no longer spoils the trip.** When no route to a
  charging stop could be had, the old turns went on under the new name, and
  *Continue to …* was lost if its route failed. The trip now stays as it is
  until the new route is there, and a note on the map says when there is none.
- **Avoiding tolls, motorways or ferries survives a bad connection.** One failed
  request was taken for "this server cannot avoid them", and they were ignored
  until the next start.
- **MirrorLink: "parked" ends with the connection.** A car that connected again
  without saying whether it is parked was still taken for parked, which allows
  games.
- **The log no longer names people and places.** `~/carfish.log` held callers,
  dialled numbers, searched places and the music playing. They are no longer
  written, the first start removes them from the existing log, and only the
  phone's user can read the file.

### Known problems
- **No sound in a second call made right after the first**, over wireless
  Android Auto. The phone's sound server (PulseAudio) can crash as a call ends,
  and a call started before it is back stays silent in the car and on the
  phone. Wait about five seconds between calls. Seen on a Jolla Phone with
  Sailfish OS 5.2.0.23; Carfish does not work around it yet.

## 1.0.0-rc3 (2026-12-23)

The third release candidate for 1.0.0: a dropped connection no longer loses
the route, music stays paused through a call, the menu bar can sit at any edge
of the car screen, live traffic can show the slow roads alone, and a number of
crashes and freezes are fixed. The RPM is `carfish-1.0.0-rc3.aarch64.rpm`.

### Changes
- **The route survives a dropped connection.** When the link to the car drops
  and Carfish reconnects, over WiFi or USB, the car screen comes back as it
  was, with the route still running. Before, it started afresh and the route
  was gone. If the car stays away for three minutes the car screen is closed,
  and with it the GPS.
- **The menu bar on any edge.** *Menu bar* in the car's Settings docks it at the
  left, right, top or bottom, whatever the driving side is. *Automatic* keeps
  it where it was: at the driver's side, or along the bottom of an upright
  screen.
- **Only slow traffic.** With a TomTom key set, a switch in the car's Settings
  colours only the roads where traffic is slow, in orange and red, and leaves
  the ones that flow plain. Closed roads stay grey.
- **The voice button no longer opens the car's microphone.** Nothing uses it
  yet, and every press recorded the cabin to a file in the home folder until
  the next press. The recording is still there for testing
  (`recordMicrophone=true` in the settings file), for 30 seconds at most. An
  old `~/carfish-mic.wav` can be deleted.
- **Calls: music stays paused, and the log says where the call's sound went.** A
  player is paused for a call even when the phone or the car silenced it
  first, so it no longer runs on unheard, and music is not moved between
  outputs while a call is up. During a call `carfish.log` notes the phone's
  audio route, the car's Bluetooth audio and whether PulseAudio was
  restarted, to find out why a call came out of the phone instead of the
  car. No numbers or names; Bluetooth addresses are in it.
- **Ready for a spoken navigation voice.** Carfish has none yet, but the
  connection to the car can now carry one on the car's own voice channel, and
  the music then goes on quietly underneath instead of stopping. By Jakub
  Darowski (carfish-lib #57), with fixes on top. Not tried in a car yet.
- **Music plays on when the car only lowers it**, for a message of its own for
  example; before, it was paused. When Carfish disconnects it now tells the car
  it no longer needs the sound.
- **MirrorLink (experimental): two settings for cars that hide the phone while
  driving**, on the phone's main screen. *Report as certified*, off by default,
  tells the car Carfish is certified for driving. It is not: a car that checks
  still hides the picture, and the switch lifts a safety lock, so it is your
  decision. *Application certificate* sends a certificate file of your own, for
  a test head unit set up to trust it. Neither has been tried in a car.

### Fixes
- **Closing Carfish while music plays** no longer leaves the phone silent.
- **AAC sound** for cars that ask for it could not start; it now does.
- **A connection that broke while the picture was up** could crash Carfish.
- After a drive that changed from wireless to the cable, Carfish no longer
  starts wireless again for a car that has gone.
- **Wireless: a car that drives off is noticed** after about 15 seconds. The
  session used to go on for up to a quarter of an hour, and Carfish did not
  reconnect in that time.
- **The turn card no longer sticks on a turn already passed.** It moved on only
  when a GPS position fell within 25 m of the turn, which a fast exit, a wide
  junction or a tunnel could miss.
- **The car's instrument cluster no longer shows a turn of the last drive** when
  a new session starts.
- **A media player or PulseAudio that hangs no longer freezes the car screen.**
- After a wireless drop a running game stops, and the car has to report
  "parked" again before one can be started.
- **The root helper serves only Carfish.** Other programs and other users of
  the phone can no longer ask it to change the WiFi or USB setup, and it no
  longer keeps its working files in `/tmp`.

### Known problems
- **No sound in a second call made right after the first**, over wireless
  Android Auto. The phone's sound server (PulseAudio) can crash as a call ends,
  and a call started before it is back stays silent in the car and on the
  phone. Wait about five seconds between calls. Seen on a Jolla Phone with
  Sailfish OS 5.2.0.23; Carfish does not work around it yet.

## 1.0.0-rc2 (2026-12-22)

The second release candidate for 1.0.0: video that stalled at 2 frames a
second on older head units is fixed, a call no longer takes the car screen
away from the map, and the search keyboard can be put away. The RPM is
`carfish-1.0.0-rc2.aarch64.rpm`.

### Changes
- **A call no longer takes the car screen.** A call that arrives or starts
  while the map (or anything but the Phone screen) is showing docks as a bar
  along the top: who it is, with answer and decline while it rings, mute and
  hang up after. The map, the next turn and the trip stay on screen, a little
  lower. A tap on the bar opens the Phone screen, which shows the call in full
  and has the keypad. Under a full-screen map on a landscape screen the bar
  takes the place of the now playing bar for as long as the call lasts.
- **Destination search: the keyboard can be put away.** The Search key, or
  moving the list of results, hides the keyboard so the whole list shows;
  a tap on the search line brings it back. On a wide, low screen (a dashboard
  strip) the keyboard now sits at the driver's side with the list beside it,
  in place of a keyboard stretched across the whole width with two results
  above it. The contact search on the Phone screen is laid out the same way.
- **Larger buttons on the trip card.** End route, search and chargers are
  full-size touch targets, further apart, so a near miss no longer ends the
  route.
- **Upright screens: now playing shows the whole title.** On a narrow upright
  screen the strip above the rail is higher, the title and artist have the
  full width beside the cover and the buttons sit under them. Before, the
  title was cut after about ten letters.
- **Small screens: the map keeps the screen while a route is driven.** On a
  small landscape screen (800x480) the map beside now playing is too narrow
  for the turn, the trip and the speed. There, a route that starts gives the
  map the whole screen; when now playing is opened during the route the trip
  card shows the time and the distance alone, and the map takes the screen
  back 20 seconds after the last touch.

### Fixes
- **Video no longer stalls at 2 frames a second on older head units.** A car
  that takes only 2 unacknowledged frames and is slow to acknowledge a large
  key frame (seen in a Skoda with a Panasonic MIB Einstieg, over wireless
  Android Auto) got a key frame and one more frame each second with the
  hardware encoder, and only key frames, about 6 a second, with the software
  one. A frame the car has no room for now waits for it instead of being
  dropped, and the car screen draws no new frame until the car has room.
  Against a simulated car like that: 14 frames a second with either encoder
  (that car's own limit), 30 with a fast one. Not yet tried in a car. The
  log's stats line now shows how long the car takes to acknowledge a frame.
- A pane of the car screen (search, Phone, Settings, Apps, the play queue)
  keeps its layout when its height changes while it is open.

### For developers
- `carshots.sh` knows three more states (`call-banner`, `call-bar`,
  `search-results`) and prints the tap test's results for each screen size.

## 1.0.0-rc1 (2026-12-21)

A release candidate for 1.0.0: the car screen is rebuilt as a Sailfish
screen, the map answers to a finger, routes are shown before they are driven,
and the phone does much less work for the car picture. The RPM is
`carfish-1.0.0-rc1.aarch64.rpm`.

### Changes
- **The car screen is now a Sailfish screen.** The whole car UI is rebuilt
  from Sailfish Silica components and takes its colours from the phone's
  ambience, in place of the Android Auto look. What you do where is unchanged.
  - The navigation rail is a panel docked at the driver's edge (along the
    bottom on an upright screen) with Sailfish icons; the open app is lit in
    the ambience colour.
  - Over the map sit glass cards: the turn (distance in the ambience colour,
    lanes above it), the trip (time left, distance, arrival, battery) and the
    round map buttons. The route line and the car's arrow take the ambience
    colour too; with live traffic switched on the route stays blue when the
    ambience colour is one of the traffic colours.
  - A faster route on offer shows a bar that runs down until the offer goes
    away.
  - The posted limit and your speed share one chip at the map's corner: the
    limit as a road sign, the speed beside it. Over the limit the chip turns
    red.
  - Now playing is a panel docked beside the map, with the position and
    length of the track.
  - Phone, Apps, Settings, Entertainment, the destination search and the
    play queue are Sailfish pages: page headers, lists that light up under
    the finger, switches, sliders and Sailfish's own dial pad. Apps shows
    each app's icon.
  - The car's day / night mode picks Sailfish's light or dark colour scheme.
  - Sizes follow Sailfish's own, scaled as a whole to the car's screen from
    the density the car reports for it: text and touch targets come out the
    same physical size in every car. A large screen (the Ford's upright one)
    now shows more instead of showing everything bigger, and a car that
    offers the same screen at two resolutions gets the same layout at both.
    MirrorLink, where the car reports no such density, goes by the pixels.
  - A roundabout shows as one on the turn card: the ring, the way round it
    and out, and the number of the exit to take.
  - With a music player that can seek, the progress line is a slider: drag
    it and playback jumps there when you let go.
- **Phone, on the car screen.** The contact search now has a keyboard (it
  had a field but nothing to type with), and during a call a keypad button
  opens the dial pad for menus and voicemail.
- **The map answers to a finger.** Drag it to look around: the car's arrow
  stays on its road and a lit button above the zoom buttons brings the map
  back to the car. While you are being guided and the car is moving, the
  map goes back by itself 20 seconds after you let it be. A long press picks
  the place under the finger: a card names it and *Route* shows the way
  there. A new button during guidance shows the whole of the route that is
  left. Dragging works in the 3D view too. (Two-finger zoom is not there:
  the zoom buttons are.)
- **Routes are shown before they are driven.** Picking a destination (from
  the search, a saved place, a long press on the map) lays the way there out
  on the map with up to two other routes: each with its time, arrival,
  length, main road, traffic delay and, in an electric car, the charge on
  arrival. Tap a route in the list or on the map to choose it, then *Start*.
  Left alone, the first route starts by itself after 10 seconds; touching
  the list or the map stops the countdown. A charging stop added during a
  trip still starts at once.
- **Avoid toll roads, motorways, ferries.** Three switches under *Routes* in
  the car's Settings. They work with TomTom routing. The public
  OpenStreetMap routing servers cannot leave roads out: with those the
  routes stay as they are (the screen says so).
- **Destinations from the phone.** *Destination* on the phone's main screen
  searches with the phone's own keyboard, or picks Home, Work or a recent
  destination, and sends the place to the car screen, which shows the routes
  there. With no car connected the place is kept for two hours and opens
  when one connects.
- **geo: links.** Carfish offers itself for `geo:` links, so a place opened
  from another app can go to the car the same way (one that only names an
  address opens the Destination search). If another map app is installed,
  which of them opens such links is the system's choice:
  `xdg-mime default carfish-open-url.desktop x-scheme-handler/geo` picks
  Carfish.

- **Size.** *Size* in the car's Settings makes everything on the car screen
  smaller or larger (80 to 130 %), for a car whose screen comes out too
  small or too large for your eyes. A small screen has little room to grow.
- **The phone works less for the car picture.** The car screen is drawn and
  encoded when something on it changes (then a few frames more, and about one
  a second while nothing does). Before, 30 pictures a second were made and
  encoded whatever the screen showed. Encoding and the colour conversion
  before it also moved off the thread the car UI runs on, and the conversion
  got several times faster.
- **Hardware video encoder.** Where the phone has one Carfish can use, the
  phone's own H.264 encoder now makes the car picture, in place of the
  encoder Carfish brings along. Not every phone's encoder is any use for
  this: one that gives the car no picture within three seconds (or a picture
  cars need not be able to show) is given up for Carfish's own, and
  *Hardware video encoder* on the phone's main screen goes off and says why.
  It also goes off if Carfish or the phone stopped while the encoder was
  starting. The same switch turns it off by hand; switching it back on tries
  it first with two seconds of test pictures, and it only goes on if video
  came out. A phone's encoder cannot be asked for a full picture when the car
  wants one (when it first shows Android Auto, or comes back to it), so
  Carfish starts the encoder anew at that moment: against the test head unit
  the picture is there a quarter to half a second after the car asks. It has
  run in one car (a Hyundai, over USB); that quick first picture has only
  been measured against the test head unit so far.

  What the car picture costs the phone, as a share of one processor core,
  for the whole of Carfish. Measured on a Jolla Phone at 1920x1080 against
  the test head unit:

  | The car screen shows | 0.7.0 | 1.0.0-rc1, Carfish's encoder | 1.0.0-rc1, hardware encoder |
  |---|---|---|---|
  | A still screen | 77 % | 8 to 20 % | 6 to 11 % |
  | The map moving in every frame | 88 % | 94 to 100 % | 73 % |

  With the map moving all the time, Carfish's own encoder takes as much as
  before in total, but 68 % of it is now on the encoder's thread and the car
  UI is left with 24 % where it had nearly the whole core. With the hardware
  encoder the phone's fast cores ran at 0.9 GHz on average, against 2.2 GHz
  with Carfish's encoder.
- **Speed tolerance.** *Speed limit* in the car's Settings sets how far over
  a posted limit (0 to 20 km/h) the speed may go before the chip turns red,
  for countries that enforce limits with a tolerance. It starts at none.

### Fixes
- **A route survives a look at the car's own screens.** Leaving Android Auto
  for the car's settings, radio or reversing camera and coming back cancelled
  a running route, and put the screen back on its first page. The car screen
  is now kept while the car shows its own: guidance goes on in the meantime
  (the instrument cluster still gets its turns), and the route, the open
  page and a search in progress are there when Android Auto is shown again.
- The system bus rejected Carfish's policy file for the car's WiFi (a
  malformed comment in it), so the permission it grants was never applied.
- Wireless: no internet on the phone while on the car's WiFi when mobile data
  was not connected at the moment of joining. The helper now writes what the
  mobile data connection is doing to the log and asks the system to connect
  it, where before it waited in silence.
- Wireless: the phone leaves the car's WiFi whenever Android Auto lets go of
  it, and the helper carries a car WiFi session over its own restart; before,
  the phone could stay on the car's network, which has no internet.

### For developers
- During a session the log has a line every 10 s with what the video
  encoder did: frames, and the time a frame took to convert and to encode.
- The log's `video config` lines name the codec of every video mode a head
  unit offers (H.264, H.265, ...), to see which cars offer more than H.264.
- `carfish --headless --test-hw-encoder` tries the hardware encoder from a
  shell (size with `--preview-size`, 1920x1080 if not given), keeps what it
  made as `~/carfish-hwtest.h264` and changes no setting.
- `app/tools/shots/carshots.sh` makes stills of every car screen from a real
  build in the SDK's emulator (or on a phone), with sample data and a fixed
  sample position, for several screen sizes, day and night. Its test scene
  can also tap through the UI the way the car's touch screen does.
- `docs/car-ui/` is a design reference for the car screen (principles,
  colours, sizes, parts and a still of every state), generated by
  `app/tools/shots/designpage.py`. A workflow publishes it to GitHub Pages on
  every push to main, rebuilding the page around the stills that are checked
  in (making new stills needs the emulator, so that stays a manual step).
- `carshots.sh` knows four more states (`panned`, `overview`, `preview`,
  `pin`), and the tap test drags, long-presses and checks that the place
  under a dragging finger stays under it (`carScreen.swipe()` and `hold()`,
  preview only, beside `tap()`).
- The car UI needs Sailfish Silica, so the desktop build no longer shows it
  (`run_sim.sh`, `carfish-preview`): use the emulator.

## 0.7.0 (2026-12-19)

### New features
- **MirrorLink (experimental).** A *Protocol* choice on the main screen picks
  Android Auto or MirrorLink, for cars that have MirrorLink but no Android
  Auto. MirrorLink runs over the USB cable (the phone becomes a small network
  for the car) and shows the same car UI. It hasn't been seen working in a car
  yet: in the one try so far the car never talked to the phone over USB. When
  that happens the status line says so after 20 seconds, and the log records
  what the USB port looked like before and after the switch (no cable, a
  charger, a cable or socket that only carries power, or a car that was
  talking to the phone and did not come back), so a log from a failed try
  shows where it stopped. Without a certificate from the MirrorLink
  consortium, which no longer issues them, the car shows the phone only while
  it is parked. Sound plays over the phone's Bluetooth link to the car. If the
  car lists Carfish but never shows it, *Car compatibility* changes how the
  phone describes itself. Automatic start over USB follows the chosen
  protocol. *CarPlay* is listed too, as coming soon.
- **Entertainment: DOOM in a parked car.** A fourth button on the car's
  navigation rail (after Maps, Music and Phone) opens Entertainment, which
  runs id Software's original DOOM (from its GPL source release) on the car
  screen, played with a Bluetooth or USB game controller (or keyboard)
  connected to the phone. It only runs while the car reports that it is
  parked: when the car starts moving the game pauses at once, hides, goes
  silent and hands the controller back, and continues only when you tap
  Resume with the car parked again. The game files are not included: copy
  `doom.wad`, `doom2.wad` (or the free shareware `doom1.wad`) to
  *Documents/Doom* on the phone. Sound effects play through the car, kept in
  step with the picture: cars hold up to a second of audio before playing it,
  so while a game runs Carfish keeps that queue short (and gives it back for
  music afterwards). Music isn't played yet. The Exit button sits beside the
  picture, not on it.
- **Car screen adjustments.** For a head unit that describes its screen
  wrongly, *Car screen* on the main screen sets the margins by hand and picks
  how its touches map. The settings are kept per car and apply at once while
  connected: while the page is open, the car screen shows a red frame at the
  edges of the picture and a circle where each tap landed.
- **A choice of maps.** The main screen has a list of map providers:
  OpenStreetMap (as before), OpenStreetMap France, Humanitarian, OpenTopoMap,
  basemap.at (Austria), and with your own API key Stadia Maps, Thunderforest,
  TomTom (it uses the live-traffic key) and CARTO. A custom tile server is
  still there. The map shows the chosen provider's credit line, and a
  provider that stops at a coarser zoom level is drawn enlarged beyond it.
- **Offline maps.** *Offline maps* on the main screen downloads a country, a
  region or a town to the phone: search the area, pick the detail (overview,
  roads, streets, full), and see the size first. The car map then draws that
  area from storage, with no connection, and shows the coarser level enlarged
  where the detail runs out. Downloads can be paused, resumed, updated and
  deleted, and go on with the screen off while Carfish is open.
- **Downloads respect the provider's terms.** OpenStreetMap's servers and most
  free providers forbid downloading areas, so the app refuses there and says
  why. Downloads work with your own tile server, with basemap.at, and up to
  100 MB with Stadia Maps.
- **OSM Scout Server as the map.** For whole countries with no connection,
  Carfish can take its tiles from OSM Scout Server on the phone, and starts it
  when needed. It needs that app's raster tiles profile and map data.
- **Real night maps.** At night the car map shows the provider's own night
  style where it has one (TomTom, Stadia Maps, Thunderforest, CARTO, OSM Scout
  Server) instead of the day map under a dark tint. The switch keeps the old
  map on screen until the new one has loaded. Other providers are dimmed as
  before; the provider list says which have a night style.
- **Large, sharp map.** With a provider that has double-resolution tiles
  (TomTom, Stadia Maps, Thunderforest, CARTO, basemap.at, OSM Scout Server, or
  a custom URL with `{r}`) the car map shows the same area with text and roads
  twice the size, in full sharpness. On by default; *Large, sharp map* on the
  main screen turns it off. Downloaded areas stay in normal resolution and
  are used when there is no connection.
- **Routes that follow live traffic.** With a TomTom key set, routes now come
  from TomTom's routing instead of the OSRM demo server: the route, the time
  left and the arrival time take the traffic into account, and are brought up
  to date every 5 to 15 minutes on the way. The trip card shows the delay
  ahead ("9 min delay", amber from 3 minutes, red from 10), and the slow
  stretches of the route are drawn orange and red. When another route would
  save a few minutes, a *Faster route* card offers it: a tap takes it, and it
  goes away by itself otherwise. Motorway exits are named by number and
  signpost. *Routing* on the main screen switches back to an OSRM server; if
  TomTom doesn't answer, a route still comes from OSRM.
- **3D view.** The compass button now steps through north-up, heading-up and
  3D: the map laid back and seen from behind the car, with the road ahead
  running into the distance. The choice is kept between drives.

### Improvements
- **The map no longer blanks while driving.** A zoom step (by hand, or with
  speed during navigation) used to clear the whole map until the new tiles
  arrived; the previous level now stays underneath until they do. A coarser
  backdrop is loaded around the car, so a tile that is late shows blurred
  instead of empty. Tiles nearest the car load first, and tiles already on
  screen are kept when the map moves on.
- **The map loads ahead of the car.** The margin of tiles loaded around the
  view now leans the way the car is going: twice as far ahead, half as far
  behind. With a provider that allows it (your own tile server, basemap.at,
  Stadia Maps, OSM Scout Server) the map also loads the next minute and a half
  of the route before the car gets there, or the road straight ahead when no
  route is set, and the next zoom level before a speed zoom step. A
  coverage gap then passes unnoticed. OpenStreetMap's own servers and the
  other free ones forbid loading ahead of the view, so there it is the margin
  only; the provider list says which is which.
- **Steadier zoom with speed.** Zooming back in waits until the speed is well
  under the threshold, and steps are at least 15 s apart, so a speed around
  60 or 100 km/h doesn't keep redrawing the map.
- **Fewer false "off route" reroutes.** The distance to the route is measured
  to its line, not to its nearest point, so a long straight stretch with few
  points no longer counts as leaving it. A route that arrives after the car
  has moved on skips the instructions already behind it.
- **Music for head units that ask for compressed sound.** Carfish always
  offered music uncompressed and ignored what the head unit asked for. One
  that asks for AAC now gets AAC; this needs the `gstreamer1.0-libav` package
  on the phone, and without it Carfish says so in the log. The log also lists
  what each of the car's audio outputs asks for, and says when the car does
  not answer the music setup. Not confirmed in a car yet: it follows a report
  of a Mitsubishi (Bosch head unit) that never played music.
- A route request still on its way when navigation is stopped no longer
  starts it again.
- The tile cache holds 1 GB instead of 300 MB.
- A tile that fails to load is logged without its query string, so an API key
  no longer ends up in the log.

### Fixes
- **USB is given back when the app dies.** If Carfish crashed or was killed
  during a wired session (Android Auto or MirrorLink), the phone stayed in the
  session's USB mode, with no charging-mode or file-transfer connection to a
  computer, until the next session. The helper now notices that the app is
  gone and restores the normal USB mode at once.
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
