#!/bin/bash
# Build the demonstration railway in a real game without a window, and check that its trains run.
# Usage: smoke_test.sh <openttd binary>
set -e
BIN="$1"
DIR="$(mktemp -d)"
mkdir -p "$DIR/scripts"
cat > "$DIR/openttd.cfg" <<C
[misc]
language = english.lng
[game_creation]
map_x = 7
map_y = 7
starting_year = 1980
[difficulty]
max_no_competitors = 1
competitors_interval = 0
terrain_type = 0
quantity_sea_lakes = 0
number_towns = 1
disasters = false
vehicle_breakdowns = 0
infinite_money = true
[economy]
inflation = false
larger_towns = 0
initial_city_size = 2
[gui]
autosave_interval = 0
C
printf 'script con.txt\nschedule on-next-calendar-month scripts/d.scr\n' > "$DIR/scripts/game_start.scr"
printf 'layer_demo\nschedule on-next-calendar-month scripts/m.scr\n' > "$DIR/scripts/d.scr"
printf 'getdate\nlayer_status\nschedule on-next-calendar-month scripts/m.scr\n' > "$DIR/scripts/m.scr"
cd "$DIR"
"$BIN" -x -c "$DIR/openttd.cfg" -vnull:ticks=60000 -snull -mnull -g -G 5 > log.txt 2>&1 || { cat log.txt; exit 1; }
LOG="$(find "$DIR" -name con.txt | head -1)"
[ -n "$LOG" ] || { echo "No console log"; cat log.txt; exit 1; }
grep "Built with" "$LOG"
tail -20 "$LOG"
grep -q "Built with 0 errors" "$LOG"
grep -qE "^Train [0-9]+ at [0-9x]+ height -?[0-9]+ speed [0-9]+ order [1-9]" "$LOG"
! grep -qE "CRASHED|LOST" "$LOG"
echo "Smoke test passed"
