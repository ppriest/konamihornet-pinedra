#!/bin/bash
# Starts a game when MiSTer loads the Hornet core under one of launcher.txt's names. After the Pinedra SDK's standalone/launcher.sh,
# which takes the SDK's own core only.
#     launcher.sh          starts it in the background (one instance; log /tmp/hornet-launcher.log)
#     launcher.sh --stop   stops it; a game that runs goes on
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=${HORNET_TMP:-/tmp}         # another folder and command file for tests
CMD=${HORNET_CMD:-/dev/MiSTer_cmd}
LOCK=$TMP/hornet-launcher.lock
case "${1:-}" in
--stop)
    p=$(cat "$LOCK" 2> /dev/null)
    [ -n "$p" ] && grep -qs launcher.sh "/proc/$p/cmdline" && kill "$p" && echo "stopped $p"
    exit 0 ;;
--detached) ;;
*)  setsid "$HERE/launcher.sh" --detached >> "$TMP/hornet-launcher.log" 2>&1 < /dev/null &
    exit 0 ;;
esac
exec 9>> "$LOCK"
flock -n 9 || { echo "$(date +%T) another launcher runs"; exit 0; }
echo $$ > "$LOCK"

log() { echo "$(date +%T) $*"; }
corename() { cat "$TMP/CORENAME" 2> /dev/null; }
lookup() {
    local n g _
    while IFS='|' read -r n g _; do
        [ "$n" = "$1" ] && [ -n "$g" ] && { echo "${g%$'\r'}"; return 0; }
    done < "$HERE/launcher.txt"
    return 1
}
# The game's lines into the core's menu, and the player's choices into the game's environment. An older core has its own menu
osd_lines() {
    local out v rest=rest.txt has border=/dev/null
    has=$(devmem 0x31008014 32 2> /dev/null || echo 0)
    [ $((has & 8)) = 0 ] || rest=rest_framework.txt      # the core has Pinedra's Video page
    [ $((has & 32)) = 0 ] || [ ! -f "$HERE/osd/$1.border.txt" ] || border=$HERE/osd/$1.border.txt      # it draws the white border
    out=$(python3 "$HERE/pinedra_osd.py" put "$HERE/osd/$1.txt" --rest <(cat "$border" "$HERE/osd/$rest")) || { log "$1: no lines in the OSD"; return 0; }
    while read -r v; do case "$v" in PND_OSD_[A-Z0-9_]*=*) export "$v" ;; esac; done <<< "$out"
}
game_pid= game_t=0
run() {
    (
        exec 9>&-
        log "$1: starting $2"
        osd_lines "$2"
        "$HERE/run.sh" "$2" > "$TMP/hornet-$2.log" 2>&1 < /dev/null
        s=$?
        log "$1: ended with $s"
        [ $s -eq 75 ] && exit 0                     # its core went away
        [ "$(corename)" = "$1" ] || exit 0
        [ $s -eq 0 ] || log "$1: failed, see $TMP/hornet-$2.log"
        CMD=$CMD timeout 5 sh -c 'echo "load_core /media/fat/menu.rbf" > "$CMD"' || log "MiSTer does not answer"
    ) &
    game_pid=$! game_t=$SECONDS
    disown "$game_pid"
}
handle() {
    local name game
    name=$(corename)
    game=$(lookup "$name") || return 0
    [ "$(cat "$TMP/RBFNAME" 2> /dev/null)" = KonamiHornet ] || { log "$name: not on the Hornet core"; return 0; }
    # MiSTer writes the name twice a load, about 4 s apart
    [ -n "$game_pid" ] && [ -d "/proc/$game_pid" ] && [ $((SECONDS - game_t)) -lt 8 ] && return 0
    run "$name" "$game"
}
log "launcher $$ watches for the games in $HERE"
exec 3< <(exec inotifywait -m -q -e close_write -e moved_to --format '%f' "$TMP" 2> /dev/null 9>&-)
watch_pid=$!
trap 'kill $watch_pid 2> /dev/null; exit 0' TERM INT
while read -r f <&3; do
    [ "$f" = CORENAME ] && handle
done
