<p align="center">
  <img src="docs/images/logo.png" alt="Apron Dispatch logo" width="180">
</p>

<h1 align="center">Apron Dispatch</h1>

<p align="center"><b>Flight dispatch, mission briefing and live weather map for your own virtual airline in X-Plane 12</b></p>

For Windows and Linux. It plans charter, cargo and owner flights, on its own or together with Little Navmap and SimBrief, then checks runways, weather, weight and balance, fuel and maintenance. It prints a dispatch release and keeps a pilot logbook and airframe hours from the actual times you record after each flight.

Built with C++20, Qt 6 Widgets and CMake, in a classic Win32 operations-terminal look.

> **For flight simulation only.** Apron Dispatch is not certified software. Never use it for real-world flight planning or operations.

![Mission briefing](docs/images/03-mission-briefing.png)

![Live flight and weather map](docs/images/04-live-flight-wx-map.png)

## Features

| Area | What it does |
|---|---|
| **Your airline** | Name, code and callsign of your airline, and a crew list with licences. They appear on the briefings, the mission codes and the mission form. |
| **Missions** | Draft → Scheduled → Briefed → Released → In Flight → Completed lifecycle, with Cancelled. Signed releases are withdrawn automatically when the plan changes. Mission codes are unique. |
| **Planning** | One [mission form](docs/wiki/Missions-and-Lifecycle.md#planning-in-the-mission-form) in two steps, first the flight, then its weather and route next to a map: type an airport and pick it, open the flight in Little Navmap or SimBrief already filled in, and take the finished plan back. |
| **Weather** | METAR and TAF for departure, arrival and alternate: X-Plane's own, for the simulator's time, or the real ones of now from aviationweather.gov. The form shows the runway for the wind, the storms and turbulence on the route, and the best cruise level. |
| **Runways & parking** | Fills in runways automatically from the OurAirports list (or from a local file) and imports airport parking stands from X-Plane `apt.dat`. Takes the runway from the Little Navmap plan, picks the best-wind runway, or lets you choose one. Shows head- and crosswind and checks crosswind/tailwind limits per aircraft. |
| **Live map** | Follows the flight in X-Plane 12 on OpenStreetMap: route, track, parking stands, telemetry, METARs, live weather radar around the aircraft and world-wide forecast layers: rain, cloud cover, tops and bases, storm clouds, turbulence, visibility, wind and temperature by altitude. |
| **Weather charts** | Route map, SIGWX-style significant weather (storms, turbulence, icing), wind and temperature at any level, and vertical route profile with print and PDF export. Cruise wind counts in flight time and fuel, and the briefing warns of route hazards. |
| **Cockpit plugin & Weather Watch** | Optional X-Plane 12 [cockpit plugin](docs/wiki/Cockpit-Plugin-and-Weather-Watch.md) installed from *File → Settings*: mission selector, pre-flight gate checks, payload/fuel/CG loading, in-flight timeline, and live enroute Weather Watch alerts with cockpit chimes and selectable voice readouts. |
| **iPad view** | Shows the live map, the weather, the flight plan and a notes pad in the browser of an iPad, tablet or phone on the same Wi-Fi. It cannot change anything on the PC, and needs an access code. |
| **Takeoff performance** | Takeoff field length and V-speeds from the actual METAR temperature and QNH (ISA when no weather), on the planned runway, for any aircraft with an [aircraft file](docs/wiki/Aircraft-Files.md). |
| **Weight & balance** | BOW, load stations, fuel arm and CG envelope per aircraft. Checks zero-fuel, ramp, takeoff and **landing** weight plus CG at each condition. |
| **Fuel** | Trip, taxi, contingency, alternate and reserve fuel from the tables of an aircraft file, or an estimate for the aircraft category, marked as one. Completed flights tell the real burn of each aircraft and offer to correct the plan with it. |
| **Performance window** | Every runway of both airports, cruise levels with their wind, range, equal time point and point of safe return, for conditions you can change. |
| **Schedule** | Week view of the fleet, the next leg of a trip with one command, and alerts when an aircraft or a pilot is in two places at once or a licence runs out. |
| **Post-flight** | Off-block, takeoff, landing and on-block times, fuel out/in, landings and actual crew — entered manually or recorded automatically on arrival shutdown in X-Plane. Completes the mission. |
| **Logbook** | Per-pilot logbook with block and flight totals, filters and CSV export. Flights followed in X-Plane can be replayed on the map and have a debrief: late or early, fuel and time per phase, landing rate and speeds against the plan. |
| **Maintenance** | Airframe hours and cycles from completed flights. Inspections by hours, cycles or calendar days, with due-soon and overdue alerts. |
| **Briefing sheet** | Dispatch form or raw teletype with your logo and a diagram of the runways and the wind, print and PDF export, dispatcher and PIC sign-off block. |
| **Data** | One JSON file with automatic daily backups, corrupt-file recovery, undo and redo, schema migration and manual backup/restore. |

![Flight planning in the mission form](docs/images/dialog-mission-planning.png)

*Flight planning, on the plain grid that needs no internet. The wind in it is made up.*

| Wind at FL340 | Cloud cover | Turbulence |
|---|---|---|
| ![Wind layer](docs/images/live-wind.png) | ![Cloud cover layer](docs/images/live-cloud-cover.png) | ![Turbulence layer](docs/images/live-turbulence.png) |
| **Weather charts** | **On the iPad** | **Replay of a flight** |
| ![Significant weather chart](docs/images/dialog-weather-charts.png) | ![iPad view](docs/images/ipad-view.png) | ![Replay](docs/images/dialog-replay.png) |

More screenshots and a full user guide: **[documentation](docs/wiki/Home.md)**.

## Download

Get Apron Dispatch from the [Releases](../../releases) page. For Windows 10 and 11 there are two files with the same program:

- `ApronDispatch-<version>-setup.exe` installs it for you, with an entry in the Start menu and an uninstaller. No administrator is needed.
- `ApronDispatch-<version>-win64.zip` runs without installing: unzip it anywhere and start `ApronDispatch.exe`.

Windows may warn about an unknown publisher, because the program is not signed: *More info*, then *Run anyway*.

On Linux, take `ApronDispatch-<version>-linux-x86_64.tar.gz`, unpack it and start the `.AppImage` in it: Qt is inside, nothing to install. The X-Plane plugin is next to it, in `Resources/plugins/ApronDispatch`: copy that folder into X-Plane's `Resources/plugins/`.

[Getting started](docs/wiki/Getting-Started.md) goes through the installation, the settings and a first mission.

## Build from source

Windows, with [MSYS2](https://www.msys2.org) installed in `C:\msys64`:

```powershell
C:\msys64\usr\bin\pacman.exe -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-openjpeg2
```

```powershell
.\scripts\build.ps1
```

```powershell
.\scripts\build.ps1 -Package
```

Linux or macOS (Qt 6.7 or newer, CMake, Ninja, a C++20 compiler):

```bash
scripts/build.sh
```

See [Building](docs/wiki/Building.md) for every option, the tests and the release process.

## Project layout

```
src/domain     pure calculations and models (Qt Core only)
src/services   JSON storage, weather, X-Plane link, map tiles, runway database, airport API, Little Navmap parsers
src/app        DispatchController (mission lifecycle, rules) and Qt item models
src/printing   briefing sheet (QTextDocument)
src/ui         Qt Widgets windows, tabs and dialogs
tests          Qt Test suites (domain, services, controller, UI) and smoke tests
scripts        build and packaging scripts
plugin         the X-Plane 12 cockpit plugin (no Qt)
aircraft-types an example aircraft file with invented numbers
docs/wiki      user and developer documentation
```

The layers and their rules are described in [Architecture](docs/wiki/Architecture.md). Ideas for later are collected on the [Ideas](docs/wiki/Ideas.md) page.

## Data sources

- Flight plans, only when you plan or import one there: [SimBrief](https://www.simbrief.com).
- Weather: [aviationweather.gov Data API](https://aviationweather.gov/data/api/) (NOAA).
- Runways: [OurAirports](https://ourairports.com/data/) `runways.csv` (public domain).
- Map: © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright) (ODbL).
- Live flight, radar, METARs and forecast on the map: your own X-Plane 12 installation.
- Airport lookup: [AirportsAPI](https://airportsapi.com).
- Flight plans: [Little Navmap](https://albar965.github.io/littlenavmap.html) `.lnmpln` files.

## License

Copyright (C) 2026 Apron Dispatch. Free software under the [GNU General Public License, version 3](LICENSE): you may use, study, share and change it. If you pass on a changed version, its source code must be available under the same license. There is no warranty.

Your own missions, briefings and aircraft files are yours; the license covers the program only. The packages contain Qt and other libraries under their own licenses, listed with their texts in the `licenses` folder.
