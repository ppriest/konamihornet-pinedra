#!/bin/bash
# For MiSTer's Scripts menu: puts the games into the menu, under Other, and starts the launcher now and at every boot.
# hornet_setup.sh --off undoes it; the games' folder stays. After the Pinedra SDK's standalone/setup.sh.
FAT=${HORNET_FAT:-/media/fat}   # another folder for tests
PORT=games/hornet-pinedra
CORE=$PORT/core/PinedraHornet
MENU=$FAT/_Other
STARTUP=$FAT/linux/user-startup.sh
TAG="[$PORT]"
NAME=${CORE##*/}
COPY=$MENU/cores/$NAME.rbf      # an .mra, the only entry with button names, finds its core by name, and only here
D=$FAT/$PORT
ours() { grep -qsF -e "$CORE" -e "<rbf>$NAME</rbf>" "$1"; }
entries() { sed 's/\r$//' "$D/launcher.txt" | grep -v '^#' | grep '|'; }
has_line() { grep -qF "$TAG" "$STARTUP" 2> /dev/null; }
if [ "${1:-}" = --off ]; then
    "$D/launcher.sh" --stop
    has_line && grep -vF "$TAG" "$STARTUP" > "$STARTUP.new" && mv "$STARTUP.new" "$STARTUP"
    entries | while IFS='|' read -r n _; do for f in "$MENU/$n.mra" "$MENU/$n.mgl"; do ours "$f" && rm -f "$f"; done; done
    rm -f "$COPY"; rmdir "$MENU/cores" 2> /dev/null
    echo "Done: the games are out of the menu, and the launcher no longer starts."
    exit 0
fi
[ -f "$FAT/$CORE.rbf" ] && [ -f "$D/gradius4" ] || { echo "No games in $D"; exit 1; }
chmod +x "$D/gradius4" "$D"/*.sh
mkdir -p "$MENU/cores" "$(dirname "$STARTUP")"
cmp -s "$FAT/$CORE.rbf" "$COPY" || { cp "$FAT/$CORE.rbf" "$COPY.new" && mv "$COPY.new" "$COPY"; } || { echo "The core could not be copied to $COPY"; exit 1; }
STD=(A B X Y L R Select Start)
while IFS='|' read -r n g names; do
    [ -f "$D/roms/$g/prgrom.bin" ] || { echo "$n: no ROM images in $D/roms/$g, left out"; continue; }
    if [ -f "$MENU/$n.mra" ] && ! ours "$MENU/$n.mra"; then echo "$n: another $n.mra is there, left alone"; continue; fi
    # default: the standard buttons of the names in use alone
    IFS=, read -r -a a <<< "$names"; std=
    for i in "${!a[@]}"; do [ "${a[i]}" = - ] || std+=${std:+,}${STD[i]}; done
    printf '<misterromdescription>\n  <name>%s</name>\n  <setname>%s</setname>\n  <rbf>%s</rbf>\n  <buttons names="%s" default="%s"/>\n</misterromdescription>\n' "$n" "$n" "$NAME" "$names" "$std" > "$MENU/$n.mra"
    ours "$MENU/$n.mgl" && rm -f "$MENU/$n.mgl"
    echo "$n"
done < <(entries)
if ! has_line; then
    [ -f "$STARTUP" ] || printf '#!/bin/sh\n' > "$STARTUP"
    [ -z "$(tail -c 1 "$STARTUP")" ] || echo >> "$STARTUP"
    printf '[ -x "%s" ] && "%s" # %s\n' "$D/launcher.sh" "$D/launcher.sh" "$TAG" >> "$STARTUP"
fi
"$D/launcher.sh"
echo "Done: the games are in MiSTer's menu, under Other."
