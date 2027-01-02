#!/bin/sh
# lifecycle/tvwebctl gives power back to the USB sockets the server turned off when
# it is stopped, without the daemon, and writes to no other GPIO. On files of its
# own, so it runs on any computer.
#
# Usage: tvwebctl_usb_test.sh [path to tvwebctl]

HERE=$(cd "$(dirname "$0")" && pwd)
CTL=${1:-$HERE/../lifecycle/tvwebctl}
DIR=$(mktemp -d)
trap 'rm -rf "$DIR"' EXIT
fail() { echo "FAIL: $1"; exit 1; }

# No daemon at all, as after one that was half removed.
export TVWEB_DAEMON="$DIR/nativetv-daemon" TVWEB_SERVICE="$DIR/no-service" TVWEB_LOG="$DIR/tvweb.log"
export TVWEB_PIDFILE="$DIR/tvweb.pid" TVWEB_WATCHPID="$DIR/tvwebwatch.pid" TVWEB_BEAT="$DIR/tvweb.beat"
export TVWEB_RESTARTS="$DIR/tvweb.restarts" TVWEB_CONFIG="$DIR/config.json" TVWEB_NATIVE_ENV="$DIR/native.env"
export TVWEB_PALM_APPS="$DIR/no-palm" TVWEB_USB_OFF="$DIR/usb-off" TVWEB_GPIO="$DIR/gpio"
values() { cat "$DIR/gpio/gpio97/value" "$DIR/gpio/gpio22/value" "$DIR/gpio/gpio44/value" "$DIR/gpio/gpio23/value" | tr -d '\n'; }
for pin in 97 22 44 23; do mkdir -p "$DIR/gpio/gpio$pin"; echo 0 > "$DIR/gpio/gpio$pin/value"; done

sh "$CTL" stop >/dev/null 2>&1
[ "$(values)" = 0000 ] || fail "a TV nobody set this on was written to: $(values)"

printf '97\n44\n23\n../../x\n' > "$TVWEB_USB_OFF"
sh "$CTL" stop >/dev/null 2>&1
[ "$(values)" = 1010 ] || fail "stop did not power the sockets turned off, and only those: $(values)"
[ ! -e "$TVWEB_USB_OFF" ] || fail "the note of them was kept"

printf '86\n' > "$TVWEB_USB_OFF"
sh "$CTL" stop >/dev/null 2>&1
[ -e "$TVWEB_USB_OFF" ] || fail "a switch that could not be moved was forgotten"
echo "  ok the USB sockets have power again after a stop"
