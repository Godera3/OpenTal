#!/bin/bash
# testing/bench.sh - OpenTal baseline benchmarks
#
# Runs each test position through the UCI protocol:
#   uci -> setoption name UseBook value false -> isready ->
#   position <fen|startpos> -> go movetime <ms> -> quit (delayed)
# and extracts from engine output: max search depth reached, nps at max
# depth, peak nps, node count and wall time per position.
#
# `quit` is sent through a fifo only after movetime elapses: writing the
# whole command stream straight into the pipe makes the engine abort the
# search the instant it checks stdin, so the measured search is a fraction
# of movetime. With the delayed feeder the search runs its full allocation.
#
# Usage: ./bench.sh [engine=./opental] [movetime_ms=5000]
#
# Example per-position output:
#   startpos        mt=5000 depth=14 nps@depth=1,260,590 peak_nps=1,328,000 nodes=2,364,276 wall=3.02s
set -u

ENGINE="${1:-./opental}"
MOVETIME="${2:-5000}"

if [ ! -x "$ENGINE" ]; then
    echo "error: engine not executable: $ENGINE" >&2
    exit 1
fi

# name<TAB>FEN
POSITIONS=(
    "startpos	r1bqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"
    "kiwipete	r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w kq - 0 1"
    "queen_pseudo_sack	rq3rk1/ppp2ppp/1bnpb3/3N2B1/3NP3/7P/PPPQ1PP1/2KR3R w - - 7 14"
    "exchange_sack	4r1k1/r1q2ppp/ppp2n2/4P3/5Rb1/1N1BQ3/PPP3PP/R5K1 w - - 1 17"
    "pawn_center	r1bq1r1k/b1p1npp1/p2p3p/1p6/3PP3/1B2NN2/PP3PPP/R2Q1RK1 w - - 1 16"
    "midgame_black	r3r1k1/2p2ppp/p1p1bn2/8/1q2P3/2NPQN2/PPP3PP/R4RK1 b - - 2 15"
    "both_queens_prise	3q2k1/pb3p1p/4pbp1/2r5/PpN2N2/1P2P2P/5PP1/Q2R2K1 b - - 4 26"
)

run_one() {
    local name="$1" fen="$2"
    local fifo="/tmp/ot-bench-$$-$$.fifo"
    fifo="/tmp/ot-bench-$$.fifo"
    mkfifo "$fifo" 2>/dev/null || return 2

    local pos
    if [ "$name" = "startpos" ]; then pos="position startpos"; else pos="position fen $fen"; fi

    # Feeder: handshake + go, then quit after the search allocation elapses.
    (
        printf 'uci\nsetoption name UseBook value false\nisready\n%s\ngo movetime %s\n' "$pos" "$MOVETIME"
        sleep "$(( MOVETIME / 1000 + 2 ))"
        printf 'quit\n'
    ) > "$fifo" 2>/dev/null &
    local feeder=$!

    local start end wall out rc
    start=$(date +%s.%N)
    out=$("$ENGINE" < "$fifo" 2>&1); rc=$?
    end=$(date +%s.%N)
    wall=$(awk -v s="$start" -v e="$end" 'BEGIN{printf "%.2f", e-s}')

    wait "$feeder" 2>/dev/null
    rm -f "$fifo"

    if [ "$rc" -ne 0 ]; then
        printf '%-22s ERROR rc=%s\n' "$name" "$rc"
        return 0
    fi

    local max_depth nps_at_depth peak_nps nodes search_time
    # Deepest *completed* iteration: last full 'info depth N time T nodes N nps N' line.
    local last_full
    last_full=$(printf '%s\n' "$out" | grep -E 'info depth [0-9]+ time' | tail -1)
    max_depth=$(printf '%s\n' "$last_full" | grep -oE 'depth [0-9]+' | awk '{print $2}')
    max_depth="${max_depth:-0}"
    search_time=$(printf '%s\n' "$last_full" | grep -oE 'time [0-9]+' | awk '{print $2}')
    search_time="${search_time:-0}"
    nps_at_depth=$(printf '%s\n' "$last_full" | grep -oE 'nps [0-9]+' | awk '{print $2}')
    nps_at_depth="${nps_at_depth:-0}"
    nodes=$(printf '%s\n' "$last_full" | grep -oE 'nodes [0-9]+' | awk '{print $2}')
    nodes="${nodes:-0}"

    peak_nps=$(printf '%s\n' "$out" | grep -oE 'nps [0-9]+' | awk '{print $2}' | sort -n | tail -1)
    peak_nps="${peak_nps:-0}"

    printf '%-22s mt=%s depth=%-3s time=%ss nps@depth=%s peak_nps=%s nodes=%s wall=%ss\n' \
        "$name" "$MOVETIME" "$max_depth" "$search_time" "$nps_at_depth" "$peak_nps" "$nodes" "$wall"
}

echo "OpenTal baseline benchmark"
echo "engine: $ENGINE  movetime: ${MOVETIME}ms  UseBook: false"
echo "--------------------------------------------------------------------------------"
printf '%-22s %s\n' 'position' 'mt=ms depth time=s nps@depth peak_nps nodes wall=s'
echo "--------------------------------------------------------------------------------"

total_nodes=0
total_wall=0
for entry in "${POSITIONS[@]}"; do
    name="${entry%%$'\t'*}"
    fen="${entry#*$'\t'}"
    run_one "$name" "$fen" || true
done | {
    # Drain per-position lines while accumulating totals.
    total_nodes=0; total_wall=0
    while IFS= read -r line; do
        printf '%s\n' "$line"
        case "$line" in
            ERROR*) ;;
            *)  n=$(printf '%s\n' "$line" | grep -oE 'nodes=[0-9]+' | grep -oE '[0-9]+')
                w=$(printf '%s\n' "$line" | grep -oE 'wall=[0-9.]+' | grep -oE '[0-9.]+')
                [ -n "$n" ] && total_nodes=$((total_nodes + n))
                [ -n "$w" ] && total_wall=$(awk -v a="$total_wall" -v b="$w" 'BEGIN{printf "%.2f", a+b}')
                ;;
        esac
    done
    echo "--------------------------------------------------------------------------------"
    printf '%-22s %s\n' "TOTAL" "mt=${MOVETIME}ms nodes=$total_nodes wall=${total_wall}s"
    echo "--------------------------------------------------------------------------------"
    echo "Metrics taken from each 'info depth N time T nodes N nps N ...' line:"
    echo "  depth = deepest completed iteration, nps@depth = nps at that iteration,"
    echo "  peak_nps = max nps over all iterations of the position."
}
