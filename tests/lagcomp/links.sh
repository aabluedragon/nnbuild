# Shared by the moving-target fixtures. The shooter's normal link stays
# independent of a pause in the target's incoming updates.
lagcomp_start_links() {
    local relay="$ROOT/tests/sw/udp_delay.py"
    python3 "$relay" $((port + 3)) "$port" "$DELAY" $((SECS + 30)) "${LOSS:-0}" "${JITTER:-0}" > "$T/relay.txt" 2>&1 &
    links=("$!")
    target_port=$port
    if [[ -n ${TARGET_STALL:-} ]]; then
        target_port=$((port + 4))
        UDP_RETURN_STALL="$TARGET_STALL" python3 "$relay" "$target_port" "$port" 10 $((SECS + 30)) 0 0 > "$T/target-relay.txt" 2>&1 &
        links+=("$!")
    fi
}

lagcomp_finish_links() {
    kill "${links[@]}" 2>/dev/null || true
    wait "${links[@]}" 2>/dev/null || true
    if [[ -n ${TARGET_STALL:-} && $mode == on ]]; then
        python3 "$HERE/skipped.py" "$T" || exit 1
    fi
}
