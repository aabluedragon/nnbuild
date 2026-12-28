#!/usr/bin/env bash
# The state stream (source/glue/nnbstream.h): the host sends the state of the
# match to every player all the time, in every game, and a player's game takes
# it at the tick it is of. For each game a host runs a match and a player
# joins it, and then, one run per mode:
#
#   clean   nothing is wrong. The states must come and be taken several times
#           a second, and none of them may change anything: every tick the
#           player worked out must have been the host's already. This is the
#           test of whether a state taken in place is the host's.
#   rejoin  optional. Disconnect the player and reconnect to the running
#           match after REJOIN_WAIT seconds (15 by default, 0 to restart
#           before the server would normally time out the old client).
#           Check both sessions. SECS applies separately to each session.
#   spectator  optional. Join an empty dedicated server as a viewer,
#             then use its playable place and reject an excess viewer.
#             FULL_ROOM=1 also fills every human and spectator place.
#   burst   optional. Three clients arrive together while the first
#           player is behind. Verify the roster and subsequent states.
#   queue   optional. Fill a one-player dedicated match and wait for two
#           clients to be admitted in order as players leave (mmulti games).
#   update  optional, Linux. Test a private server copy against a local
#           update feed, join mid-download, leave and join after restart.
#   shutdown  optional. Issue quit via the live server's terminal. Check
#             both the active player and, on hosts with a queue, the next
#             player waiting for the same slot. STOP=TERM or INT uses a
#             supervisor signal, STOP=lost stops the process without a
#             disconnect and STOP=lobby quits before the first player.
#             STOP=gather holds the first client for 24 seconds before
#             filling the roster for a simultaneous four-slot start.
#             STOP=kicks removes two players together during a level change.
#             STOP=transfer removes two players while a third receives the game state.
#             STOP=midjoin kills a loading client and restarts it on the same endpoint.
#             STOP=rotate tests level changes across a slot handoff.
#             ROTATE_EARLY=1 changes maps before the host detects the loss.
#             ROTATE_EARLY=2 drops two clients at the same time.
#   skins   SKIN_SOURCE=cvar (default), cli, command or template.
#           Install a test ART on two clients, toggle the server policy and
#           join with a third client without the pack. Set NNB_TEST_SKIN to
#           exercise a local .art or .zip pack instead of generated frames.
#           SKIN_VOICE=on or off tests Duke quips and injury sounds.
#           SKIN_VOICE=toggle tests the listener setting with a single client.
#           SKIN_ENEMY="Babe,Ninja" tests a built-in and a live switch with no
#           installed packs. SKIN_ABSENT="Girl Ninja" checks edition filtering.
#           SKIN_SECOND=Name tests a different built-in on the observer too.
#           SKIN_MISSING_TILE=N removes one required tile on the late observer.
#           SKIN_POSES=1 drives a single SKIN_ENEMY through combat (Linux SDL2).
#           SKIN_WEB=1 joins as SKIN_ENEMY from a real web build (Chrome).
#   once    the player spoils its own random numbers once (NNB_DESYNC_AT).
#           Nobody may be told anything, and a few ticks later the player
#           must be the host's again.
#   every   it spoils them every few seconds (NNB_DESYNC_EVERY): a game that
#           keeps going its own way. Each time it is put right within a few
#           ticks, and it is still in the match at the end.
#   behind  the player's computer is too slow for the match for a while
#           (NNB_SLOW_TICK): it falls behind, jumps to the newest state, and
#           is fed again when it is fast enough.
#   off     the host was told --staterate=0: no state may be streamed (the
#           match is as in 1.0.39: tests/statesync).
#
#   NNB_DATA=$HOME/dev/build247/data tests/statestream/run.sh [game...] [mode...]
#
# Games: duke sw blood rr exhumed (default: all), plus ionfury, nam and ww2gi
# with the corresponding local game folder. Default modes: clean once
# every behind off. Everything runs on this computer, with no window
# and no sound.
#
# Environment:
#   NNB_DATA  a folder with the free versions: duke3d-shareware/DUKE3D.GRP,
#             sw-shareware/SW.GRP, blood-shareware/, rr-demo/, exhumed-demo/
#   NNB_RR_DATA, NNB_BLOOD_DATA, NNB_PS_DATA  override one edition folder
#   NNB_FURY  folder with fury.grp and fury.grpinfo
#   NNB_SW_FULL  registered SW.GRP folder, required for more than three
#                Shadow Warrior clients (shareware allows four slots total)
#   SW_DUKE_LEVEL  play a Duke map in SW co-op with monsters (e.g. E1L1),
#                  with NNB_SW_FULL and NNB_DUKE_FULL set to the game folders
#   NNB_NAM   folder with NAM.GRP and GAME.CON
#   NNB_WW2GI folder with WW2GI.GRP
#   NNB_BIN   the program (default: nnbuild in this source tree)
#   NNB_HOST_BIN   optional different host build to check version compatibility
#   NNB_OTHER_BIN  optional executable for the OTHERS background players
#   WORK      where runs go (default $TMPDIR/nnb-statestream)
#   SECS      how long the player stays (default 30)
#   HOSTOPT   more options for the host (--lockstep, --staterate 20, say)
#   PORT_BASE the first UDP port used (default: a random one from 28000 on)
#   REUSE_SLOT=1  rejoin with OTHERS>0 and PLAYER joining before them
#   OTHER_KEYS    SDL test key sequence for the background players
#   FURY_PIT=1    place all Ion Fury players below SE 102 (use OTHERS=1)
#   OTHERS    how many more players are in the match (0 to 6), with nothing wrong
#             (default 0). They must be fed too, and nothing may differ on
#             them.
#   LINK      "<delay ms each way> [loss percent] [jitter ms]": the player
#             reaches the host through tests/sw/udp_delay.py, as over the
#             internet (LINK="60 2 20", say), not in no time at all
#   MINRATE   states a second the player must take on average, in tenths
#             (default 50: five a second; lower it for a bad LINK, and for
#             Ion Fury, whose states are large and cost more to take: 15)
# Prints one line a run, PASS or FAIL, and exits 1 on a FAIL.
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
B="${NNB_BIN:-$ROOT/nnbuild}"
D="${NNB_DATA:?set NNB_DATA}"
WORK="${WORK:-${TMPDIR:-/tmp}/nnb-statestream}"
SECS="${SECS:-30}"
REJOIN_WAIT="${REJOIN_WAIT:-15}"
[[ "$REJOIN_WAIT" =~ ^(0|[1-9][0-9]*)$ ]] || { echo "REJOIN_WAIT must be whole seconds"; exit 2; }
OTHERS="${OTHERS:-0}"
[[ "$OTHERS" =~ ^[0-6]$ ]] || { echo "OTHERS must be 0 to 6"; exit 2; }
games=""; modes=""
for a in "$@"; do
    case $a in
        duke|sw|blood|rr|exhumed|ionfury|nam|ww2gi) games="$games $a";;
        clean|rejoin|once|every|behind|off|queue|shutdown|update|skins|spectator|burst) modes="$modes $a";;
        *) echo "unknown: $a"; exit 2;;
    esac
done
games="${games:- duke sw blood rr exhumed}"
modes="${modes:- clean once every behind off}"
if [[ " $games " == *" sw "* && "$OTHERS" -gt 3 && ! -f "${NNB_SW_FULL:-}/SW.GRP" ]]; then
    echo "For more than four Shadow Warrior clients set NNB_SW_FULL to the registered game folder"
    exit 2
fi
fail=0
port=${PORT_BASE:-$((28000 + RANDOM % 2000))}
# A line that says a player's state differs from the host's.
SYNCRE='out of sync|desynchron|state differs'

link_data() {   # <game> <dir>
    case $1 in
        duke) ln -sf "$D/duke3d-shareware/DUKE3D.GRP" "$2/";;
        nam) ln -sf "${NNB_NAM:?set NNB_NAM}/NAM.GRP" "$NNB_NAM/GAME.CON" "$2/";;
        ww2gi) ln -sf "${NNB_WW2GI:?set NNB_WW2GI}/WW2GI.GRP" "$2/";;
        ionfury)
            ln -sf "${NNB_FURY:?set NNB_FURY}/fury.grp" "${NNB_FURY}/fury.grpinfo" "$2/"
            if [[ ${FURY_PIT:-0} == 1 ]]; then
                python3 "$ROOT/tests/lagcomp/room.py" "$2/pit.map" --fury-pit || exit 1
            fi;;
        sw) ln -sf "${NNB_SW_FULL:-$D/sw-shareware}/SW.GRP" "$2/";;
        blood) for f in "${NNB_BLOOD_DATA:-$D/blood-shareware}"/*; do ln -sf "$f" "$2/"; done
               [ -f "$ROOT/eduke32.dat" ] && ln -sf "$ROOT/eduke32.dat" "$2/";;
        rr) for f in "${NNB_RR_DATA:-$D/rr-demo}"/*; do ln -sf "$f" "$2/"; done;;
        exhumed) for f in "${NNB_PS_DATA:-$D/exhumed-demo}"/*; do ln -sf "$f" "$2/"; done;;
    esac
}

# Lines of <file> after the last line matching <pattern> (all of it if none).
after_last() { awk -v pat="$1" '{ l[NR] = $0 } $0 ~ pat { last = NR } END { for (i = last + 1; i <= NR; i++) print l[i] }' "$2"; }

# One active player and two waiting clients on a server with a single
# human slot. The clients must be admitted in arrival order, and neither
# should have to reconnect. Use the same game arguments as the other modes.
check_slots() (
    local pid server filled first ctl entered='[0-9]+ states came and [1-9][0-9]* were taken'
    local stop=${STOP:-quit}
    if [[ $mode == spectator && $g == rr && ${FULL_ROOM:-0} != 1 && -z ${NNB_TESTAT:-} ]]; then
        # Taylortown's upper start faces a set of invisible floor sprites.
        # Rendering them used to change the viewer's world on every refresh.
        export NNB_TESTAT=1,144,21632,-38912,-44032,1536
    fi
    trap 'for pid in $(jobs -pr); do kill "$pid" 2>/dev/null || :; done; wait' EXIT
    launch() {
        local dir=$1 input=/dev/null
        shift
        if [[ $dir == host && $mode == shutdown ]]; then
            input="$T/admin"
            mkfifo "$input" || exit 1
            exec {ctl}<>"$input"
            # The timeout process and actual server have distinct PIDs.
            set -- sh -c 'echo $$ > server.pid; exec "$@"' sh "$@"
        fi
        if [ "$dir" != host ]; then mkdir -p "$T/$dir/home"; link_data "$g" "$T/$dir"; fi
        ( cd "$T/$dir" && exec env HOME="$T/$dir/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
            NNB_STREAMLOG=1 NNB_HIDE_WINDOW=1 timeout -k 2 150 "$@" < "$input" > out.txt 2>&1 ) &
        pid=$!
    }
    expect() {
        local start=$SECONDS
        until grep -aqE "$2" "$T/$1/out.txt" 2>/dev/null; do
            if (( SECONDS - start > ${3:-25} )); then echo "$1 never reached $2"; exit 1; fi
            sleep "${4:-.2}"
        done
    }
    stopped() {
        local start=$SECONDS
        while kill -0 "$server" 2>/dev/null; do
            if (( SECONDS - start > 4 )); then echo 'host hung on quit'; exit 1; fi
            sleep .1
        done
        wait "$server" || exit 1
        if grep -aiq "Didn't get quit packet" "$T/host/out.txt"; then exit 1; fi
    }
    if [[ $mode == shutdown && ( $stop == lobby || $stop == gather ) ]]; then
        local opt lobby=()
        for opt in "${host[@]}"; do
            case $opt in -startnow|--startnow|--latejoin) continue;; esac
            lobby+=("$opt")
        done
        if [[ $stop == gather ]]; then
            case $g in
                exhumed) lobby=("${lobby[@]:0:2}" --wait "${lobby[@]:2}");;
                rr)      lobby+=("--nplayers" "$slots");;
            esac
        fi
        launch host "${NNB_HOST_BIN:-$B}" -usecwd "${ma[@]}" "${lobby[@]}"
        server=$pid
        sleep 2
        if [[ $stop == gather ]]; then
            join_cmd FILLED $((port + 1)) "$port"
            launch filled "$B" -usecwd "${ma[@]}" "${join[@]}"
            sleep "${GATHER_HOLD:-24}"
            if ! kill -0 "$pid" 2>/dev/null || grep -aqE "$entered" "$T/filled/out.txt"; then
                echo "First client left or started before the other players arrived"
                exit 1
            fi
            join_cmd SECOND $((port + 2)) "$port"
            launch second "$B" -usecwd "${ma[@]}" "${join[@]}"
            join_cmd THIRD $((port + 3)) "$port"
            launch third "$B" -usecwd "${ma[@]}" "${join[@]}"
            local client
            for client in filled second third; do expect "$client" "$entered"; done
        fi
        printf 'echo shutdown-check\r\n  QuIt  \r\n' >&"$ctl"
        stopped
        expect host 'INFO\| shutdown-check' 1
        if [[ $stop == gather ]]; then
            for client in filled second third; do
                expect "$client" 'server has shut down|the host has quit'
            done
        fi
        exit 0
    fi
    launch host "${NNB_HOST_BIN:-$B}" -usecwd "${ma[@]}" "${host[@]}"
    server=$pid
    expect host 'bound UDP port|hosting [0-9]+ player slots|Starting the match with'
    sleep 2
    if [[ $mode == burst ]]; then
        local i entry processes=("$server")
        local -A offsets=()
        join_cmd STAY $((port + 1)) "$port"
        launch stay env NNB_SLOW_TICK=52,0,200 "$B" -usecwd "${ma[@]}" "${join[@]}"
        processes+=("$pid")
        expect stay "$entered"
        # Don't wait between arrivals. More than one announcement must
        # survive in the receive queue until STAY plays the spawn ticks.
        for i in 2 3 4; do
            join_cmd "PLAY$i" $((port + i)) "$port"
            launch "play$i" "$B" -usecwd "${ma[@]}" "${join[@]}"
            processes+=("$pid")
        done
        for i in 2 3 4; do
            case "$g" in
                blood) entry="[(]PLAY$i[)] is in the match from tick";;
                rr) entry="[(]PLAY$i[)] joined the match";;
                sw) entry="PLAY$i joined the match in progress";;
                exhumed) entry="PLAY$i is in the match from tick";;
                *) entry="[(]PLAY$i[)] joined the game in progress";;
            esac
            expect "play$i" "$entered" 35
            expect stay "$entry" 10
            [[ $(grep -acE "$entry" "$T/stay/out.txt") == 1 ]] || exit 1
        done
        # Checking only "0 ticks differed" gave a false pass when every
        # subsequent state was rejected for mismatched player lists.
        for i in stay play2 play3 play4; do
            offsets[$i]=$(wc -l < "$T/$i/out.txt")
        done
        sleep 4
        for pid in "${processes[@]}"; do kill -0 "$pid" || exit 1; done
        for i in stay play2 play3 play4; do
            if ! tail -n "+$((offsets[$i] + 1))" "$T/$i/out.txt" | grep -aE "$entered" > /dev/null; then
                echo "$i stopped taking server states"
                exit 1
            fi
        done
        if grep -aqE '[1-9][0-9]* ticks (of players )?differed' "$T"/*/out.txt; then exit 1; fi
        exit 0
    fi
    if [[ $mode == spectator ]]; then
        local viewers=1 players=1 capacity=$((slots - 1)) i arg
        local watch=() processes=()
        # Redneck takes sixteen remote players, even without /n0:...
        if [[ $g == rr ]]; then capacity=16; fi
        if [[ ${FULL_ROOM:-0} == 1 ]]; then players=$capacity; viewers=$capacity; fi
        join_cmd FIRST $((port + 1)) "$port"
        for arg in "${join[@]}"; do
            case "$arg" in
                -net|-client|-connect|-name) break;;
                # The spectator option itself should bypass startup movies.
                --skip-cinema|-nologo|-quick) continue;;
            esac
            watch+=("$arg")
        done
        # A Windows viewer on the host's PC uses this startup option.
        # Blood used to honor it and then reject it in the second parser.
        watch+=(-noinstancechecking --spectator "127.0.0.1:$port")
        launch viewer1 "$B" -usecwd "${ma[@]}" "${watch[@]}"
        processes+=("$pid")
        expect viewer1 'Spectator waiting for players' 10
        expect host "Spectator connected [(]1/$capacity[)]"
        if grep -aq 'Spectator synchronized' "$T/viewer1/out.txt"; then exit 1; fi
        for ((i=1; i<=players; i++)); do
            join_cmd "PLAY$i" $((port + i)) "$port"
            launch "play$i" "$B" -usecwd "${ma[@]}" "${join[@]}"
            processes+=("$pid")
            expect "play$i" "$entered"
            expect viewer1 '[Ss]pectating PLAY1'
        done
        for ((i=2; i<=viewers; i++)); do
            launch "viewer$i" "$B" -usecwd "${ma[@]}" "${watch[@]}"
            processes+=("$pid")
            expect "viewer$i" '[Ss]pectating PLAY1'
        done
        if [[ $viewers == "$capacity" ]]; then
            launch extra "$B" -usecwd "${ma[@]}" "${watch[@]}"
            expect extra 'all spectator slots are in use'
        fi
        sleep 3
        for pid in "$server" "${processes[@]}"; do kill -0 "$pid" || exit 1; done
        if grep -aqE 'Refreshing spectator|Cannot spectate|[1-9][0-9]* ticks (of players )?differed' "$T"/{play,viewer}[0-9]*/out.txt; then exit 1; fi
        if grep -aqE "$entered" "$T"/viewer*/out.txt; then exit 1; fi
        if grep -aq 'Spectator disconnected' "$T/host/out.txt"; then exit 1; fi
        exit 0
    fi
    if [[ $mode == shutdown && $stop == midjoin ]]; then
        # Give the first client a real transfer window and keep its UDP
        # endpoint across restarts, including games that pick a random port.
        local proxy=$((port + 4))
        python3 "$ROOT/tests/sw/udp_delay.py" "$proxy" "$port" 75 120 > "$T/relay.txt" 2>&1 &
        sleep .2
        join_cmd FILLED $((port + 1)) "$proxy"
        launch aborted sh -c 'echo $$ > client.pid; exec "$@"' sh "$B" -usecwd "${ma[@]}" "${join[@]}"
        case "$g" in
            # Cut the connection after HELLO, before the level arrives.
            # A local map can finish loading within one polling interval.
            sw) expect aborted 'Late join: the host.s match is already running' 20 .01; sleep .08;;
            exhumed) expect host 'waiting for .*level-start barrier' 20 .01;;
            blood) expect host 'will join the running match' 20 .01;;
            rr) expect host 'wants to join the running match' 20 .01;;
            *) expect host 'Late join: state of tick' 20 .01;;
        esac
        kill -KILL "$(cat "$T/aborted/client.pid")" || exit 1
        wait "$pid" 2>/dev/null || :
        if grep -aqE "$entered" "$T/aborted/out.txt"; then exit 1; fi
        launch filled "$B" -usecwd "${ma[@]}" "${join[@]}"
        expect filled "$entered"
        sleep 3
        if [[ $(grep -acE "$entered" "$T/filled/out.txt") -lt 2 ]] ||
            grep -aqE '[1-9][0-9]* ticks (of players )?differed' "$T"/*/out.txt; then exit 1; fi
        printf 'quit\n' >&"$ctl"
        stopped
        exit 0
    fi
    join_cmd FILLED $((port + 1)) "$port"
    launch filled "$B" -usecwd "${ma[@]}" "${join[@]}"
    filled=$pid
    expect filled "$entered"
    if [[ $g == exhumed && ${ROTATE_USERMAP:-0} == 1 ]]; then
        cmp "$T/host/maps/first.map" "$T/filled/first.map" || exit 1
        expect filled "starting on the host's map first[.]map"
    fi
    if [[ $mode == shutdown && $stop == transfer ]]; then
        join_cmd SECOND $((port + 2)) "$port"
        launch second "$B" -usecwd "${ma[@]}" "${join[@]}"
        expect second "$entered"
        # Delay only the newcomer. Neither the host nor the players who
        # leave should have to wait for this transfer to finish.
        local proxy=$((port + 4))
        python3 "$ROOT/tests/sw/udp_delay.py" "$proxy" "$port" 85 120 0 0 > "$T/relay.txt" 2>&1 &
        sleep .2
        join_cmd RESIDENT $((port + 3)) "$proxy"
        launch resident "$B" -usecwd "${ma[@]}" "${join[@]}"
        expect resident 'first snapshot chunk received'
        printf 'kick SECOND\nkick FILLED\n' >&"$ctl"
        expect host 'SECOND was kicked' 5
        expect host 'FILLED was kicked' 5
        for who in second filled; do
            expect "$who" "Returning to the menu: You were removed from the game: the server's operator removed you" 5
        done
        expect resident "$entered"
        # Make sure both removals happened before the admission tick.
        awk '/was kicked/ { ++n } /RESIDENT.*joined the game in progress/ && n == 2 { ok=1 }
             END { exit !ok }' "$T/host/out.txt" || exit 1
        # A final roster alone loses the order of the two removals.
        # Verify the newcomer played them in order during catch-up.
        awk '/SECOND left/ { ++n; if (n != 1) exit 1 }
             /FILLED left/ { ++n; if (n != 2) exit 1 }
             /Late join: in the match/ { if (n == 2) ok=1 }
             END { exit !(ok && n == 2) }' "$T/resident/out.txt" || exit 1
        sleep 3
        if grep -aEq '[1-9][0-9]* ticks differed|out of sync|input.*out of order' "$T/resident/out.txt"; then
            echo 'the joining player replayed different ticks'
            exit 1
        fi
        printf 'quit\n' >&"$ctl"
        stopped
        exit 0
    fi
    if [[ $mode == shutdown && $stop == kicks ]]; then
        local survivor change='changelevel 1 2'
        [[ $g == duke ]] && change='changelevel 2'
        join_cmd RESIDENT $((port + 2)) "$port"
        launch resident sh -c 'echo $$ > client.pid; exec "$@"' sh "$B" -usecwd "${ma[@]}" "${join[@]}"
        expect resident "$entered"
        read -r survivor < "$T/resident/client.pid" || exit 1
        join_cmd SECOND $((port + 3)) "$port"
        launch second "$B" -usecwd "${ma[@]}" "${join[@]}"
        expect second "$entered"
        # One console read delivers both kicks. Simulate a slow frame on
        # the surviving client so both departures and the new map arrive
        # before it runs another tick.
        kill -STOP "$survivor" || exit 1
        printf 'kick FILLED\nkick SECOND\n' >&"$ctl"
        sleep .25
        printf '%s\n' "$change" >&"$ctl"
        sleep .2
        kill -CONT "$survivor" || exit 1
        for who in FILLED SECOND; do
            expect host "$who was kicked" 4
            expect resident "$who left" 4
        done
        expect resident 'INFO[|] E1L2:'
        sleep 3
        printf 'quit\n' >&"$ctl"
        stopped
        awk -v entered="$entered" '
            /INFO[|] E1L2:/ { ready = 1 }
            ready && $0 ~ entered { ok = 1 }
            END { exit !ok }' "$T/resident/out.txt" || exit 1
        if grep -aiqE '[1-9][0-9]* ticks (of players )?differed' "$T"/*/out.txt; then exit 1; fi
        exit 0
    fi
    if [[ $mode == shutdown && $stop == rotate ]]; then
        # Rotate after losing a player, then reclaim the slot and switch
        # back. The two clients joined on different levels. Only count
        # states after that client's log announces the requested level.
        local early=${ROTATE_EARLY:-0}
        local victims=("$filled")
        local cmd=changelevel left='FILLED timed out' second='INFO[|] E1L2:' firstlevel='INFO[|] E1L1:'
        case "$g" in
            sw)
                left='FILLED left the match'
                second='Loading level [$]dozer[.]map'
                firstlevel='Loading level [$]bullet[.]map';;
            blood)
                left='FILLED left the game'
                cmd='changelevel 1'
                second='level e1m2 started'
                firstlevel='level e1m1 started';;
            exhumed)
                left='player 1 (disconnected|timed out), dropping at tick'
                second='all players ready, starting level 2$'
                firstlevel='all players ready, starting level 1$';;
            rr) left='FILLED.*left the match';;
            ionfury|nam|ww2gi) cmd='changelevel 1';;
        esac
        expect_level() {
            local start=$SECONDS limit=20
            if [[ $g == rr ]]; then limit=12; fi
            until awk -v after="$3" -v level="$2" -v entered="$entered" '
                NR <= after { next }
                $0 ~ level { ready = 1 }
                ready && $0 ~ entered { ok = 1 }
                END { exit !ok }' "$T/$1/out.txt"; do
                # Shadow Warrior shows the score for ten seconds.
                if (( SECONDS - start > limit )); then echo "$1 never played $2"; exit 1; fi
                sleep .2
            done
        }
        local before after target=2 missing=0
        if [[ $g == rr ]]; then
            if [[ $early != 0 ]]; then
                target=1
                second=$firstlevel
            else
                missing=1
            fi
        fi
        if (( !missing )); then
            join_cmd RESIDENT $((port + 2)) "$port"
            launch resident "$B" -usecwd "${ma[@]}" "${join[@]}"
            expect resident "$entered"
            if [[ $early == 2 ]]; then
                join_cmd SECOND $((port + 3)) "$port"
                launch second "$B" -usecwd "${ma[@]}" "${join[@]}"
                expect second "$entered"
                victims+=("$pid")
            fi
            before=$(wc -l < "$T/resident/out.txt")
        fi
        kill "${victims[@]}"
        if [[ $early != 0 ]]; then
            sleep .05
        else
            expect host "$left"
            sleep .5
        fi
        printf '%s %s\n' "$cmd" "$target" >&"$ctl"
        if (( missing )); then
            # The demo names a second map that it doesn't contain. Even
            # with nobody left, the host must stay in the running match.
            expect host 'E1L2 has no map here' 4
        else
            expect_level resident "$second" "$before"
        fi
        join_cmd RETURNED $((port + 1)) "$port"
        launch returned "$B" -usecwd "${ma[@]}" "${join[@]}"
        expect returned "$entered"
        after=$(wc -l < "$T/returned/out.txt")
        if (( !missing )); then before=$(wc -l < "$T/resident/out.txt"); fi
        printf '%s 1\n' "$cmd" >&"$ctl"
        expect_level returned "$firstlevel" "$after"
        if (( !missing )); then expect_level resident "$firstlevel" "$before"; fi
        if [[ $g == sw ]]; then
            expect host 'FILLED left the match' 2
            if [[ $early == 2 ]]; then expect host 'SECOND left the match' 2; fi
        fi
        # Fury plays a screen sound during level setup. The dedicated
        # host has no local player sprite for its sound script to inspect.
        if [[ $g == ionfury ]] && grep -aiE 'sounds\.con:[0-9]+: Invalid index' "$T/host/out.txt"; then
            exit 1
        fi
        if grep -aiqE 'barrier timed out|player 2 (timed out|disconnected), dropping|[1-9][0-9]* ticks (of players )?differed' "$T"/*/out.txt; then exit 1; fi
        printf 'quit\n' >&"$ctl"
        stopped
        exit 0
    fi
    if [[ $mode == shutdown ]]; then
        local child
        read -r child < "$T/host/server.pid" || exit 1
        if [[ $stop == lost ]]; then
            kill -KILL "$child" || exit 1
            wait "$server" 2>/dev/null || :
            expect filled 'Lost connection to (the )?server|server stopped responding' 11
            exit 0
        fi
        if [[ $g != rr && $g != blood ]]; then
            join_cmd FIRST $((port + 2)) "$port"
            launch first "$B" -usecwd "${ma[@]}" "${join[@]}"
            expect first 'Queue position: 1'
        fi
        if [[ $g == rr ]]; then
            printf 'listplayers\n' >&"$ctl"
            expect host 'INFO[|] 1 [^ ]+ FILLED' 3
        fi
        # A partial line must never be treated as a complete command.
        printf 'echo shutdown-check\r\nqu' >&"$ctl"
        expect host 'INFO\| shutdown-check'
        case "$stop" in
            quit) printf 'it\r\n' >&"$ctl";;
            TERM|INT) kill -s "$stop" "$child" || exit 1;;
            *) echo "Unknown STOP=$stop"; exit 1;;
        esac
        stopped
        expect filled 'server has shut down|the host has quit'
        if [[ $g != rr && $g != blood ]]; then expect first 'server has shut down'; fi
        exit 0
    fi
    join_cmd FIRST $((port + 2)) "$port"
    # A manual Duke join would erroneously report "No answer" at 30 s.
    if [[ $g != sw && $g != exhumed ]]; then
        join=("${join[@]:0:2}" -punchtarget "127.0.0.1:$port" "${join[@]:2}")
    fi
    launch first "$B" -usecwd "${ma[@]}" "${join[@]}"
    first=$pid
    expect first 'Queue position: 1'
    join_cmd SECOND $((port + 3)) "$port"
    launch second "$B" -usecwd "${ma[@]}" "${join[@]}"
    expect second 'Queue position: 2'
    sleep "${QUEUE_HOLD:-2}"
    if grep -aqE "$entered" "$T"/{first,second}/out.txt; then exit 1; fi
    kill "$filled"
    expect second 'Queue position: 1'
    expect first "$entered"
    if grep -aqE "$entered" "$T/second/out.txt"; then exit 1; fi
    kill "$first"
    expect second "$entered"
    if grep -aqE '[1-9][0-9]* ticks (of players )?differed' "$T"/*/out.txt; then exit 1; fi
)

run() {   # <game> <mode>
    local g=$1 mode=$2 T host join env="" grp
    case $g in
        duke) grp=DUKE3D.GRP;;
        ionfury) grp=fury.grp;;
        nam) grp=NAM.GRP;;
        ww2gi) grp=WW2GI.GRP;;
    esac
    if [[ $mode == queue && ( $g == rr || $g == blood ) ]]; then
        echo "SKIP $g queue: separate transport"
        return
    fi
    if [[ $mode == shutdown && ( ${STOP:-} == kicks || ${STOP:-} == transfer ) ]]; then
        case "$g" in
            duke|ionfury|nam|ww2gi) ;;
            *) echo "SKIP $g $STOP: requires the Duke server kick command"; return;;
        esac
    fi
    T="$WORK/$g-$mode-$(date +%H%M%S)"; rm -rf "$T"; mkdir -p "$T/host/home" "$T/player/home"
    link_data $g "$T/host"; link_data $g "$T/player"
    port=$((port + 12))
    local jp=$port relay="" duration=$SECS
    if [ "$mode" = rejoin ]; then duration=$((2 * SECS + REJOIN_WAIT)); fi
    # Slot zero is the dedicated server. Leave room and time for each
    # background player before starting the measured session.
    local slots=$((OTHERS + 2)) stagger=$((6 * OTHERS))
    if [ "$slots" -lt 4 ]; then slots=4; fi
    if [[ $mode == burst ]]; then
        slots=5
    elif [[ $mode == spectator ]]; then
        slots=2
        if [[ ${FULL_ROOM:-0} == 1 ]]; then
            case $g in
                sw) slots=5;;
                rr) slots=17;;
                *) slots=9;;
            esac
        fi
    elif [[ $mode == queue || $mode == shutdown ]]; then
        slots=2
        if [[ $mode == shutdown && ( ${STOP:-} == gather || ${STOP:-} == rotate || ${STOP:-} == kicks || ${STOP:-} == transfer ) ]]; then slots=4; fi
    elif [[ $mode != update && $mode != skins && -n $LINK ]]; then
        set -- $LINK
        jp=$((port + 2))
        python3 "$ROOT/tests/sw/udp_delay.py" $jp $port "$1" $((duration + stagger + 20)) "${2:-0}" "${3:-0}" > "$T/relay.txt" 2>&1 &
        relay=$!
    fi
    local ma=(-masteraddr 127.0.0.1:9); [ "$g" = blood ] && ma=()
    local swmap=() swrules=0,0,0,1,0,0,0,3,0,1
    if [[ $g == sw && -n ${SW_DUKE_LEVEL:-} ]]; then
        : "${NNB_SW_FULL:?set NNB_SW_FULL}" "${NNB_DUKE_FULL:?set NNB_DUKE_FULL}"
        swmap=(--game.levels duke --gamegrp "$(realpath "$NNB_DUKE_FULL/DUKE3D.GRP")" -map "$SW_DUKE_LEVEL.MAP")
        swrules=2,0,3,1,0,0,0,0,0,1
    fi
    # join_cmd <name> <own port> <host port>: sets join
    join_cmd() {
        case $g in
            duke|ionfury|nam|ww2gi) join=(--game "$g" --skip-menu --skip-cinema -gamegrp "$grp" -name "$1" -net /p$2 /n0 127.0.0.1:$3);;
            sw)    join=(--game sw --gamegrp SW.GRP "${swmap[@]}" -nosetup -nologo -name $1 -net /p$2 /n0 127.0.0.1:$3);;
            blood) join=(--game blood --skip-menu -quick -client 127.0.0.1 -port $3 -pname $1);;
            rr)    join=(--game rr -nosetup -name $1 -connect 127.0.0.1:$3);;
            exhumed) join=(--game exhumed --skip-menu -name $1 -net /p$2 /n0 127.0.0.1:$3);;
        esac
        # Without a relay these two games normally get a different UDP
        # port on every launch. Exercise a restart on the exact endpoint.
        if [[ $mode == rejoin ]]; then
            case $g in
                blood) join+=(-clientport "$2");;
                rr)    join+=(--clientport "$2");;
            esac
        fi
    }
    local start=(-v1 -l1)
    if [[ $g == ionfury && ${FURY_PIT:-0} == 1 ]]; then
        if [[ $OTHERS -lt 1 ]]; then echo "FURY_PIT needs OTHERS=1 or more"; exit 2; fi
        start=(-map pit.map)
    fi
    case $g in
        duke|ionfury|nam|ww2gi) host=(--game "$g" --skip-menu --skip-cinema -gamegrp "$grp" -name SERVER -dedicated -startnow "${start[@]}" -net /p$port /n0:$slots);;
        sw)    host=(--game sw --gamegrp SW.GRP "${swmap[@]}" -nosetup -nologo --headless --startnow -name HOST
                     -autonet "$swrules" -net /p$port /n0:$slots);;
        blood) host=(--game blood --skip-menu -quick --headless --startnow -server "$slots" -port $port -pname host
                     -mp_mode 1 -mp_level 1 1 -mp_dudes 0);;
        rr)    host=(--game rr -nosetup --headless -name HOST -server -port $port --startnow --latejoin --volume 1 --level 1);;
        exhumed)
            local initial=()
            if [[ ${ROTATE_USERMAP:-0} == 1 || $mode == skins ]]; then
                mkdir -p "$T/host/maps"
                python3 -I "$ROOT/tests/lagcomp/room.py" "$T/host/maps/first.map" --exhumed-contact || exit 2
                initial=(-map maps/first.map)
            fi
            host=(--game exhumed --skip-menu --headless -name HOST --startnow --latejoin "${initial[@]}" -net /p$port /n0:$slots);;
    esac
    if [[ $mode == queue || $mode == shutdown || $mode == spectator || $mode == burst ]]; then
        if check_slots; then echo "PASS $g $mode ($T)"
        else echo "FAIL $g $mode ($T)"; fail=1; fi
        return
    fi
    if [[ $mode == skins ]]; then
        mkdir -p "$T/viewer/home" "$T/fallback/home"
        link_data "$g" "$T/viewer"
        link_data "$g" "$T/fallback"
        join_cmd PLAYER $((port + 1)) "$port"
        local wearer=("${ma[@]}" "${join[@]}")
        join_cmd VIEWER $((port + 2)) "$port"
        local viewer=("${ma[@]}" "${join[@]}")
        join_cmd FALLBACK $((port + 3)) "$port"
        if SKIN_PORT="$port" python3 "$HERE/skins.py" "$T" "$B" "$g" "${ma[@]}" "${host[@]}" --wearer "${wearer[@]}" \
                --viewer "${viewer[@]}" --fallback "${ma[@]}" "${join[@]}"; then
            echo "PASS $g skins ($T)"
        else echo "FAIL $g skins ($T)"; fail=1; fi
        return
    fi
    if [[ $mode == update ]]; then
        join_cmd PLAYER $((port + 1)) $port
        if python3 "$HERE/autoupdate.py" "$T" "$B" "${ma[@]}" "${host[@]}" --client-args "${ma[@]}" "${join[@]}"; then
            echo "PASS $g $mode ($T)"
        else echo "FAIL $g $mode ($T)"; fail=1; fi
        return
    fi
    local otherkeys=()
    if [[ $OTHERS -gt 0 && -n ${OTHER_KEYS:-} ]]; then
        gcc -shared -fPIC -O1 -o "$T/sdlkeys.so" "$ROOT/tests/menus/sdlkeys.c" \
            $(sdl2-config --cflags) -lSDL2 -lpthread || exit 1
        otherkeys=(LD_PRELOAD="$T/sdlkeys.so" NNB_KEYS="$OTHER_KEYS" NNB_KEYLOG=keys.txt)
    fi
    if [[ $mode == rejoin && $g == duke && $OTHERS -gt 0 ]]; then
        otherkeys+=(NNB_SOUNDLOG=1)
    fi
    local hostopt="$HOSTOPT"
    case $mode in
        once) env="NNB_DESYNC_AT=${AT:-300}";;
        every) env="NNB_DESYNC_EVERY=${EVERY:-75}";;
        behind) env="NNB_SLOW_TICK=${SLOW:-70,200,560}";;
        off) hostopt="$hostopt --staterate=0";;
    esac
    env="$env NNB_STREAMLOG=1"
    ( cd "$T/host" && HOME="$T/host/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((duration + stagger + 12)) \
        env NNB_STREAMLOG=1 "${NNB_HOST_BIN:-$B}" -usecwd "${ma[@]}" "${host[@]:0:2}" $hostopt "${host[@]:2}" < /dev/null > out.txt 2>&1; echo "exit $?" > "$T/host/status" ) &
    local hostjob=$! jobs="" firstjob="" i
    sleep 8
    join_cmd PLAYER $((port + 1)) $jp
    play() (
        cd "$T/$1" || exit 1
        HOME="$PWD/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout "${2:-$SECS}" \
            env $env "$B" -usecwd "${ma[@]}" "${join[@]}" < /dev/null > out.txt 2>&1
        echo "exit $?" > status
    )
    if [ "$mode" = rejoin ]; then
        mkdir -p "$T/first/home"; link_data "$g" "$T/first"
        if [[ ${REUSE_SLOT:-0} == 1 && $OTHERS -gt 0 ]]; then
            # Admit PLAYER first, then active players in higher slots. The
            # reconnect must decode their inputs from its very first tick.
            play first $((SECS + stagger)) &
            firstjob=$!
        fi
    fi
    if [ -n "$firstjob" ]; then sleep 6; fi
    for i in $(seq 1 "$OTHERS"); do
        mkdir -p "$T/other$i/home"; link_data $g "$T/other$i"
        join_cmd OTHER$i $((port + 3 + i)) $port
        ( cd "$T/other$i" && HOME="$T/other$i/home" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout $((duration + 6 * (OTHERS - i + 1))) \
            env NNB_STREAMLOG=1 "${otherkeys[@]}" "${NNB_OTHER_BIN:-$B}" -usecwd "${ma[@]}" "${join[@]}" < /dev/null > out.txt 2>&1; echo "exit $?" > "$T/other$i/status" ) &
        jobs="$jobs $!"
        if [[ -z $firstjob || $i -lt $OTHERS ]]; then sleep 6; fi
    done
    join_cmd PLAYER $((port + 1)) $jp
    if [ "$mode" = rejoin ]; then
        if [ -n "$firstjob" ]; then wait "$firstjob"; else play first; fi
        local disconnected reconnected
        disconnected=$(wc -l < "$T/host/out.txt")
        sleep "$REJOIN_WAIT"
        reconnected=$(wc -l < "$T/host/out.txt")
    fi
    play player &
    wait $hostjob $! $jobs
    [ -n "$relay" ] && kill $relay 2>/dev/null
    wait
    local H="$T/host/out.txt" P="$T/player/out.txt"
    if [ "$mode" = rejoin ]; then
        # PowerSlave can wait longer for a player than for a key reply.
        # Ignore only PLAYER's missing answer while its process is absent.
        # Check all other messages, including differences, even in this gap.
        awk -v a="$disconnected" -v b="$reconnected" '
            NR > a && NR <= b && /State stream: PLAYER never answered the key it was sent/ { next }
            { print }' "$H" > "$T/host-checked.txt"
        H="$T/host-checked.txt"
    fi
    # The last line of the player's and the host's counts (NNB_STREAMLOG).
    local last hlast taken jumps again bad keys differP differH fed lines repairs spoiled status secs
    last=$(grep -a 'State stream: [0-9]* states came' "$P" | tail -1)
    hlast=$(grep -a 'State stream: [0-9]* states (' "$H" | tail -1)
    num() { echo "$1" | sed -n "s/.*[ ,;]\([0-9][0-9]*\) $2.*/\1/p"; }
    taken=$(num "$last" 'taken, [0-9]* late,'); jumps=$(num "$last" 'jumps'); again=$(num "$last" 'run again')
    local spared; spared=$(num "$last" 'spared'); spared=${spared:-0}
    bad=$(num "$last" 'bad'); keys=$(num "$last" 'keys;')
    differP=$(num "$last" "ticks differed from the host's"); differH=$(num "$hlast" 'ticks of players differed')
    taken=${taken:-0}; jumps=${jumps:-0}; again=${again:-0}; bad=${bad:-0}; keys=${keys:-0}; differP=${differP:-0}; differH=${differH:-0}
    fed=$(grep -ac 'State stream: PLAYER gets the state of the match' "$H")
    lines=$(( $(grep -aciE "$SYNCRE" "$H") + $(grep -aciE "$SYNCRE" "$P") ))
    repairs=$(grep -ac 'State sync: .* gets the state of tick' "$H")
    bad=$(( bad + $(grep -aciE 'State stream: .*(could not be used|never answered)' "$H" "$P" | awk -F: '{ n += $NF } END { print n + 0 }') ))
    spoiled=$(grep -ac 'NNB_DESYNC_AT\|NNB_DESYNC_EVERY\|DESYNC_AT' "$P")
    status=$(cat "$T/player/status" 2>/dev/null)   # 124: it ran until the test ended it
    # A busy client can go well over a second between reports. Use the
    # actual intervals starting with the report containing the first load.
    local elapsed=0 rate=0
    stream_ms() {
        grep -a 'State stream: [0-9]* states came' "$1" | awk '
            /in all [1-9]/ && sub(/^.*were taken in /, "") { ms += $1 }
            END { print ms + 0 }'
    }
    elapsed=$(stream_ms "$P")
    [ "$elapsed" -gt 0 ] && rate=$((taken * 10000 / elapsed))
    printf -v secs '%d.%03d' "$((elapsed / 1000))" "$((elapsed % 1000))"
    local why="" what="$taken states taken in $secs s ($spared let go by, $jumps jumps, $again with ticks run again, $keys keys); ticks that differed: host $differH, player $differP; told of it: $lines lines"
    case $mode in
        clean|rejoin)
            [ "$rate" -lt "${MINRATE:-50}" ] && why="the player took only $((rate / 10)).$((rate % 10)) states a second"
            [ -z "$why" ] && [ $((differH + differP)) -ne 0 ] && why="a tick the player worked out was not the host's";;
        once)
            [ "$spoiled" -eq 0 ] && why="the player never spoiled its game"
            [ -z "$why" ] && [ "$rate" -lt "${MINRATE:-50}" ] && why="the player took only $((rate / 10)).$((rate % 10)) states a second"
            [ -z "$why" ] && [ "$differH" -gt 12 ] && why="the player stayed different for $differH ticks";;
        every)
            [ "$spoiled" -lt 3 ] && why="the player spoiled its game only $spoiled times"
            [ -z "$why" ] && [ "$rate" -lt "${MINRATE:-50}" ] && why="the player took only $((rate / 10)).$((rate % 10)) states a second"
            [ -z "$why" ] && [ "$differH" -gt $((spoiled * 12)) ] && why="the player stayed different for $differH ticks after $spoiled spoils";;
        behind)
            [ "$jumps" -lt 1 ] && why="the player never jumped to the host's state"
            [ -z "$why" ] && [ "$taken" -lt $((SECS * ${MINRATE:-50} / 25)) ] && why="only $taken states were taken";;
        off)
            [ "$fed" -ne 0 -o "$taken" -ne 0 ] && why="states were streamed though the host was told not to"
            [ -z "$why" ] && [ "$lines" -ne 0 ] && why="the match was not in sync";;
    esac
    if [ "$mode" = rejoin ]; then
        local first="$T/first/out.txt" prior count ms firstSeconds=$SECS
        if [ -n "$firstjob" ]; then firstSeconds=$((SECS + stagger)); fi
        still_playing() {
            # A large map can take most of the test to load. Check the
            # timestamp of the last applied update against process lifetime.
            LC_ALL=C awk -v end="$2" '
                /State stream: [0-9]+ states came and [1-9][0-9]* were taken/ { last = $1 + 0 }
                END { exit !(last > 0 && last >= end - 5) }' "$1"
        }
        prior=$(grep -a 'State stream: [0-9]* states came' "$first" | tail -1)
        count=$(num "$prior" 'taken, [0-9]* late,')
        ms=$(stream_ms "$first")
        what="$what; before reconnect: ${count:-0} states in $ms ms"
        # A dropped client can sit at the title screen until timeout.
        # Its short, healthy burst before the drop cannot pass this test.
        if [[ $g == duke && $OTHERS -gt 0 ]] && ! LC_ALL=C awk '
            /PLAYER left$/ { left++; watching = 1; next }
            /State stream:/ { watching = 0 }
            watching && /^sound started: (41|69) / { death = 1 }
            END { exit !(left == 1 && !death) }' "$T/other1/out.txt"; then
            why="observer expected one departure without a Duke death sound"
        elif grep -aiqE 'Disconnected from the host|Lost connection to (the )?server|server stopped responding' "$first" "$P"; then
            why="the client lost its connection during a session"
        elif [ "$(cat "$T/first/status" 2>/dev/null)" != "exit 124" ] || [ "$fed" -lt 2 ] ||
             ! still_playing "$first" "$firstSeconds" || ! still_playing "$P" "$SECS"; then
            why="both sessions must run to completion and receive states"
        elif [ "$ms" -le 0 ] || [ $((${count:-0} * 10000 / ms)) -lt "${MINRATE:-50}" ]; then
            why="the first session received too few states"
        elif grep -aqiE "$SYNCRE|State stream: .*(could not be used|never answered|[1-9][0-9]* bad|[1-9][0-9]* ticks (of players )?differed)" "$first" "$H" "$P"; then
            why="a peer diverged or rejected a state during the two sessions"
        fi
    fi
    [ -z "$why" ] && [ $mode != off ] && [ "$fed" -lt 1 ] && why="the host never fed the player"
    [ -z "$why" ] && [ $mode != off ] && [ "$lines" -ne 0 ] && why="a player was told it was out of sync"
    [ -z "$why" ] && [ $mode != off ] && [ "$repairs" -ne 0 ] && why="the host repaired a player it was feeding"
    [ -z "$why" ] && [ "$bad" -ne 0 ] && why="a state could not be used ($bad)"
    [ -z "$why" ] && [ "$(cat "$T/host/status" 2>/dev/null)" != "exit 124" ] && why="the host left before the end"
    [ -z "$why" ] && [ "$status" != "exit 124" ] && why="the player left before the end ($status)"
    # A long prediction window on admission used to play Duke's knuckle
    # animation before the first authoritative Fury player script update.
    if [ -z "$why" ] && [ "$g" = ionfury ] && grep -aqE 'Invalid sound #(33|208|215)([^0-9]|$)' "$T"/*/out.txt; then
        why="Duke's hand animation ran in Fury"
    fi
    # All peers can agree even when a sector effector deletes a live player.
    # The first errors can be in that player's local view script.
    if [[ -z $why && $g == ionfury ]]; then
        if [[ ${FURY_PIT:-0} == 1 ]] && ! grep -aiqE 'Joined .*pit\.map' "$P"; then
            why="the player did not join the SE 102 test room"
        elif grep -aEq 'Invalid sector (-1|4096)([^0-9]|$)' "$T"/*/out.txt; then
            why="a Fury script referenced an invalid sector"
        fi
    fi
    if [[ -z $why && ${#swmap[@]} -gt 0 ]]; then
        if ! grep -aq 'Crossplay: Duke AI running' "$H"; then
            why="SW did not run Duke actors"
        elif ! grep -aq "using Duke level music .* for $SW_DUKE_LEVEL\.MAP" "$P" ||
            grep -aqE "Can't find CD track 0!|could not play Duke level music" "$P"; then
            why="the late joiner did not start the Duke level soundtrack"
        fi
    fi
    # The others: fed, nothing differing on them, all there to the end.
    local o otherBad=0 otherDiffer=0 otherFed=0
    for i in $(seq 1 "$OTHERS"); do
        if [[ -z $why && -n ${OTHER_KEYS:-} && ! -s $T/other$i/keys.txt ]]; then
            why="no scripted inputs from player OTHER$i"
        fi
        o=$(grep -aciE "$SYNCRE" "$T/other$i/out.txt"); otherDiffer=$((otherDiffer + o))
        o=$(num "$(grep -a 'State stream: [0-9]* states came' "$T/other$i/out.txt" | tail -1)" 'taken, [0-9]* late,')
        [ "${o:-0}" -ge $((SECS * 2)) ] && otherFed=$((otherFed + 1))
        [ "$(cat "$T/other$i/status" 2>/dev/null)" != "exit 124" ] && otherBad=$((otherBad + 1))
    done
    if [ "$OTHERS" -gt 0 ]; then
        what="$what; others: $otherFed of ${OTHERS} fed, $otherDiffer lines"
        [ -z "$why" ] && [ $mode != off ] && [ "$otherFed" -ne "${OTHERS}" ] && why="another player was not fed"
        [ -z "$why" ] && [ "$otherDiffer" -ne 0 ] && why="another player was told it was out of sync"
        [ -z "$why" ] && [ "$otherBad" -ne 0 ] && why="another player left before the end"
    fi
    if [ -n "$why" ]; then echo "FAIL $g $mode: $why; $what ($T)"; fail=1
    else echo "PASS $g $mode: $what ($T)"; fi
}

for g in $games; do
    for m in $modes; do
        run $g $m
    done
done
exit $fail
