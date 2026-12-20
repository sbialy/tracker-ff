# Sourced by tables_sim.sh (section 17, rows of the restart and TBL 0 leak) and by TABLES_ONLY=restart (the Tracker+ and Mini bridge sims: the synth part
# peek of the IMX sim is the same "fx34play partauto"). Needs check, $BIN, $WORK, $KEEP of tables_sim.sh
# a new note on the same track puts the send back (the synth part held it: 2.1.0), TBL 0 on a later note must not leave it on past Stop.
# restartpoll NAME "setup" PEEK: Play, PEEK every 60 ms 40 times with the "table run" line of each, Stop, 6 more. $WORK/NAME.vals: "ROW VALUE" per poll
# (VALUE: the value the part applies for a synth part, the fourth FX rank value of the player for a sample track). Table 1: Tic 96 (two steps per
# row), Len 4, Loop, row 1 holds Reverb Send 100 in column 1, the other rows have no FX. Notes on steps 0 and 5, the second one restarts the table
restartpoll() {
    local sd="$WORK/$1"; rm -rf "$sd" "$WORK/$1.poke" "$WORK/$1.poke.out"
    local pk=""; for _ in $(seq 40); do pk="$pk wait 60; poke $3; table run;"; done
    pk="$pk tap Play;"; for _ in $(seq 6); do pk="$pk wait 60; poke $3; table run;"; done
    UISHOT_POKE="$WORK/$1.poke" ASAN_OPTIONS=detect_leaks=0:halt_on_error=0 "$BIN" "$sd" "wait 500; tempo 120; $2 audio 1; tap Play; $pk wait 200" >"$WORK/$1.stdout" 2>"$WORK/$1.err"
    grep '^tablerun' "$WORK/$1.stdout" | sed -n 's/^tablerun mask [0-9a-f]* 0:\([0-9]*\)\/\([0-9]*\).*/\1 \2/p' >"$WORK/$1.rows"
    grep -E '^(partauto|player)' "$WORK/$1.poke.out" | sed -n 's/.* rev \[[^]]*\] = \([-0-9.]*\).*/\1/p;/^player/s/.* val [0-9]*,[0-9]*,[0-9]*,\([0-9]*\) .*/\1/p' >"$WORK/$1.v"
    paste -d' ' "$WORK/$1.rows" "$WORK/$1.v" >"$WORK/$1.vals"; cp "$WORK/$1.vals" "$KEEP/$1.vals" 2>/dev/null
}
# first poll in row 0 after a later row (the restart of the second note), and the value one row later
rowzero() { awk '$2 >= 1 { seen = 1 } seen && $2 == 0 && $1 == 1 { print $3; exit }' "$WORK/$1.vals"; }
rowone2() { awk '$2 >= 1 { seen = 1 } seen && $2 == 0 && $1 == 1 { z = 1 } z && $2 == 1 { print $3; exit }' "$WORK/$1.vals"; }
TR="table 1 96 1 4; table fx 1 1 0 32 100;"
restartpoll rsyn "instr 64; $TR table bind 64 1; setstep 0 0 60 64 0 0 0 0; setstep 0 5 60 64 0 0 0 0;" "fx34play partauto 0"
restartpoll rsmp "sampletone 0; instr 0; $TR table bind 0 1; setstep 0 0 60 0 0 0 0 0; setstep 0 5 60 0 0 0 0 0;" "fx34play player 0"
check "synth part, Reverb Send raised in row 1: a new note restarts the table and the send is back at the patch value in row 0 (part applies $(rowzero rsyn))" "$([ "$(rowzero rsyn)" = 0.00 ] && echo ok || echo "row 0 after the restart: $(rowzero rsyn)")"
check "synth part, Reverb Send: row 1 of the new pass raises it again (part applies $(rowone2 rsyn))" "$([ "$(rowone2 rsyn)" = 100.00 ] && echo ok || echo "row 1 after the restart: $(rowone2 rsyn)")"
check "sample track (control), Reverb Send: row 0 of the restarted table has the send released ($(rowzero rsmp))" "$([ "$(rowzero rsmp)" = 0 ] && echo ok || echo "row 0 after the restart: $(rowzero rsmp)")"
check "sample track (control), Reverb Send: row 1 of the new pass raises it again ($(rowone2 rsmp))" "$([ "$(rowone2 rsmp)" = 100 ] && echo ok || echo "row 1 after the restart: $(rowone2 rsmp)")"
check "synth part, Reverb Send: Stop puts it back ($(tail -1 "$WORK/rsyn.vals" | cut -d' ' -f3))" "$([ "$(tail -1 "$WORK/rsyn.vals" | cut -d' ' -f3)" = 0.00 ] && echo ok || tail -2 "$WORK/rsyn.vals" | tr '\n' ' ')"
# TBL 0 on a later note (id 53, value 0 in the step's FX 1) ends the table without a restore flag: the send must not stay on, also not past Stop
restartpoll tsyn "instr 64; $TR table bind 64 1; setstep 0 0 60 64 0 0 0 0; setstep 0 5 60 64 53 0 0 0;" "fx34play partauto 0"
restartpoll tsmp "sampletone 0; instr 0; $TR table bind 0 1; setstep 0 0 60 0 0 0 0 0; setstep 0 5 60 0 53 0 0 0;" "fx34play player 0"
check "synth part, TBL 0 on a later note: the table is over and the send is back at the patch value (last poll $(tail -1 "$WORK/tsyn.vals"))" "$([ "$(tail -1 "$WORK/tsyn.vals" | cut -d' ' -f1)" = 0 ] && [ "$(tail -1 "$WORK/tsyn.vals" | cut -d' ' -f3)" = 0.00 ] && echo ok || tail -3 "$WORK/tsyn.vals" | tr '\n' ' ')"
check "synth part, TBL 0 on a later note: the send is off while the note after TBL 0 plays (poll 12: $(sed -n 12p "$WORK/tsyn.vals"))" "$([ "$(sed -n 12p "$WORK/tsyn.vals" | cut -d' ' -f3)" = 0.00 ] && echo ok || sed -n 10,13p "$WORK/tsyn.vals" | tr '\n' ' ')"
check "sample track (control), TBL 0 on a later note: the send is off after the note ($(sed -n 12p "$WORK/tsmp.vals"))" "$([ "$(sed -n 12p "$WORK/tsmp.vals" | cut -d' ' -f3)" = 0 ] && echo ok || sed -n 10,13p "$WORK/tsmp.vals" | tr '\n' ' ')"

