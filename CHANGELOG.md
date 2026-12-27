# Changelog

## 0.4.2 - 2026-12-27

Gets along with the other popular mods.

- Installs with Network 0.4.0 and later. 0.4.1 asked for Network 0.3 and was refused by the catalogue, which offers 0.4.0.
- The overlay layer is taken only while there is something to show and is given back 30 seconds later. Before, it was held all the time and HUD, OverLap, Whoop Gates and PC Display could not draw.
- When another mod has the layer, Pilot Assist no longer quits without a word: it says "Layer in use", goes on saving crash markers and draws as soon as the layer is free.
- Real View opens again when another mod has left DJI's AR service switched off.
- With Real View Wide, the column is drawn for its wider view (calculated, not tried on the goggles yet).
- Without a drone, Antenna Guide no longer shows 0% for ever.

## 0.4.1 - 2026-12-27

From a video through the lens of the goggles, where the drone and the column are both seen.

- While you stand, the goggles' GPS holds one place, and that place can be metres off. A spot marked by hand there now moves along when the GPS corrects itself with your first steps. If the correction points just where you walk, it cannot be told from your steps and nothing moves.
- A new north from your walk turns the column slowly instead of in one jump. The first steps after standing, and the last 15 m to the marker, are not used for it any more.
- Sky Trail is marked as a beta and is off by default. It starts only once the drone is faster than anybody walks, so a drone that is carried draws no line.

## 0.4.0 - 2026-12-27

From the first walk outdoors, with everything recorded.

- The head sensor's yaw may creep. North is now corrected again and again while you walk, and how fast it creeps is learned. How much it really creeps is not settled yet.
- The column glides between two GPS fixes instead of jumping once a second, and fades out within 8 m, where its direction means nothing.
- A drone that lies there and is still heard moves its marker to the mean of its GPS.
- Before arming, Betaflight shows the height over the sea. It was taken for a flight at 315 m and left a false marker when the drone was carried and switched off.
- No marker text over an open menu.

## 0.3.3

- Antenna Guide: arrows up and down; a small percentage above the Mbps instead of a line of text.

## 0.3.0 - 0.3.2

- Antenna Guide, from the levels of both antennas. The menu by features. The map over the phone's hotspot, all on the goggles. The GPS switch.

## 0.1.0 - 0.2.1

- Crash Marker, the column in Real View, Sky Trail, Offline Map, English and Russian.
