<h1 align="center">Pilot Assist</h1>

<p align="center">
  A <a href="https://github.com/tinkerglass-org/tinkerglass">tinkerglass</a> mod for DJI Goggles 3.<br>
  Where your drone fell, which way to turn your antennas, and a map that works without internet.
</p>

<p align="center">
  <a href="CHANGELOG.md">Changelog</a> &nbsp;·&nbsp;
  <a href="https://t.me/mjsvyat_fpv"><b>Telegram</b></a> &nbsp;·&nbsp;
  <a href="mailto:mjsvyat@gmail.com">mjsvyat@gmail.com</a>
</p>

![The antenna hint over live video](docs/img/antenna-live.jpg)

> [!WARNING]
> **Alpha.** The antenna arrows, the map and the column have been tried outdoors, on one pair of goggles, with the drone on
> the ground. Nothing has been tried in flight yet, and Sky Trail is an untested **beta**. It only shows things: it never controls the drone. Keep your usual OSD and your own judgement.

## What it does

- **Crash Marker.** When the link is lost, or the drone hits something or is disarmed in the air, the last position is
  saved with a search zone that allows for speed, course and height. A double tap opens the goggles' cameras (Real View)
  and shows a column of light where it lies. If the drone is still powered and heard, its GPS is averaged and the marker
  moves to the better place.
- **Antenna Guide.** Soft green arrows at the edges: left, right, up, down. They come when the signal is weak and another
  direction was better, and go when you face the right way. A small percentage stands above DJI's Mbps.
- **Offline Map.** Streets and terrain around you, downloaded by the goggles over your phone's hotspot. You type the
  password with the joystick; no PC is needed.
- **Sky Trail (beta)**: a line in the air where the drone has flown. **Not tested in flight**, off by default. It may be drawn
  in the wrong place or show up when it should not.
- **GPS switch.** With it off, the mod neither reads, shows nor saves coordinates. It changes nothing on the drone.

The menu is in English or Russian, as your goggles are.

![The menu on the goggles](docs/img/menu.jpg)

| The column through the lens of the goggles | Crash Marker and Sky Trail over video, simulated flight |
|:-:|:-:|
| ![Column](docs/img/column-lens.jpg) | ![Marker](docs/img/marker.jpg) |

<sub>Coordinates and Russian words are taken out of the pictures.</sub>

## Where it stands

| Feature | Tested | State |
|---|:-:|---|
| Antenna Guide, left and right | ✅ outdoors | works |
| Offline Map over an iPhone hotspot | ✅ outdoors | works; Android not tried |
| Column in Real View, for a spot marked by hand | ✅ outdoors | works; 0.4.0 was some 3 to 5 m off, 0.4.1 should be closer |
| Reading the drone's GPS from the OSD | ✅ outdoors | works, 18 satellites |
| Antenna Guide, up and down | 🟡 partly | shows; its accuracy is not measured yet |
| The column's corrections in 0.4.1 | 🟡 on a recording | not tried outdoors yet |
| Together with 19 other mods | 🟡 on the goggles, no drone | see [below](#with-other-mods) |
| Crash Marker after a real crash | ❌ not yet | simulated flights only |
| **Sky Trail (beta)** | ❌ not yet | simulated flights only |

**Next:** crash marker in flight · No-GPS Mode (a rough position from tilt, heading, time and barometer) · Sky Trail out of beta
· Ghost (a 3D silhouette that repeats your last flight).

## What you need

- DJI Goggles 3 with firmware **01.00.1600** and tinkerglass. Do not update the goggles to 01.00.1700.
- DJI O4 or O4 Pro and Betaflight.
- For Crash Marker and Sky Trail: a GPS on the drone, and these in Betaflight's **OSD** tab: GPS latitude, GPS longitude,
  Altitude, Numerical heading, Pitch angle, Roll angle, and better also GPS speed.
- Antenna Guide and Offline Map work without a GPS on the drone.

## Install

The mod catalogue is, for now, only in tinkerglass's development version. The normal app at tinkerglass.org does not have
it yet.

1. Open **https://dev.tinkerglass.org/app/** in Chrome or Edge and connect the goggles.
2. Turn on **Developer mode → Show and install untrusted mods**. Pilot Assist has not been reviewed by tinkerglass.
3. Choose **Pilot Assist** and **Network**, which it needs. Mods from the older app are replaced or removed by this
   install, so look through the list before you confirm.
4. **Try** runs it until the goggles restart and leaves your installation as it is. **Install** keeps it, together with the
   development version of tinkerglass.
5. On the goggles: More → tinkerglass → Mods → **Pilot Assist** → On. It is off again after every restart of the goggles.

## Finding the drone on foot

1. Double tap the goggles: the cameras open, and the column stands where the drone fell.
2. The head sensor does not know north. Walk some 10 m straight on, looking ahead, and the mod works it out; keep walking
   and it corrects itself. Or: Crash → **Set North**, looking north by a phone's compass.
3. From 8 m on, the direction means nothing any more, because both GPS are a few metres off. The column fades and the text
   says: look around.

## Good to know

- DJI's AR features do not work while it draws. Real View does, it opens about a second later.
- Everything stays on the goggles. The one exception is the map download, which you start: the map servers
  (OpenFreeMap, AWS Open Data) get to know the area. The full list is under `capabilities` in [mod.json](mod.json).
- If its drawing crashes, the video and DJI's OSD go on; it starts again by itself.

## With other mods

Installed and run together with 0.4.2 on the goggles, in groups, without a drone: Analog, Background, Sounds, Aircraft List,
OSD Fonts, PC Display, Screencast, Themes, Quality of Life, Real View Wide, Look Up, Snow, Locale, Backpack, BF Configurator, AirDrop,
OverLap, Whoop Gates and HUD. All of them started and stayed healthy.

- **HUD, OverLap, Whoop Gates, PC Display** draw on the same overlay layer (GFX1), and only one mod at a time can. Pilot Assist
  takes it only while it has something to show. If another mod has it, the menu says **Layer in use**, crash markers are still
  saved, and it draws once the layer is free. HUD holds the layer from the start: switch HUD off and on again while Pilot
  Assist draws, then HUD uses its other way of drawing and you see both.
- **Real View Wide**: the column follows its wider view. This is calculated and has not been tried with the cameras open. When
  you let the drone's picture fill the view, no column is drawn.
- **Mods that use Wi-Fi** (AirDrop, Screencast, Backpack and others): stop them before you download a map.
- OpenOFDM has not been tried together.

## Build and test

Needs [tinkerglass](https://github.com/tinkerglass-org/tinkerglass), Node 24, pnpm and the Android NDK r27d.

```sh
git clone https://github.com/tinkerglass-org/tinkerglass
git clone https://github.com/mjsvyat/tinkerglass-mod-pilot-assist tinkerglass/mods-external/mjsvyat_pilot_assist
cd tinkerglass && pnpm install
./tg dev pack --dir=mods-external/mjsvyat_pilot_assist
```

The calculations are plain C and run on a PC: `sh test/run.sh test` (made-up flights with a known truth; needs
`assets/stat.tgf` in `$OUT`), `node test/words.mjs` (the translation).

## Feedback

Tell me what goes wrong, best with the log (`tg logs --mod=mjsvyat_pilot_assist`): [issues](https://github.com/mjsvyat/tinkerglass-mod-pilot-assist/issues),
[Telegram](https://t.me/mjsvyat_fpv) or [mjsvyat@gmail.com](mailto:mjsvyat@gmail.com). Please cover your coordinates in pictures and videos.

## Thanks and licence

AGPL-3.0-or-later, see [LICENSE](LICENSE). It stands on the work of tinkerglass, Whoop Gates, OverLap, HUD and Model Finder;
[NOTICE](NOTICE) says what came from where. Map © OpenMapTiles © OpenStreetMap contributors.
Not affiliated with or endorsed by DJI or Betaflight.
