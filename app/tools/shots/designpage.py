#!/usr/bin/env python3
"""Build the car screen's design page.

    designpage.py STILLS_DIR [OUT_DIR]     from a folder of carshots.sh stills
    designpage.py --from-images [OUT_DIR]  from the images already in OUT_DIR

Writes OUT_DIR/index.html and, in the first form, OUT_DIR/img/*.webp
(default OUT_DIR: docs/car-ui at the top of the repository). The page is
static, so GitHub Pages can serve it as it is. Only the stills the page
shows are converted; the stills carry sample data only (see CarShots.qml).

The first form is for after carshots.sh has made new stills (that needs the
Sailfish emulator, so it is done by hand). The second rebuilds the page
around the images that are checked in: the Pages workflow runs it on every
push to main, so the text here is all it takes to change the page.

Needs Pillow with WebP support.
"""
import html
import os
import subprocess
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", ".."))

TITLES = {
    "drive": "Map and music, navigating",
    "nav": "Full map: lanes, a faster route on offer",
    "nav-bare": "Full map, the buttons put away by a tap",
    "roundabout": "Roundabout, third exit",
    "speeding": "Over the limit (40 posted, 5 tolerated)",
    "panned": "The map dragged away from the car",
    "panned-bare": "The buttons put away, the map dragged",
    "overview": "The whole route that is left",
    "preview": "Routes to a destination, before starting",
    "pin": "A place picked by a long press",
    "map": "Full map, no route",
    "map-bare": "Full map, no route, the buttons put away",
    "traffic": "Live traffic: every road coloured",
    "traffic-slow": "Live traffic: only slow traffic",
    "split": "Map and music, no route",
    "nomedia": "No music player open",
    "search": "Destination search: saved places",
    "search-typing": "Destination search: typing",
    "search-results": "Destination search: the keyboard put away",
    "queue": "Play queue",
    "phone": "Phone: recent calls",
    "phone-contacts": "Phone: contacts",
    "phone-contacts-search": "Phone: contact search",
    "phone-keypad": "Phone: keypad",
    "call-banner": "A call rings while navigating",
    "call-bar": "In a call, the map still on screen",
    "call-incoming": "Incoming call, on the Phone pane",
    "call-active": "In a call",
    "call-keypad": "In a call, keypad open",
    "settings": "Settings",
    "settings-menubar": "Settings: where the menu bar docks",
    "settings-gps": "Settings: the car's GPS or the phone's",
    "settings-traffic": "Settings: only slow traffic",
    "settings-player": "Settings: hide the music player",
    "nav-noplayer": "The music player hidden: the map alone",
    "media-noplayer": "The music button shows it, a tap on the map hides it again",
    "nav-petrol": "A car that burns fuel: the trip card finds petrol stations",
    "stations-petrol": "Petrol stations nearby",
    "stop-petrol": "On the way to a petrol stop",
    "apps": "Apps",
    "games": "Entertainment (car not parked)",
}
ALL = list(TITLES)

SIZES = [
    ("hd", "1280 × 720 at 240 dpi", "The common 16:9 head unit."),
    ("small", "800 × 480 at 160 dpi", "A small 7-inch unit. Same layout as above: the density makes it so. "
                                       "Beside now playing the map is too narrow for the driving cards, so "
                                       "while a route is driven the trip card drops its buttons there, and "
                                       "the map takes the screen back 20 seconds after the last touch."),
    ("ford", "1042 × 1080 at 185 dpi", "The visible part of a large upright panel in its 1080p mode. "
                                         "Taller than wide, so the rail runs along the bottom."),
    ("fordlow", "695 × 720 at 123 dpi", "The same panel in its 720p mode: fewer pixels, the same layout."),
    ("tall", "720 × 1280", "An upright screen. No density given, so sized from the pixels. Now playing "
                           "is a higher strip here, with the buttons under the title."),
    ("fullhd", "1920 × 1080", "No density given, so sized from the pixels."),
]


def git(*args):
    try:
        return subprocess.check_output(("git", "-C", REPO) + args, stderr=subprocess.DEVNULL).decode().strip()
    except Exception:
        return ""


class Page:
    def __init__(self, stills, out):
        self.stills, self.out = stills, out
        self.used = {}
        self.shown = 0

    def fig(self, name, caption=None, cls=""):
        """One still as a figure; converts it on first use."""
        webp = os.path.join(self.out, "img", name + ".webp")
        if name not in self.used:
            if self.stills is None:          # --from-images: what is checked in
                if not os.path.exists(webp):
                    return ""
                with Image.open(webp) as im:
                    self.used[name] = im.size
            else:
                src = os.path.join(self.stills, name + ".png")
                if not os.path.exists(src):
                    return ""
                im = Image.open(src).convert("RGB")
                im.save(webp, "WEBP", quality=84, method=6)
                self.used[name] = im.size
        w, h = self.used[name]
        state = name.split("-", 2)[2]
        text = html.escape(caption if caption else TITLES.get(state, state))
        self.shown += 1
        lazy = ' loading="lazy"' if self.shown > 2 else ""   # the first two are in view at once
        return ('<figure class="%s"><a href="img/%s.webp"><img%s width="%d" height="%d" '
                'src="img/%s.webp" alt="%s"></a><figcaption>%s</figcaption></figure>'
                % (cls, name, lazy, w, h, name, text, text))

    def grid(self, names, cls="g3", captions=None):
        figs = [self.fig(n, (captions or {}).get(n)) for n in names]
        return '<div class="grid %s">%s</div>' % (cls, "".join(f for f in figs if f))


CSS = """
:root { color-scheme: dark; --bg:#121519; --fg:#e7eaee; --dim:#9aa5b1; --line:#2a2f36; --card:#1a1e24; --hl:#ffad80; }
* { box-sizing: border-box; }
body { margin:0; background:var(--bg); color:var(--fg); font:16px/1.55 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif; }
main { max-width:1180px; margin:0 auto; padding:32px 24px 96px; }
h1 { font-weight:300; font-size:40px; line-height:1.15; margin:24px 0 8px; }
h2 { font-weight:300; font-size:28px; margin:64px 0 12px; padding-top:20px; border-top:1px solid var(--line); color:var(--hl); }
h3 { font-weight:500; font-size:18px; margin:32px 0 8px; }
p, li { max-width:74ch; }
.lead { font-size:19px; color:var(--dim); }
a { color:var(--hl); }
nav { display:flex; flex-wrap:wrap; gap:6px 18px; margin:24px 0 8px; font-size:15px; }
code { background:var(--card); padding:1px 5px; border-radius:4px; font-size:14px; }
figure { margin:0; }
figure img { display:block; width:100%; height:auto; border-radius:6px; border:1px solid var(--line); background:#000; }
figcaption { color:var(--dim); font-size:13.5px; margin:6px 2px 0; }
.grid { display:grid; gap:18px 16px; margin:18px 0; }
.g1 { grid-template-columns:1fr; } .g2 { grid-template-columns:repeat(2,1fr); }
.g3 { grid-template-columns:repeat(3,1fr); } .g4 { grid-template-columns:repeat(4,1fr); }
@media (max-width:900px) { .g3,.g4 { grid-template-columns:repeat(2,1fr); } }
@media (max-width:560px) { .g2,.g3,.g4 { grid-template-columns:1fr; } }
table { border-collapse:collapse; margin:14px 0; width:100%; font-size:15px; }
th, td { text-align:left; vertical-align:top; padding:8px 12px 8px 0; border-bottom:1px solid var(--line); }
th { color:var(--dim); font-weight:500; }
.sw { display:inline-block; width:14px; height:14px; border-radius:3px; margin-right:7px; vertical-align:-2px; border:1px solid #0006; }
.note { background:var(--card); border-left:3px solid var(--hl); padding:12px 16px; border-radius:4px; margin:18px 0; max-width:78ch; }
footer { color:var(--dim); font-size:14px; margin-top:72px; border-top:1px solid var(--line); padding-top:16px; }
"""


def build(stills, out):
    os.makedirs(os.path.join(out, "img"), exist_ok=True)
    if stills is not None:                   # new stills replace all the images
        for f in os.listdir(os.path.join(out, "img")):
            if f.endswith(".webp"):
                os.remove(os.path.join(out, "img", f))
    p = Page(stills, out)
    rev, date = git("rev-parse", "--short", "HEAD"), git("log", "-1", "--format=%cs")
    b = []
    add = b.append

    add("""<h1>Carfish car screen</h1>
<p class="lead">Design reference for the screen Carfish projects to the car: what it is built from, the
rules it follows, and every state as it renders. Carfish is the phone side of Android Auto for Sailfish OS;
its car screen is made of Sailfish Silica components and wears the phone's ambience.</p>
<nav><a href="#principles">Principles</a><a href="#anatomy">Anatomy</a><a href="#colour">Colour</a>
<a href="#size">Size</a><a href="#parts">Parts</a><a href="#screens">Screens</a><a href="#day">Day</a>
<a href="#sizes">Screen sizes</a><a href="#rhd">Right-hand drive</a><a href="#menubar">Menu bar position</a>
<a href="#rules">Rules for new screens</a>
<a href="#stills">Making the stills</a></nav>""")
    add(p.grid(["wide-night-drive"], "g1", {"wide-night-drive": "Map and music while navigating, 1920 × 720, night."}))
    add("""<div class="note">Every picture here is a frame from the real build, rendered by
<code>carfish --headless --preview</code> in the Sailfish SDK's emulator. The position is a fixed sample
point in Helsinki, and the contacts, places, apps and music are made up. The orange is the emulator's ambience:
on a phone the colour is that phone's.</div>""")

    # ------------------------------------------------------------ principles
    add("""<h2 id="principles">Principles</h2>
<ol>
<li><b>It is a Sailfish screen.</b> Page headers, list rows, switches, sliders, buttons, the dial pad and
the icons are Silica's own, with Silica's sizes and spacing. Nothing imitates another system's look.</li>
<li><b>One colour, from the ambience.</b> The phone's highlight colour marks what is active or what
matters next: the open app, the distance to the turn, the time left, the route line, the car's arrow.
A few meanings keep their own colour whatever the ambience (see <a href="#colour">Colour</a>).</li>
<li><b>The map is the screen.</b> It fills the frame. What belongs to the car as a whole is docked
(the rail, now playing); what belongs to the drive floats over the map as glass (turn, trip, speed).</li>
<li><b>Day and night are Silica's two colour schemes.</b> The car's light sensor, or the driver, picks
light or dark; the same layout serves both.</li>
<li><b>The same physical size in every car.</b> The UI is laid out in Silica's own units and scaled as a
whole from the density the car reports, so a button is as large under the finger on a small screen as
on a large one. A larger screen shows more, not bigger.</li>
<li><b>Glanceable while driving, complete when parked.</b> The driving view carries a handful of large
values. Lists, keyboards and settings live in panes that cover the map and are meant for a stop or a
passenger.</li>
</ol>""")

    # --------------------------------------------------------------- anatomy
    add("""<h2 id="anatomy">Anatomy</h2>""")
    add(p.grid(["wide-night-nav"], "g1", {"wide-night-nav": "The driving view with everything showing."}))
    add("""<table>
<tr><th style="width:22%">Part</th><th>What it is</th></tr>
<tr><td>Navigation rail</td><td>A docked panel at the driver's edge (along the bottom on a screen taller
than wide, or on the edge picked in Settings: see <a href="#menubar">Menu bar position</a>), one
<code>Theme.itemSizeMedium</code> thick. The time, under it the phone's mobile signal (one meter per SIM
card) and battery, then Maps, Music, Phone and Entertainment;
Apps and Settings at the far end. The open app has its icon in the highlight colour, a wash that fades
away from the screen edge, and a bar at the edge.</td></tr>
<tr><td>Map buttons</td><td>Round glass buttons in a column beside the rail: live traffic (when a key is set),
the compass (north-up, heading-up, 3D), search. Zoom is a glass pill at the bottom of the column. A tap on
the full map puts them all away, and another brings them back: see
<a href="#bare">Only the map and the drive</a>.</td></tr>
<tr><td>Turn card</td><td>Glass, top, beside the buttons. The arrow and the distance in the highlight colour,
the street to turn onto in the primary colour. Lanes sit above when the route knows them (and the map is high enough for them over the
notes): the lanes to
take in the highlight colour, the rest faint. A roundabout is drawn as one, with its exit number.</td></tr>
<tr><td>Trip card</td><td>Glass, bottom. The time left, large, in the highlight colour (amber from three
minutes of traffic delay, red from ten); then distance, arrival time and the battery at arrival; then
end route, search and stations as full-size buttons, well apart. The stations are chargers for an electric
car and petrol stations for any other. On a narrow map it moves above the speed
chip; beside now playing on a small screen it is the two lines alone.</td></tr>
<tr><td>Notes</td><td>One-line glass cards above the trip card: a faster route (with a bar that runs down
until the offer ends), a charging or petrol stop, a low battery at arrival (red).</td></tr>
<tr><td>Speed chip</td><td>Glass, far bottom corner: the posted limit as a road sign and the speed beside
it. The chip turns red above the limit plus the tolerance set in Settings.</td></tr>
<tr><td>Now playing</td><td>A docked panel: a column at the far side where the area beside the rail is
clearly wider than tall, a strip along its bottom where it is not, a slim bar under a full-screen map. Cover, title, a seek slider when the player can seek,
and a wide play button in the highlight colour. Where a strip is too narrow for the title beside the
buttons, it is higher and the buttons go under the title. <i>Hide the music player</i> in Settings leaves the
bar out: the map is alone until the music button is tapped.</td></tr>
<tr><td>Call bar</td><td>A call does not take the screen. A docked bar along the top of everything beside
the rail says who it is, with answer and decline while it rings, mute and hang up after; the map, a pane,
whatever was there gets that much lower. A tap on the bar opens the Phone pane, which shows the call in
full and has no bar. Under a full-screen map in landscape the bar takes the place of now playing.</td></tr>
<tr><td>Panes</td><td>Phone, Apps, Settings, Entertainment, the destination search and the play queue fill
the area beside the rail and hide the map. Each is a Sailfish page: a header at the top right, content
below. A keyboard sits under its list and can be put away for the list (the Search key, or moving the
list); on a wide, low screen it keeps to the driver's side with the list beside it.</td></tr>
</table>""")

    # ---------------------------------------------------------------- colour
    add("""<h2 id="colour">Colour</h2>
<p>Colours are never written down in the scene: they come from the Silica palette of the container the
whole UI sits in, whose colour scheme follows the car's day / night mode. Silica derives the highlight
colour that suits each scheme from the ambience.</p>
<table>
<tr><th style="width:30%">Role</th><th>Source</th><th>Used for</th></tr>
<tr><td>Highlight</td><td><code>palette.highlightColor</code></td><td>The open app, turn distance and
arrow, time left, headers, pressed text, the route line and the car's arrow</td></tr>
<tr><td>Primary / secondary text</td><td><code>palette.primaryColor</code>,
<code>palette.secondaryColor</code></td><td>Names and values / details and units</td></tr>
<tr><td>Glass</td><td><code>palette.overlayBackgroundColor</code> at 82 % (night) or 88 % (day)</td>
<td>Cards and buttons over the map. By day they also get a hairline edge: without it
they sit light on a light map</td></tr>
<tr><td>Docked panel</td><td>the same colour at 93 %</td><td>Rail, now playing</td></tr>
<tr><td>Pane background</td><td>the overlay colour washed with <code>palette.highlightBackgroundColor</code>
(16 % fading to 5 % by night, 7 % to 2 % by day)</td><td>Panes; opaque, the map under them is not drawn</td></tr>
<tr><td>Press</td><td><code>palette.highlightBackgroundColor</code> at Silica's highlight opacity</td>
<td>Rows, keys and glass under the finger</td></tr>
</table>
<h3>Colours that do not follow the ambience</h3>
<table>
<tr><th style="width:30%">Colour</th><th>Meaning</th></tr>
<tr><td><span class="sw" style="background:#e5392f"></span><code>#e5392f</code></td><td>Over the limit, a
missed call, hang up, a low battery, ten minutes or more of delay. Also the ring of the limit sign.</td></tr>
<tr><td><span class="sw" style="background:#f5a623"></span><code>#f5a623</code></td><td>Caution: three
minutes or more of delay, a battery below 20 % at arrival, the "car is not parked" notice.</td></tr>
<tr><td><span class="sw" style="background:#2fb968"></span><code>#2fb968</code></td><td>Answer or place a
call.</td></tr>
<tr><td><span class="sw" style="background:#ffffff"></span>white and red</td><td>The posted limit is a road
sign and looks like one in every ambience, by day and by night.</td></tr>
<tr><td><span class="sw" style="background:#1fb4e0"></span><code>#1fb4e0</code></td><td>The route line,
only when live traffic is on <i>and</i> the ambience colour lies between red and yellow, where it would
read as a traffic colour.</td></tr>
</table>""")
    add(p.grid(["wide-night-speeding", "wide-night-call-incoming", "wide-night-games"], "g3"))

    # ------------------------------------------------------------------ size
    add("""<h2 id="size">Size</h2>
<p>Silica's sizes (<code>Theme.itemSizeSmall</code>, <code>Theme.fontSizeMedium</code>, the icons) are the
phone's. Everything except the map lives in one container laid out in those units and scaled as a whole
to the car's screen; the map stays in the car's own pixels.</p>
<ul>
<li><b>From the car's density.</b> A head unit reports a density (dpi) with each video mode. One Theme
pixel (at pixel ratio 1) becomes 0.75 dp, where a dp is 1/160 inch at the reported density. Text and
touch targets then have the same physical size in every car, a little larger than on the phone.</li>
<li><b>Bounds.</b> The short edge of the screen is never fewer than 560 Theme pixels (the layout needs
that) and, whatever density is claimed, never more than 1300.</li>
<li><b>Without a density</b> (MirrorLink) the short edge counts as 640 Theme pixels, growing at half the
rate past 720 car pixels.</li>
<li><b>The driver's own size.</b> <i>Size</i> in Settings scales all of it between 80 and 130 %.</li>
</ul>
<table>
<tr><th>Silica size</th><th>Used for</th></tr>
<tr><td><code>itemSizeExtraSmall</code></td><td>Round map buttons, one-line notes, lane row</td></tr>
<tr><td><code>itemSizeSmall</code></td><td>Rail cells, icon buttons, header, search rows, the call bar's buttons</td></tr>
<tr><td><code>itemSizeMedium</code></td><td>Rail thickness, two-line list rows, speed chip (90 %), the call bar,
the trip card's buttons (wide)</td></tr>
<tr><td><code>itemSizeLarge</code></td><td>Turn card, call buttons, the slim now-playing bar</td></tr>
<tr><td><code>fontSizeExtraLarge</code></td><td>The two values read at a glance: distance to the turn, time left</td></tr>
<tr><td><code>fontSizeLarge</code></td><td>Speed, track title, search text, keyboard letters</td></tr>
<tr><td><code>fontSizeMedium</code></td><td>Street name, list titles, clock</td></tr>
<tr><td><code>fontSizeSmall</code> / <code>ExtraSmall</code></td><td>Trip details / list details, units</td></tr>
<tr><td><code>paddingMedium</code></td><td>Glass card radius; <code>paddingLarge</code> for the speed chip</td></tr>
</table>""")

    # ----------------------------------------------------------------- parts
    add("""<h2 id="parts">Parts</h2>
<p>What comes straight from Silica, and the few pieces the car screen adds.</p>
<table>
<tr><th style="width:30%">Silica</th><th>Where</th></tr>
<tr><td><code>PageHeader</code>, <code>SectionHeader</code></td><td>Every pane; Settings sections</td></tr>
<tr><td><code>ListItem</code>, <code>BackgroundItem</code>, <code>SilicaListView</code>,
<code>SilicaFlickable</code>, <code>VerticalScrollDecorator</code></td><td>Calls, contacts, places, results,
queue, apps, rail cells, tabs</td></tr>
<tr><td><code>TextSwitch</code></td><td>Settings choices (one lit in each group) and lights on / off</td></tr>
<tr><td><code>Slider</code></td><td>Size, speed tolerance, light colour and brightness, seek</td></tr>
<tr><td><code>Keypad</code></td><td>Dialling, and tones during a call</td></tr>
<tr><td><code>Button</code>, <code>IconButton</code>, <code>Icon</code></td><td>Cancel, Close, route buttons,
skip; the icons are theme icons (<code>image://theme/icon-m-…</code>), but for the petrol pump, which the theme
lacks</td></tr>
<tr><td><code>ColorPicker</code>, <code>InfoLabel</code>, <code>GlassItem</code>, <code>Label</code></td>
<td>Light presets, empty states, the playing track's dot, all text</td></tr>
</table>
<table>
<tr><th style="width:30%">Added (app/carqml)</th><th>Why Silica has none</th></tr>
<tr><td><code>CarRail</code></td><td>A rail that is always there; Sailfish navigates by page stack</td></tr>
<tr><td>Glass cards, <code>CarRoundButton</code></td><td>Controls floating over a moving map</td></tr>
<tr><td><code>CarKeyboard</code></td><td>The phone's keyboard cannot be projected; drawn like it: bare
letters, the pressed key lit</td></tr>
<tr><td><code>CarTabs</code></td><td>Tabs in a header without a page stack behind them</td></tr>
<tr><td><code>CarPane</code>, <code>PaneLoader</code></td><td>A page without <code>Page</code>: background,
header, and building a pane only when first opened</td></tr>
<tr><td><code>CarSwitch</code>, <code>CarSlider</code></td><td>Silica's own, with a fix for how their glass
draws in an offscreen frame</td></tr>
<tr><td>Turn arrows, lanes, roundabout, compass</td><td>Drawn on a canvas in the palette's colours</td></tr>
</table>""")

    # --------------------------------------------------------------- screens
    add("""<h2 id="screens">Screens</h2><p>Every state at 1920 × 720, night.</p>
<h3>Driving</h3>""")
    add(p.grid(["wide-night-" + s for s in ("drive", "nav", "roundabout", "speeding", "map", "split", "nomedia", "queue")], "g2"))
    add("<h3>The map under a finger, and routes before they are driven</h3>")
    add(p.grid(["wide-night-" + s for s in ("panned", "overview", "pin", "preview")], "g2"))
    add("""<h3 id="bare">Only the map and the drive</h3><p>A tap on the full map puts its buttons away. The
turn and the trip move to the edge where the column was, and the trip card is its two lines alone. Another tap
brings the buttons back. If the map is dragged meanwhile, the way back to the car shows at the far side, above
the speed. The buttons are always there beside now playing and in a route preview.</p>""")
    add(p.grid(["small-night-nav", "small-night-nav-bare", "small-night-panned-bare", "wide-night-nav-bare"], "g2",
               {"small-night-nav": "800 × 480: the buttons on show", "small-night-nav-bare": "After a tap on the map",
                "small-night-panned-bare": "The map dragged: the way back to the car, above the speed",
                "wide-night-nav-bare": "The same at 1920 × 720"}))
    add(p.grid(["tall-night-nav", "tall-night-nav-bare"], "g4",
               {"tall-night-nav": "720 × 1280: the buttons on show",
                "tall-night-nav-bare": "After a tap: the trip fits beside the speed, the car sits lower"}))
    add("""<h3>Stations on the way</h3><p>The car says what it runs on. An electric one gets chargers; any other
gets petrol stations, and so does a car that does not say. <i>Where to?</i> lists both for a plug-in hybrid
and for a car that does not say.</p>""")
    add(p.grid(["wide-night-" + s for s in ("nav-petrol", "stations-petrol", "stop-petrol")], "g2"))
    add("""<h3>Without the music player</h3><p>A switch in Settings, off by default. While it is on the player
shows only when asked for.</p>""")
    add(p.grid(["wide-night-nav-noplayer", "wide-night-media-noplayer", "wide-night-settings-player",
                "ford-night-nav-noplayer"], "g2",
               {"ford-night-nav-noplayer": "The same on an upright panel, 1042 × 1080"}))
    add("""<h3>Whose GPS</h3><p>Many cars share their own position. By itself the map takes the car's while it
agrees with the phone's, else the phone's; Settings can fix it to either, and says which one is in use.</p>""")
    add(p.grid(["wide-night-settings-gps", "small-night-settings-gps"], "g2",
               {"wide-night-settings-gps": "GPS position in Settings, 1920 × 720",
                "small-night-settings-gps": "The same at 800 × 480"}))
    add("""<h3>Live traffic</h3><p>With a TomTom key the map colours the roads by how traffic moves.
<i>Only slow traffic</i> in Settings leaves the roads that flow plain and colours just the slow ones, amber
to red (closed roads stay grey): no colour means nothing to worry about.</p>""")
    add(p.grid(["wide-night-traffic", "wide-night-traffic-slow", "wide-day-traffic", "wide-day-traffic-slow",
                "wide-night-settings-traffic"], "g2",
               {"wide-day-traffic": "Every road coloured, day", "wide-day-traffic-slow": "Only slow traffic, day"}))
    add("<h3>Destination search</h3>")
    add("""<p>On this wide, low screen the keyboard sits beside the list. Where it sits under the list
(the second row: 1280 × 720), the Search key or moving the list puts it away.</p>""")
    add(p.grid(["wide-night-search", "wide-night-search-typing"], "g2"))
    add(p.grid(["hd-night-search-typing", "hd-night-search-results"], "g2"))
    add("<h3>Phone</h3>")
    add(p.grid(["wide-night-" + s for s in ("call-banner", "call-bar", "phone", "phone-contacts",
                                              "phone-contacts-search", "phone-keypad",
                                              "call-incoming", "call-active", "call-keypad")], "g2"))
    add("<h3>Settings, Apps, Entertainment</h3>")
    add(p.grid(["wide-night-settings", "wide-night-apps", "wide-night-games"], "g2"))

    # ------------------------------------------------------------------- day
    add("""<h2 id="day">Day</h2><p>The light colour scheme. Silica gives a darker highlight colour for it;
glass cards get an edge.</p>""")
    add(p.grid(["wide-day-" + s for s in ("drive", "nav", "speeding", "search-typing", "phone", "call-banner",
                                            "settings", "apps")], "g2"))

    # ----------------------------------------------------------------- sizes
    add("""<h2 id="sizes">Screen sizes</h2><p>The layout turns on one question, wider or taller, and on
how many Theme pixels there are.</p>""")
    for key, title, text in SIZES:
        add("<h3>%s</h3><p>%s</p>" % (html.escape(title), html.escape(text)))
        upright = key in ("ford", "fordlow", "tall")
        states = ("drive", "nav", "call-banner", "settings") if key != "fordlow" else ("drive", "settings")
        add(p.grid(["%s-night-%s" % (key, s) for s in states], "g4" if upright else "g2"))

    # ------------------------------------------------------------------- rhd
    add("""<h2 id="rhd">Right-hand drive</h2><p>One setting mirrors the layout: the rail and the map
controls go to the driver's side, now playing and the speed to the other.</p>""")
    add(p.grid(["wide-rhd-drive", "wide-rhd-nav"], "g2"))
    add(p.grid(["ford-rhd-drive", "ford-rhd-nav", "ford-rhd-settings"], "g4"))

    # --------------------------------------------------------------- menu bar
    add("""<h2 id="menubar">Menu bar position</h2><p>By itself the rail docks at the driver's edge, or
along the bottom on a screen taller than wide. Settings can put it on any of the four edges instead,
apart from the driving side: some cars keep their own controls along one edge of the screen, and some
screens stand upright. The map buttons stay on the driver's side wherever the rail is; along the top or
the bottom the rail's own order starts from the driver's side too.</p>
<p>Everything else is laid out in the area the rail leaves. Where that area is clearly wider than tall
(more than 1.1 times), now playing is a column at its far side; otherwise it is a strip along its
bottom. So a rail along the top of a wide screen keeps the column, and a rail at the side of an upright
screen keeps the strip.</p>""")
    add(p.grid(["wide-night-settings-menubar", "ford-night-settings-menubar"], "g2",
               {"wide-night-settings-menubar": "Menu bar in Settings, 1920 × 720",
                "ford-night-settings-menubar": "The same on an upright panel, 1042 × 1080"}))
    add("<h3>1920 × 720: top, bottom, right</h3>")
    add(p.grid(["wide-top-drive", "wide-top-nav", "wide-bottom-drive", "wide-bottom-call-bar",
                "wide-right-drive", "wide-right-nav"], "g2",
               {"wide-top-drive": "Along the top", "wide-top-nav": "Along the top, full map",
                "wide-bottom-drive": "Along the bottom", "wide-bottom-call-bar": "Along the bottom, in a call",
                "wide-right-drive": "On the right with left-hand drive",
                "wide-right-nav": "On the right, full map: the map buttons stay on the left"}))
    add("<h3>1042 × 1080 upright panel: left, right, top</h3>")
    add(p.grid(["ford-left-drive", "ford-right-drive", "ford-top-drive", "ford-top-call-bar"], "g4",
               {"ford-left-drive": "On the left", "ford-right-drive": "On the right",
                "ford-top-drive": "Along the top", "ford-top-call-bar": "Along the top, in a call"}))
    add("<h3>800 × 480: top</h3><p>The least room: a call's bar under the menu bar leaves a low map, "
        "and the lane row gives way to the notes.</p>")
    add(p.grid(["small-top-drive", "small-top-nav", "small-top-call-bar", "small-top-settings"], "g2",
               {"small-top-drive": "Along the top", "small-top-nav": "Along the top, full map",
                "small-top-call-bar": "Along the top, in a call", "small-top-settings": "Along the top, Settings"}))
    add("<h3>720 × 1280 upright screen: left, top</h3>")
    add(p.grid(["tall-left-drive", "tall-left-nav", "tall-top-drive", "tall-top-call-bar"], "g4",
               {"tall-left-drive": "On the left", "tall-left-nav": "On the left, full map",
                "tall-top-drive": "Along the top", "tall-top-call-bar": "Along the top, in a call"}))

    # ----------------------------------------------------------------- rules
    add("""<h2 id="rules">Rules for new screens</h2>
<ol>
<li><b>Start from <code>CarPane</code></b> for anything that covers the map, and give it a title. Open it
through <code>PaneLoader</code>.</li>
<li><b>Sizes are <code>Theme.*</code> only.</b> No pixel numbers and no fractions of the screen; the scale
does the rest. A touch target is at least <code>Theme.itemSizeExtraSmall</code>.</li>
<li><b>Colours come from the palette</b>, through the scene's root (<code>car.hl</code>, <code>car.glass</code>,
<code>car.pal</code>) or a Silica item's own <code>palette</code>. The only literals are the fixed meanings
above (<code>car.danger</code>, <code>car.caution</code>, <code>car.go</code>).</li>
<li><b>Highlight is for one thing per card</b>: the value to read or the thing that is on. Details are
secondary. If everything is highlighted, nothing is.</li>
<li><b>Use Silica's component when it has one</b>, and <code>CarSwitch</code> / <code>CarSlider</code> in
place of <code>TextSwitch</code> / <code>Slider</code>. Avoid what needs an application window
(<code>ComboBox</code>, <code>ViewPlaceholder</code>, dialogs, pulley menus).</li>
<li><b>Icons are theme icons</b>, shown through <code>Icon</code> so they take the palette. What the theme
lacks is drawn on a canvas in palette colours, in car pixels, or is a white PNG shown through <code>Icon</code>
(<code>icon-m-fuel.png</code>).</li>
<li><b>Text that can be long fades</b> (<code>truncationMode: TruncationMode.Fade</code>); nothing wraps into
a neighbour.</li>
<li><b>Over the map: glass, rounded, clear of the corners' occupants.</b> Docked things are flush with the
edge and have a hairline where they meet the map.</li>
<li><b>Mirror it.</b> Anything placed by side must follow <code>car.rhd</code>.</li>
<li><b>Do not assume where the rail is.</b> It may be on any edge: lay a part out in the area beside it
(<code>car.cx</code>, <code>car.cy</code>, <code>car.cw</code>, <code>car.ch</code>) and ask
<code>car.wideBox</code>, not the screen's orientation, whether that area is wide.</li>
<li><b>A pane's size can change while it is open</b> (the call bar takes its top). Lay its content out from
the pane's width and height; an item pinned by an anchor and a position at once keeps the size it was
built with.</li>
<li><b>Add it to the stills.</b> A state in <code>CarShots.qml</code>, and a tap in its tap test if it can
be touched.</li>
</ol>""")

    # ---------------------------------------------------------------- stills
    add("""<h2 id="stills">Making the stills</h2>
<p><code>app/tools/shots/carshots.sh</code> copies the car QML and a test scene to the emulator (or a
phone), runs the installed build in preview mode once per screen size and look, walks through the states
and fetches a PNG of each. The same scene can tap through the UI the way the car's touch screen does and
reports what reacted. <code>app/tools/shots/designpage.py</code> turns a folder of stills into this page.</p>""")

    add('<footer>%d stills%s. Maps and traffic © TomTom; routes, places and stations © OpenStreetMap contributors.</footer>'
        % (len(p.used), ("; page generated at commit %s (%s)" % (rev, date)) if rev else ""))

    doc = ('<!DOCTYPE html>\n<html lang="en"><head><meta charset="utf-8">'
           '<meta name="viewport" content="width=device-width, initial-scale=1">'
           '<title>Carfish car screen: design reference</title><style>%s</style></head>'
           '<body><main>\n%s\n</main></body></html>\n' % (CSS, "\n".join(b)))
    with open(os.path.join(out, "index.html"), "w") as f:
        f.write(doc)
    size = sum(os.path.getsize(os.path.join(out, "img", f)) for f in os.listdir(os.path.join(out, "img")))
    print("%s: index.html + %d images, %.1f MB" % (out, len(p.used), size / 1e6))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    source = None if sys.argv[1] == "--from-images" else sys.argv[1]
    build(source, sys.argv[2] if len(sys.argv) > 2 else os.path.join(REPO, "docs", "car-ui"))
