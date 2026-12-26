#!/usr/bin/env bash
# Shadow Warrior: joining a match that is already running, leaving it and
# coming back. Starts the native game several times on this computer with no
# display, feeds each copy scripted keys, and reads their logs.
#
#   NNB_SW_DATA=/folder/with/SW.GRP tests/sw/latejoin.sh [what]
#
#   what: join     (default) a host starts alone with --startnow; player ALPHA
#                  joins after 12 s; BRAVO joins later; ALPHA is killed and
#                  joins again. Everybody walks and fires.
#         fault    the same, and ALPHA changes its own random numbers some
#                  seconds after joining. The game's sync check has to notice:
#                  this run passes when "out of sync" IS reported.
#         levels   a deathmatch with a time limit of 90 s: one player joins on
#                  the first level, one a few seconds before it ends, one while
#                  the score is shown; the match goes on to the second level
#         stock    two players on a downloaded user map switch to a numbered
#                  map. Requires the full game for the user map.
#         churn    BRAVO joins and stays; ALPHA joins six times and is killed
#                  each time, after 0.4 to 5 seconds (so also in the middle of
#                  joining); then CHARLIE and DELTA join at the same moment
#         pair     the host starts with --latejoin: it waits for ALPHA, the two
#                  start together, and BRAVO joins the running match later
#         quit     ALPHA joins, quits from the game's menu (Esc, QUIT, Y), and
#                  joins again
#         classic  host and two players, all there from the start, no --startnow
#         single   one player, no network: starts a level, saves, loads
#
# Environment:
#   NNB_SW_DATA  the folder that holds SW.GRP (the shareware one will do)
#   NNB_BIN      the program (default: nnbuild in this source tree)
#   LJ_WORK      where runs go (default: a folder under $TMPDIR or /tmp)
#   LJ_PORT      the host's UDP port (default 30300); players use the ports after it
#   LJ_UPTIME    days: every copy runs as on a computer that has been on that
#                long (its clocks are moved on; 25 to 49 days make the game's
#                32-bit millisecond clock negative as a signed number)
#   LJ_LOSS      drop this percentage of the packets each way (through the relay)
#   LJ_JITTER    hold each packet up to this many milliseconds more, at random,
#                so that packets also arrive out of order (through the relay)
#   LJ_DELAY     hold every packet between a player and the host this many
#                milliseconds each way (default 0: no relay)
#   LJ_RULES     the -autonet rules (default 2,0,2,1,0,0,0,0,0,1: co-operative,
#                first level, monsters)
#   LJ_REJOIN    same (default): ALPHA comes back from the port it had;
#                other: from another port, as after a restart of its computer
#   LJ_OPTS      more options for every copy of the game (for example -allsync)
#   LJ_HOST_OPTS more options for the host, for example --headless
#   LJ_HOST_ENV  one NAME=value for the host's environment in "join"; for
#                example SDL_AUDIODRIVER=none gives a host with no sound among
#                players who have it
#
# Prints a summary and ends with PASS or FAIL (exit status 0 or 1). The folder
# of the run holds one folder per copy; out.txt in it is that copy's log.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
DATA="${NNB_SW_DATA:?set NNB_SW_DATA to the folder that holds SW.GRP}"
WORK="${LJ_WORK:-${TMPDIR:-/tmp}/nnb-sw-latejoin}"
what="${1:-join}"
P="${LJ_PORT:-30300}"
DELAY="${LJ_DELAY:-0}"
LOSS="${LJ_LOSS:-0}"
JITTER="${LJ_JITTER:-0}"
# loss or jitter needs the relay
[ "$DELAY" -gt 0 ] || { [ "$LOSS" = 0 ] && [ "$JITTER" = 0 ]; } || DELAY=1
RULES="${LJ_RULES:-2,0,2,1,0,0,0,0,0,1}"
[ -f "$DATA/SW.GRP" ] || { echo "no SW.GRP in $DATA"; exit 2; }
[ -x "$B" ] || { echo "no program at $B"; exit 2; }

mkdir -p "$WORK"
PRELOAD="$WORK/sdlkeys.so"
if [ -n "$LJ_UPTIME" ]; then
    [ "$WORK/clock_offset.so" -nt "$HERE/clock_offset.c" ] || gcc -shared -fPIC -O1 -o "$WORK/clock_offset.so" "$HERE/clock_offset.c" -ldl || exit 2
    PRELOAD="$PRELOAD $WORK/clock_offset.so"
    export NNB_CLOCK_OFFSET=$((LJ_UPTIME * 86400))
fi
[ "$WORK/sdlkeys.so" -nt "$ROOT/tests/menus/sdlkeys.c" ] || gcc -shared -fPIC -O1 -o "$WORK/sdlkeys.so" "$ROOT/tests/menus/sdlkeys.c" \
    $(sdl2-config --cflags 2>/dev/null || echo -I/usr/include/SDL2) -lSDL2 -lpthread || exit 2

T="$WORK/$what-$(date +%H%M%S)"
mkdir -p "$T"
pids=()
cleanup() { for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done; }
trap cleanup EXIT

wait_secs() { timeout "$1" tail -f /dev/null; }

# Walk, turn and fire for about <seconds>, after a pause of <first> seconds.
# Space opens doors and brings a dead player back.
# With a third argument Space is left out (it also ends the score screen
# between two levels, which the "levels" test wants to end by itself).
keys() { # first seconds [nospace]
    local out="s$1" t=0 space="hold:Space:0.4"
    [ -n "$3" ] && space="s0.4"
    while [ "$t" -lt "$2" ]; do
        out="$out hold:Up:2 hold:Mouse1:1 hold:Left:1 hold:Up:2 $space hold:Mouse1:1 hold:Right:1 s0.6"
        t=$((t + 9))
    done
    echo "$out s600"
}

# start <folder> <name> <seconds> <keys> <environment or -> <options...>
# One copy of the game, with no display and no sound. Sets $last to the
# process to wait for, and writes the game's own process number to <folder>/pid.
start() {
    local d="$T/$1" name="$2" secs="$3" k="$4" extra="$5"; shift 5
    [ "$extra" = "-" ] && extra=
    mkdir -p "$d/home"
    ln -sf "$DATA/SW.GRP" "$d/SW.GRP"
    ( cd "$d" && HOME="$d/home" exec env -u DISPLAY -u WAYLAND_DISPLAY SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
        NNB_SW_NETTRACE=120 $extra \
        timeout "$secs" env LD_PRELOAD="$PRELOAD" NNB_KEYS="$k" \
        "$B" --game sw -usecwd -nologo -nosetup -gamegrp "$d/SW.GRP" -name "$name" $LJ_OPTS "$@" \
        < /dev/null > "$d/out.txt" 2>&1 ) &
    last=$!
    pids+=("$last")
    ( for i in 1 2 3 4 5 6 7 8 9 10; do
          pgrep -P "$last" > "$d/pid" 2>/dev/null && [ -s "$d/pid" ] && break
          timeout 0.2 tail -f /dev/null
      done ) &
}

# The address a player gives for the host: the host itself, or a relay that
# holds its packets (one relay per player).
host_for() { # player's own port
    if [ "$DELAY" -gt 0 ]; then
        local rp=$(($1 + 50))
        if ! ss -uln 2>/dev/null | grep -q ":$rp "; then
            python3 -I "$HERE/udp_delay.py" "$rp" "$P" "$DELAY" 400 "$LOSS" "$JITTER" > "$T/relay-$rp.txt" 2>&1 &
            pids+=($!)
            wait_secs 0.5
        fi
        echo "127.0.0.1:$rp"
    else
        echo "127.0.0.1:$P"
    fi
}

plain() { sed 's/\x1b\[[0-9;]*m//g' "$1"; }
count() { plain "$2" | grep -a -c -i -E "$1"; }

fail=0
note() { echo "   $*"; }
bad()  { echo "   FAILED: $*"; fail=1; }

report() { # folder  title
    local f="$T/$1/out.txt"
    echo "== $2 ($1)"
    plain "$f" | grep -a -i -E 'can be joined|Match starts|Late join|joined the match|left the match|taking it out|out of sync|dropped|Test:|Loading level|Saved game|error' \
        | grep -a -v -E 'OpenGL|RTS file' | cut -c1-150 | awk '!seen[$0]++' | head -24
    local desync crash checks
    desync=$(count 'out of sync' "$f")
    crash=$(count 'SIGSEGV|SIGABRT|SIGBUS|SIGILL|Assertion|fatal error' "$f")
    checks=$(plain "$f" | grep -a 'net trace' | tail -1 | sed 's/.*checks //')
    note "out of sync lines: $desync   crash lines: $crash   sync checks compared: ${checks:-none}"
    [ "$crash" = 0 ] || bad "$1 crashed"
    eval "desync_$1=$desync"
}

# Every "net trace" line is a set of sums over the state of the game at one
# move. Two copies in the same match must print the same sums for the same
# move.
compare_traces() {
    local n=0 diff=0
    for d in "$@"; do
        plain "$T/$d/out.txt" | grep -a 'net trace: level' | sed 's/.*net trace: level \([0-9]*\) move /\1./; s/ checks .*//' > "$T/$d/trace.txt"
    done
    local all="$T/trace-all.txt"; : > "$all"
    for d in "$@"; do awk -v who="$d" '{ print $1, who, $0 }' "$T/$d/trace.txt" >> "$all"; done
    n=$(awk '{ c[$1]++ } END { k = 0; for (m in c) if (c[m] > 1) k++; print k }' "$all")
    diff=$(awk '{ m = $1; who = $2; $1 = $2 = ""; if (m in line && line[m] != $0) bad[m] = 1; line[m] = $0 }
                END { k = 0; for (m in bad) k++; print k }' "$all")
    note "moves at which two or more copies printed their sums: $n   moves at which the sums differ: $diff"
    [ "$n" -gt 0 ] || bad "no move to compare the copies at"
    [ "$diff" = 0 ] || { [ "$what" = fault ] || bad "the state of the game differs between copies (see $all)"; }
}

has() { # folder pattern what
    plain "$T/$1/out.txt" | grep -a -q -E "$2" || bad "$3"
}

case "$what" in
stock)
    mkdir -p "$T/host"
    python3 -I "$ROOT/tests/lagcomp/swroom.py" "$T/host/room.map" || exit 2
    RULES=0,0,0,1,0,0,0,3,0,1
    start host HOST 50 "s60" "NNB_TESTOSD=19:changelevel+2 NNB_STREAMLOG=1" $LJ_HOST_OPTS --startnow --latejoin -map room.map -autonet "$RULES" -net "/p$P" /n0:4
    wait_secs 8
    PA=$((P + 1))
    start alpha ALPHA 38 "s60" "NNB_STREAMLOG=1" -autonet "$RULES" -net "/p$PA" /n0 "$(host_for $PA)"
    wait_secs 34
    cleanup; wait 2>/dev/null
    echo "run: $T"
    report host "the host"; report alpha "the player"
    has alpha 'in the match as player' "the player never entered the user map"
    for who in host alpha; do
        has "$who" 'Loading level room\.map' "$who missed the user map"
        has "$who" 'Loading level \$dozer\.map' "$who did not switch to Zilla Construction"
        if plain "$T/$who/out.txt" | grep -aE '[1-9][0-9]* ticks (of players )?differed|out of sync' >/dev/null; then
            bad "$who diverged while changing maps"
        fi
    done
    plain "$T/alpha/out.txt" | awk '/Loading level \$dozer\.map/ { entered = 1 }
        entered && /State stream: [1-9][0-9]* states came and [1-9]/ { live = 1 }
        END { exit !live }' || bad "the stream did not resume on the new level"
    ;;

join|fault)
    fault=-
    [ "$what" = fault ] && fault="NNB_SW_DESYNC_AT=320"
    REJOIN="${LJ_REJOIN:-same}"
    PA=$((P + 1)); PB=$((P + 2)); PA2=$PA; [ "$REJOIN" = other ] && PA2=$((P + 3))

    # The host: alone at first, four places.
    start host HOST 100 "$(keys 5 90)" "${LJ_HOST_ENV:--}" $LJ_HOST_OPTS --startnow -autonet "$RULES" -net "/p$P" /n0:4
    wait_secs 12
    # ALPHA joins a match that has run for twelve seconds.
    start alpha ALPHA 80 "$(keys 5 70)" "$fault" -autonet "$RULES" -net "/p$PA" /n0 "$(host_for $PA)"
    wait_secs 28
    # BRAVO joins later still.
    start bravo BRAVO 60 "$(keys 5 50)" - -autonet "$RULES" -net "/p$PB" /n0 "$(host_for $PB)"
    wait_secs 14
    # ALPHA is killed, with no word to anybody ...
    kill -9 "$(cat "$T/alpha/pid")" 2>/dev/null
    wait_secs 4
    # ... and joins again. The match went on for the host and BRAVO meanwhile.
    start alpha2 ALPHA 34 "$(keys 5 30)" - -autonet "$RULES" -net "/p$PA2" /n0 "$(host_for $PA2)"
    wait_secs 30
    cleanup; wait 2>/dev/null

    echo "run: $T   rules: $RULES   delay: $DELAY ms each way, loss $LOSS %, jitter $JITTER ms   ALPHA came back from: $REJOIN port"
    report host "the host"; report alpha "ALPHA, first time"; report bravo "BRAVO"; report alpha2 "ALPHA, second time"
    echo "== together"
    compare_traces host alpha bravo alpha2
    has host 'ALPHA joined the match in progress' "ALPHA did not get into the match"
    has host 'BRAVO joined the match in progress' "BRAVO did not get into the match"
    has host 'ALPHA left the match' "the host did not take the killed ALPHA out of the match"
    [ "$(count 'ALPHA joined the match in progress' "$T/host/out.txt")" -ge 2 ] || bad "ALPHA did not get into the match a second time"
    has alpha 'in the match as player' "ALPHA did not enter"
    has bravo 'in the match as player' "BRAVO did not enter"
    has alpha2 'in the match as player' "ALPHA did not enter the second time"
    has bravo 'ALPHA joined the match in progress' "BRAVO did not see ALPHA come back"
    total=$((desync_host + desync_alpha + desync_bravo + desync_alpha2))
    if [ "$what" = fault ]; then
        has alpha 'Test: the random seed was changed' "the fault was not made"
        [ "$total" -gt 0 ] || bad "ALPHA's random numbers were changed and nobody reported a loss of sync"
        [ "$total" -gt 0 ] && note "the loss of sync that was made on purpose was reported ($total lines)"
    else
        [ "$total" = 0 ] || bad "$total out of sync lines"
    fi
    ;;

levels)
    # WangBang with monsters, 3 minutes; -short halves that.
    RULES="${LJ_RULES:-0,0,2,1,0,0,0,1,0,1}"
    PA=$((P + 1)); PB=$((P + 2)); PC=$((P + 3))
    # Nobody presses Space or Enter: the score screen has to end by itself.
    start host HOST 140 "$(keys 5 130 nospace)" - $LJ_HOST_OPTS -short --startnow -autonet "$RULES" -net "/p$P" /n0:4
    wait_secs 12
    start alpha ALPHA 125 "$(keys 5 120 nospace)" - -autonet "$RULES" -net "/p$PA" /n0 "$(host_for $PA)"
    wait_secs 72
    # BRAVO: a few seconds before the level ends.
    start bravo BRAVO 54 "$(keys 3 50 nospace)" - -autonet "$RULES" -net "/p$PB" /n0 "$(host_for $PB)"
    wait_secs 9
    # CHARLIE: while the level is over and the score is on the screen.
    start charlie CHARLIE 45 "$(keys 12 30 nospace)" - -autonet "$RULES" -net "/p$PC" /n0 "$(host_for $PC)"
    wait_secs 42
    cleanup; wait 2>/dev/null

    echo "run: $T   rules: $RULES (time limit halved by -short)   delay: $DELAY ms each way, loss $LOSS %, jitter $JITTER ms"
    report host "the host"; report alpha "ALPHA"; report bravo "BRAVO"; report charlie "CHARLIE"
    echo "== together"
    compare_traces host alpha bravo charlie
    has host 'Loading level \$dozer.map' "the host did not go on to the second level"
    for d in alpha bravo charlie; do has $d 'in the match as player' "$d did not enter"; done
    has alpha 'Loading level \$dozer.map' "ALPHA did not go on to the second level"
    has bravo 'Loading level \$dozer.map' "BRAVO did not go on to the second level"
    has charlie 'in the match as player [0-9], level 2' "CHARLIE did not enter on the second level"
    total=$((desync_host + desync_alpha + desync_bravo + desync_charlie))
    [ "$total" = 0 ] || bad "$total out of sync lines"
    ;;

churn)
    PB=$((P + 2)); PC=$((P + 3)); PD=$((P + 4))
    start host HOST 100 "$(keys 5 90)" - $LJ_HOST_OPTS --startnow -autonet "$RULES" -net "/p$P" /n0:4
    wait_secs 8
    start bravo BRAVO 90 "$(keys 5 80)" - -autonet "$RULES" -net "/p$PB" /n0 "$(host_for $PB)"
    wait_secs 5
    n=0
    for life in 0.4 0.8 1.5 3 5 2; do
        n=$((n + 1))
        # (odd rounds from the same port as the round before, even ones from a new port)
        PA=$((P + 10 + n / 2))
        start "alpha$n" ALPHA 20 "$(keys 2 10)" - -autonet "$RULES" -net "/p$PA" /n0 "$(host_for $PA)"
        wait_secs 0.3
        wait_secs "$life"
        kill -9 "$(cat "$T/alpha$n/pid" 2>/dev/null)" 2>/dev/null
        wait_secs 2
    done
    wait_secs 7
    start charlie CHARLIE 30 "$(keys 3 20)" - -autonet "$RULES" -net "/p$PC" /n0 "$(host_for $PC)"
    start delta DELTA 30 "$(keys 3 20)" - -autonet "$RULES" -net "/p$PD" /n0 "$(host_for $PD)"
    wait_secs 22
    cleanup; wait 2>/dev/null

    echo "run: $T   rules: $RULES   delay: $DELAY ms each way, loss $LOSS %, jitter $JITTER ms"
    report host "the host"; report bravo "BRAVO"; report charlie "CHARLIE"; report delta "DELTA"
    for n in 1 2 3 4 5 6; do
        note "ALPHA round $n: $(plain "$T/alpha$n/out.txt" | grep -a -c 'in the match as player') time(s) in the match, $(count 'out of sync' "$T/alpha$n/out.txt") out of sync lines, last line: $(plain "$T/alpha$n/out.txt" | grep -a -v '^$' | tail -1 | cut -c1-70)"
    done
    echo "== together"
    compare_traces host bravo charlie delta alpha4 alpha5 alpha6
    has host 'BRAVO joined the match in progress' "BRAVO did not get into the match"
    has host 'CHARLIE joined the match in progress' "CHARLIE did not get into the match"
    has host 'DELTA joined the match in progress' "DELTA did not get into the match"
    has charlie 'in the match as player' "CHARLIE did not enter"
    has delta 'in the match as player' "DELTA did not enter"
    left=$(count 'ALPHA left the match' "$T/host/out.txt"); came=$(count 'ALPHA joined the match in progress' "$T/host/out.txt")
    note "ALPHA got into the match $came time(s) and was taken out $left time(s), by the host's log"
    [ "$came" = "$left" ] || bad "an ALPHA that was killed is still in the match"
    total=$((desync_host + desync_bravo + desync_charlie + desync_delta))
    for n in 1 2 3 4 5 6; do total=$((total + $(count 'out of sync' "$T/alpha$n/out.txt"))); done
    [ "$total" = 0 ] || bad "$total out of sync lines"
    ;;

quit)
    PA=$((P + 1))
    start host HOST 44 "$(keys 5 40)" - $LJ_HOST_OPTS --startnow -autonet "$RULES" -net "/p$P" /n0:4
    wait_secs 6
    # Esc opens the menu, Up goes to its last entry (QUIT), Y answers "yes".
    start alpha ALPHA 30 "s3 hold:Up:2 hold:Mouse1:1 s1 hold:Escape:0.2 s1 hold:Up:0.2 s0.5 hold:Enter:0.2 s1 hold:Y:0.3 s600" - -autonet "$RULES" -net "/p$PA" /n0 "$(host_for $PA)"
    wait_secs 16
    start alpha2 ALPHA 20 "$(keys 3 14)" - -autonet "$RULES" -net "/p$PA" /n0 "$(host_for $PA)"
    wait_secs 19
    cleanup; wait 2>/dev/null

    echo "run: $T   rules: $RULES   delay: $DELAY ms each way, loss $LOSS %, jitter $JITTER ms"
    report host "the host"; report alpha "ALPHA, first time"; report alpha2 "ALPHA, second time"
    echo "== together"
    compare_traces host alpha alpha2
    has host 'ALPHA left the match' "the host did not see ALPHA quit"
    [ "$(count 'taking it out' "$T/host/out.txt")" = 0 ] || bad "ALPHA did not quit by itself: the host had to take it out"
    [ "$(count 'ALPHA joined the match in progress' "$T/host/out.txt")" -ge 2 ] || bad "ALPHA did not get into the match a second time"
    has alpha2 'in the match as player' "ALPHA did not enter the second time"
    total=$((desync_host + desync_alpha + desync_alpha2))
    [ "$total" = 0 ] || bad "$total out of sync lines"
    ;;

pair)
    PA=$((P + 1)); PB=$((P + 2))
    start host HOST 60 "$(keys 8 50)" - $LJ_HOST_OPTS --latejoin -autonet "$RULES" -net "/p$P" /n0:4
    wait_secs 3
    start alpha ALPHA 56 "$(keys 6 50)" - -autonet "$RULES" -net "/p$PA" /n0 "$(host_for $PA)"
    wait_secs 20
    start bravo BRAVO 35 "$(keys 4 30)" - -autonet "$RULES" -net "/p$PB" /n0 "$(host_for $PB)"
    wait_secs 32
    cleanup; wait 2>/dev/null

    echo "run: $T   rules: $RULES   delay: $DELAY ms each way, loss $LOSS %, jitter $JITTER ms"
    report host "the host"; report alpha "ALPHA"; report bravo "BRAVO"
    echo "== together"
    compare_traces host alpha bravo
    players=2
    [[ ${LJ_HOST_OPTS:-} == *--headless* || ${LJ_HOST_OPTS:-} == *--dedicated* ]] && players=1
    has host "Match starts with $players player" "the host did not start with ALPHA"
    has alpha 'starts with 2 connections' "ALPHA was not told who plays"
    has host 'BRAVO joined the match in progress' "BRAVO did not get into the match"
    has bravo 'in the match as player' "BRAVO did not enter"
    total=$((desync_host + desync_alpha + desync_bravo))
    [ "$total" = 0 ] || bad "$total out of sync lines"
    ;;

classic)
    PA=$((P + 1)); PB=$((P + 2))
    start host HOST 45 "$(keys 8 30)" - $LJ_HOST_OPTS -autonet "$RULES" -net "/p$P" /n0:3
    wait_secs 2
    start alpha ALPHA 42 "$(keys 8 30)" - -autonet "$RULES" -net "/p$PA" /n0 "$(host_for $PA)"
    wait_secs 1
    start bravo BRAVO 41 "$(keys 8 30)" - -autonet "$RULES" -net "/p$PB" /n0 "$(host_for $PB)"
    wait_secs 40
    cleanup; wait 2>/dev/null

    echo "run: $T   rules: $RULES   delay: $DELAY ms each way, loss $LOSS %, jitter $JITTER ms"
    report host "the host"; report alpha "ALPHA"; report bravo "BRAVO"
    echo "== together"
    compare_traces host alpha bravo
    for d in host alpha bravo; do has $d 'Loading level' "$d did not load a level"; done
    total=$((desync_host + desync_alpha + desync_bravo))
    [ "$total" = 0 ] || bad "$total out of sync lines"
    ;;

single)
    # A level on its own. F2 opens the save menu: Enter takes the first place,
    # a name, Enter again. F3 opens the load menu: Enter loads that place.
    start solo SOLO 40 "s6 hold:Up:2 hold:Mouse1:1 key:F2 s1.5 hold:Enter:0.3 s1 type:test s0.5 hold:Enter:0.3 s2.5 hold:Up:3 hold:Mouse1:1 s1 key:F3 s1.5 hold:Enter:0.3 s3 hold:Up:2 s600" - -level1 -nodemo
    wait_secs 26
    cleanup; wait 2>/dev/null
    echo "run: $T"
    report solo "one player"
    has solo 'Loading level' "no level was loaded"
    has solo 'Saved game game[0-9].sav written' "no saved game was written"
    has solo 'Saved game game[0-9].sav loaded' "the saved game was not loaded"
    ;;

*)
    echo "unknown test: $what"; exit 2 ;;
esac

if [ "$fail" = 0 ]; then echo "PASS"; else echo "FAIL"; fi
exit "$fail"
