#!/usr/bin/env bash
# Types addresses into the game's JOIN BY ADDRESS screen and reports whether
# the player ended up in a host's match. One host is started per address.
#
#   NNB_GRP=/path/to/DUKE3D.GRP tests/menus/join_forms.sh "<typed text>=<host's port>" ...
#
# The forms the screen takes, with a host on the standard port 23513 or on 27444:
#   tests/menus/join_forms.sh "127.0.0.1=23513" "127.0.0.1:27444=27444" "[::1]:27444=27444" "[::1]=23513" \
#       "::1=23513" "localhost=23513" "localhost:27444=27444"
# and some it must refuse or fail on, each with a message:
#   tests/menus/join_forms.sh "nosuch.invalid=27444" "1.2.3.4:99999=27444" ":1337=27444"
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
GRP="${NNB_GRP:?set NNB_GRP to a DUKE3D.GRP}"
export WORK="${WORK:-${TMPDIR:-/tmp}/nnb-menus}"
mkdir -p "$WORK"
plain() { sed 's/\x1b\[[0-9;]*m//g' "$1"; }
for spec in "$@"; do
    typed="${spec%%=*}"; port="${spec##*=}"
    H="$WORK/joinhost-$(date +%H%M%S)"; mkdir -p "$H/home"; ln -sf "$GRP" "$H/DUKE3D.GRP"
    ( cd "$H" && HOME="$H/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_AUDIODRIVER=dummy timeout 36 "$B" -usecwd -gamegrp "$H/DUKE3D.GRP" -name SERVER -dedicated -startnow -v1 -l1 -net "/p$port" /n0:4 < /dev/null > "$H/out.txt" 2>&1 ) &
    sleep 1
    # MULTIPLAYER, JOIN GAME, "Enter address manually...", the address, Enter.
    T=$("$HERE/run.sh" join 32 "s8 key:Down s0.3 key:Enter s0.8 key:Down s0.3 key:Enter s1 key:Enter s0.8 type:$typed s0.4 key:Enter s1.2 key:F12 s15")
    wait
    joined=$(plain "$T/out.txt" | grep -a -c "Joined E1L1")
    seen=$(plain "$H/out.txt" | grep -a -c "joined the game in progress")
    printf '%-24s host port %-6s  joined: %s  host saw the player: %s  | %s\n' "$typed" "$port" \
        "$([ "$joined" -ge 1 ] && echo yes || echo NO)" "$([ "$seen" -ge 1 ] && echo yes || echo NO)" \
        "$(plain "$T/out.txt" | grep -a -o 'Joining [^ ]*\|Could not find [^;]*\|Returning to the menu.*' | head -3 | tr '\n' ';' | cut -c1-150) ($T)"
done
