# what test/host/run.sh runs in Linux
D=$(mktemp -d); cp -r "$1/." $D/; mkdir -p $D/run/mod $D/d $D/data/tinkerglass/log $D/data/tinkerglass/config; cd $D/run/mod
export TG_ROOT=$D TG_RUN_DIR=$D/run/mod TG_DATA_DIR=$D/d TG_CONFIG_FILE=$D/data/tinkerglass/config/mjsvyat_pilot_assist.conf
X=$D/bin; chmod +x $X/*
if [ "$2" = 4 ]; then
layer() { grep -E "value|detail" status; ls ar.stopped arhome.off 2>&1 | sed 's/^/   /'; }
echo "-- nothing to show: DJI's AR service is left alone"; $X/pilotd toggle & sleep 2; layer
echo "-- another mod has the layer and has stopped the service: a flight, the markers go on"; touch ar.stopped other; $X/sender 9 0; sleep 1; layer; sleep 4; echo "markers: $(cat $D/d/marks.txt | wc -l)"
echo "-- the other one leaves the layer, the service stays off: ours shows"; rm other; sleep 6; layer
echo "-- a double tap: the service is started for Real View, and is off again after it"; $X/sender view & s=$!; sleep 4; layer; wait $s; sleep 4; layer
echo "-- now it starts the service under us: we stop it, and it is ours to start"; rm ar.stopped; sleep 6; layer
echo "-- another mod came on the layer: at the end we wait for it a little"; touch other; $X/pilotd toggle; sleep 1; rm other; sleep 1; layer
echo "-- a hint, then nothing for 30 s: the service runs again"; rm -f $D/d/marks.txt; $X/pilotd toggle & sleep 1; $X/sender 9 0; sleep 6; layer; rm -f $D/d/marks.txt; sleep 20; layer; sleep 15; layer; $X/pilotd toggle; sleep 1
cat $D/data/tinkerglass/log/*; cd /; rm -r "$D"; exit
fi
if [ "$2" = 3 ]; then
echo "-- a place marked by hand, Real View open, north set by hand: the trial is written down"
echo "1 1 4 1798000000 511289000 714300000 0 0 0 0 0 0 5" > $D/d/marks.txt; echo "12.0 $(cat /proc/sys/kernel/random/boot_id)" > north.txt; touch view.open; $X/pilotd toggle & sleep 9; $X/pilotd toggle; sleep 1
cat $D/d/column.csv; ls $D/d; cat $D/data/tinkerglass/log/*; cd /; rm -r "$D"; exit
fi
if [ "$2" = 2 ]; then
echo "-- GPS off: a flight, the link is lost: no marker"; echo gps=0 > $TG_CONFIG_FILE; $X/pilotd toggle & sleep 1; $X/sender 6 0; grep -E "value|detail" status; sleep 5; echo "markers: $(cat $D/d/marks.txt 2>/dev/null | wc -l)"
echo "-- GPS on again without a restart: a marker"; echo gps=1 > $TG_CONFIG_FILE; $X/sender 6 0; sleep 6; echo "markers: $(cat $D/d/marks.txt | wc -l)"; $X/pilotd toggle; sleep 1
echo "-- Antenna Guide off: nothing drawn, no head sensor"; echo trail_on=0 > $TG_CONFIG_FILE; $X/pilotd toggle & sleep 1; $X/sender signal 5; $X/pilotd toggle; sleep 1
echo "-- on: the head goes round, weak signal"; printf 'trail_on=0\nant_on=1\n' > $TG_CONFIG_FILE; $X/pilotd toggle & sleep 1; $X/sender signal 40; for p in $(pidof pilotd); do cut -d" " -f14,15 /proc/$p/stat; done; $X/pilotd toggle; sleep 1
echo "-- on, but it is weak only below 20: nothing"; printf 'trail_on=0\nant_on=1\nant_level=20\n' > $TG_CONFIG_FILE; $X/pilotd toggle & sleep 1; $X/sender signal 8; $X/pilotd toggle; sleep 1
cat $D/data/tinkerglass/log/*; cd /; rm -r "$D"; exit
fi
$X/pilotd toggle & sleep 1; grep value status
$X/sender 9 0; sleep 1; echo "-- picture gone 1 s, markers:"; cat $D/d/marks.txt 2>/dev/null; sleep 4
echo "-- 5 s, markers:"; cat $D/d/marks.txt; grep value status
echo "-- the drawing process falls over"; touch crash; sleep 4; echo "markers after it:"; cat $D/d/marks.txt
$X/sender 4 20 & s=$!; sleep 3; grep value status; for p in $(pidof pilotd); do grep -E 'VmHWM' /proc/$p/status; done; wait $s
echo "-- Real View, with the trial column"; echo room_test=1 > $TG_CONFIG_FILE; $X/sender view & s=$!; sleep 7; grep value status; ls arhome.off 2>&1; wait $s; sleep 4; ls arhome.off; rm $TG_CONFIG_FILE; $X/sender 2 20; sleep 1; grep value status
echo "-- the drawing process falls over with Real View open, then the mod is switched off"; $X/sender view & s=$!; sleep 1; kill -SEGV $(pgrep -P $(pidof pilotd | tr ' ' '\n' | sort -n | head -1)); sleep 5; grep value status; wait $s; sleep 3
echo "-- toggle again: stops"; $X/pilotd toggle; sleep 1; pidof pilotd || echo "none left"; echo "left in run/: $(ls)"
echo "-- switched on while Real View is open, after a run that was killed"; touch view.open arhome.off; echo room_test=1 > $TG_CONFIG_FILE; $X/pilotd toggle & sleep 3; grep value status; ls arhome.off 2>&1; $X/pilotd toggle; sleep 1; echo "left in run/: $(ls)"
echo "-- the way to the drone: Real View open, no north, then set by hand"; rm -f $TG_CONFIG_FILE arhome.off; touch view.open; $X/pilotd toggle & sleep 4; grep detail status; echo "12.0 $(cat /proc/sys/kernel/random/boot_id)" > north.txt; sleep 14; $X/pilotd toggle; sleep 1
cat $D/data/tinkerglass/log/*; cd /; rm -r "$D"
