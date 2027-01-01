#!/bin/sh
# Stills of the car screen from a real build, without a car.
#
# Copies the working tree's car QML and the CarShots test scene to a device
# that has Carfish installed (the Sailfish emulator by default), runs
# "carfish --headless --preview" there once per screen size and look, and
# fetches one PNG per state into OUT.
#
#   carshots.sh                       all sizes, day and night
#   SIZES="wide" LOOKS="night" carshots.sh drive,phone
#
# Environment:
#   SSH_HOST  user@host of the device      (default defaultuser@127.0.0.1)
#   SSH_PORT  its ssh port                 (default 2223, the emulator)
#   SSH_KEY   private key                  (default the SDK's emulator key)
#   OUT       where the stills go          (default ./carfish-shots)
#   SIZES     names from the table below   (default: all)
#   LOOKS     night day rhd, or an edge for the menu bar
#             (night): left right top bottom   (default: night day)
#   UI_SCALE  the car Settings' size, percent  (default 100)
#   TRAFFIC   a folder of saved TomTom flow tiles around the sample position,
#             flow-<style>-<z>-<x>-<y>.png with <style> relative and
#             reduced-sensitivity: adds the states traffic, traffic-slow and
#             settings-traffic (left out without it; no key is needed here).
#             <z> is 15, or 14 with tileSize=512 on a map in double resolution
#             (TomTom's)
#
# The map is the one set in the device's Carfish settings. The design page's
# stills use TomTom's: tileProvider=tomtom and trafficKey=<key> in carfish.conf
# there, with an empty routingUrl= to keep the sample routes on the public
# server. Take the key out again afterwards.
#
# The stills show a fixed sample position in Helsinki and made-up contacts:
# the scene switches the map to drive.nmea before it routes anywhere.
# It writes sample saved places (Home, Work, recent destinations) and a speed
# tolerance into the device's Carfish settings, replacing what is there. Fine on the emulator;
# for a phone in use set ALLOW_DEVICE=1 to say you accept that.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
CARQML=$HERE/../../carqml
SSH_HOST=${SSH_HOST:-defaultuser@127.0.0.1}
SSH_PORT=${SSH_PORT:-2223}
SSH_KEY=${SSH_KEY:-$HOME/SailfishOS/vmshare/ssh/private_keys/sdk}
OUT=${OUT:-$PWD/carfish-shots}
SIZES=${SIZES:-wide hd small ford fordlow tall fullhd}
LOOKS=${LOOKS:-night day}
ALL=drive,nav,nav-bare,roundabout,speeding,panned,panned-bare,overview,stop-asking,stop-failed,continue-failed,preview,pin,map,map-bare,split,nomedia,search,search-typing,search-results,queue,phone,phone-contacts,phone-contacts-search,phone-keypad,call-banner,call-bar,call-incoming,call-active,call-keypad,settings,settings-menubar,settings-gps,apps,games
[ -n "$TRAFFIC" ] && ALL=$ALL,traffic,traffic-slow,settings-traffic
PLAN=${1:-$ALL}

# WxH, or WxH@DPI with the density a head unit reported for that mode (the UI
# is sized from it; without one it goes by the pixels alone).
size_of() {
    case $1 in
        wide)    echo 1920x720 ;;        # wide dashboard strip
        hd)      echo 1280x720@240 ;;    # the common 16:9 head unit
        small)   echo 800x480@160 ;;     # small 7" units
        ford)    echo 1042x1080@185 ;;   # a large upright panel's visible area, 1080p mode
        fordlow) echo 695x720@123 ;;     # the same panel in its 720p mode: same layout
        tall)    echo 720x1280 ;;        # upright screen
        fullhd)  echo 1920x1080 ;;
        *x*)     echo "$1" ;;
        *)       echo "unknown size $1" >&2; exit 1 ;;
    esac
}

case "$SSH_HOST:$SSH_PORT" in
    *@127.0.0.1:2223|*@localhost:2223) ;;
    *) if [ "$ALLOW_DEVICE" != 1 ]; then
           echo "$SSH_HOST:$SSH_PORT is not the emulator: this would replace the saved places there." >&2
           echo "Set ALLOW_DEVICE=1 to go ahead." >&2
           exit 1
       fi ;;
esac

OPTS="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10 -i $SSH_KEY"
dev() { ssh $OPTS -p "$SSH_PORT" "$SSH_HOST" "$@"; }

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
cp "$CARQML"/*.qml "$CARQML"/*.png "$HERE/CarShots.qml" "$HERE/drive.nmea" "$HERE/cover.png" "$STAGE/"
[ -n "$TRAFFIC" ] && cp "$TRAFFIC"/flow-*.png "$STAGE/"
mkdir -p "$OUT"
COUNT=$(echo "$PLAN" | tr ',' '\n' | wc -l)
# How long one run may take: each state its seconds, the tap test its own
# (it waits out the 20 s a small screen takes to go back to the map).
BUDGET=$((COUNT * 14 + 40))
case ",$PLAN," in *,taps,*) BUDGET=$((BUDGET + 80)) ;; esac

for name in $SIZES; do
    mode=$(size_of "$name")
    size=${mode%@*}
    dpi=
    case $mode in *@*) dpi="--preview-dpi ${mode#*@}" ;; esac
    for look in $LOOKS; do
        night=true; rhd=false; rail=auto
        [ "$look" = day ] && night=false
        [ "$look" = rhd ] && rhd=true
        case $look in left|right|top|bottom) rail=$look ;; esac
        tag=$name-$look
        echo "{ \"tag\": \"$tag\", \"night\": $night, \"rhd\": $rhd, \"rail\": \"$rail\", \"uiScale\": ${UI_SCALE:-100}, \"settle\": 2600, \"plan\": [\"$(echo "$PLAN" | sed 's/,/","/g')\"] }" > "$STAGE/shots.json"
        dev 'rm -rf ~/carfish-uishots; mkdir -p ~/carfish-uishots ~/carfish-shots; rm -f ~/carfish-shots/'"$tag"'-*.png'
        scp -q $OPTS -P "$SSH_PORT" "$STAGE"/* "$SSH_HOST":carfish-uishots/
        dev "export XDG_RUNTIME_DIR=/run/user/100000 WAYLAND_DISPLAY=/run/display/wayland-0 QT_QPA_PLATFORM=wayland DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/100000/dbus/user_bus_socket
             : > ~/carfish.log
             /usr/bin/carfish --headless --preview --preview-size $size $dpi --car-qml ~/carfish-uishots/CarShots.qml >/dev/null 2>&1 &
             pid=\$!
             i=0
             while [ \$i -lt $BUDGET ]; do
                 sleep 1; i=\$((i + 1))
                 grep -q 'shots: DONE\|shots: FAILED\|preview failed' ~/carfish.log && break
             done
             sleep 1; kill \$pid
             grep 'shots: FAILED\|preview failed\|shots: unknown\|shots: tap FAIL\|shots: taps:' ~/carfish.log || true"
        scp -q $OPTS -P "$SSH_PORT" "$SSH_HOST:carfish-shots/$tag-*.png" "$OUT/" || echo "no stills for $tag"
        echo "$tag ($mode): $(ls "$OUT" | grep -c "^$tag-") stills"
    done
done
echo "stills in $OUT"
