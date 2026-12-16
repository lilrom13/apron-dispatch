# Changelog

## 2.5.0-rc.1 (2026-12-16)

### New

- **Airline profile and crew**: name your airline, with its own code and callsign, and keep a list of your pilots with licence, base and notes. The name is in the window and on the briefing, the code starts the mission and release codes, the mission form offers the crew, and the briefing prints their licence numbers. A new data file starts with the *Sample Virtual Airline*.
- **Aircraft files**: performance tables (takeoff, climb, cruise, descent, holding) for any aircraft type, in a file that you add with *Airline > Add Aircraft File*. They give the fuel plan, the takeoff data on the briefing and its alerts. An example and a guide to make your own are included.
- **The release names its aircraft file** with revision and checksum, and the program warns when that file has changed after signing.
- **Takeoff and landing on the real runway**: with an aircraft file, wind, slope and a wet or snow-covered surface are counted. The briefing shows the highest takeoff weight and what limits it, the landing speeds and distance, the runway length to plan with, and the climb with one engine. The mission form has a surface for each runway, taken from the METAR unless you choose one.
- **Performance window**: an analysis of every runway at both airports, a comparison of cruise levels, range with the current load, the equal time point and the point of safe return, all for conditions you can change.
- **Live Flight & WX Map** tab: follows the flight in X-Plane (no plugin) on an OpenStreetMap map, with the planned route, flown track, telemetry, METARs along the route and the live weather radar 120 NM around the aircraft. Takeoff can set the mission In Flight, and the recorded times prefill the post-flight form.
- **Rain and cloud forecast along the whole route**, from the files X-Plane downloads for its real weather, drawn striped beyond the live radar.
- **Weather layers for the whole world** from the same files: rain, cloud cover (low, middle, high), cloud tops and bases, storm clouds (CB), turbulence from FL100 to FL450, visibility, and wind and temperature from the surface to FL530. Also shown, with a note, when the simulator is on preset weather.
- **Weather along the route**: *Fetch Weather* takes the wind at the cruise level from the same files and counts it in the flight time and the fuel. The briefing warns of storms and turbulence in the climb, the cruise and the descent, the performance window compares cruise levels with the wind of each, and a new side view shows clouds, icing, storms, turbulence and wind by altitude, on the PC and the iPad.
- **Schedule and crew checks**: alerts for an aircraft or a pilot in two places at once, for an aircraft that is not where the mission starts, for expired licences and medicals, and for too few recent landings. A release asks again when the weather is old or missing.
- **Week view** of the fleet on the Operations Board, and *Add Next Leg* to go on from where a mission ends.
- **Airline logo** at the top of the briefing.
- **Undo and redo** for missions, aircraft and airports. A deleted mission comes back with its signature and its flown track.
- **Runway diagram** on the briefing: the runways of both airports with the planned direction and the wind. The printed release has the mission code and page numbers on every page, and a heading is never left alone at the bottom of a page.
- **Flight replay**: the track of a flight followed in X-Plane is saved with its post-flight record and can be played back from the logbook.
- **Passengers** from earlier missions are offered while you type a name, with their weight, baggage and notes. Lists can be imported from a CSV file.
- **SimBrief import**: *Mission > Import from SimBrief* starts a mission from the latest flight plan of a pilot: route, runways, level, time, aircraft and alternate. The fuel and weights of that plan are put in the notes, to compare them with the plan made here.
- **Airport weather from X-Plane**: while X-Plane is connected, *Fetch Weather*, the live map and the iPad view use its METARs for the simulator's time, including past days, or its own weather when real weather is off. The briefing names the source.
- **iPad view**: the app can serve its live map and weather as a web page for an iPad, tablet or phone on the same Wi-Fi, opened with a QR code. It also has the flight plan with the takeoff and landing data, and a notes pad to type or write on. It cannot change anything on the PC, is protected by an access code, and is off until you start it.
- **Automatic runways**: airports without runways get them from OurAirports in the background, at startup for the existing directory and whenever an airport is added. Runways already present are never overwritten; *Airports > Download Runways for Every Airport* refreshes everything on demand.

- **Program icon** for the window, the taskbar and the iPad's Home Screen.
- **Log file** for problem reports: *Help > Open Log Folder*. It stays on your PC.

### Changed

- **Simpler window**: every command is in the menus (File, Mission, Airports, Airline, Live Flight, View). The toolbar only starts a mission, the tabs keep the few buttons they need, and a right-click on a mission shows its commands. `Ctrl+1` to `Ctrl+8` go to the tabs.
- A pre-release shows its full version (2.5.0-rc.1) under **Help → About** and in the log file, and the program file has version details in Windows.
- The sample fleet and the sample `.lnmperf` file have an invented light jet, which matches the example aircraft file.
- **No tables of real aircraft come with the program.** Without an aircraft file, the fuel plan uses the Little Navmap profile or an estimate, and the briefing has no takeoff speeds.
- The default captain moved from the settings to the airline profile.
- **Faster and lighter**: saving a mission takes 5 ms instead of 37 ms with 10 missions, and 60 ms instead of 342 ms with 400. The map uses about a third less processor time, and all weather layers together about 28 MB less memory.
- Airport types are written as *Medium airport* instead of `medium_airport`.
- The weather fetch is timestamped everywhere it is shown: fetch time and age on the briefing state line (refreshed every minute), the briefing sheet and text, the Operations Board and the *Fetch Weather* tooltip; METAR observation time per station; weather older than 90 minutes is marked stale.

### Fixed

- The flight time of aircraft slower than 120 kt was worked out for 120 kt.
- On hot days at high airports, where the takeoff chart stops at a lower temperature, the field length of that lower temperature was shown. This is now reported as outside the chart.
- *Fetch Weather* for a second mission stopped the one still running for the first.
- On flights longer than about 500 NM the beginning of the flown track disappeared from the map.
- Map tiles on the iPad could fail although they were just being downloaded.
- An inspection that falls due during the flight now raises an alert, not only one that is already overdue.
- After a weather fetch the status bar message was replaced by an empty note.
- The briefing had a sideways scroll bar with nothing to scroll to.

### Developer

- The data file format is one list of fields per record (`DataFileFormat.cpp`), used both to write and to read. Files of earlier versions load unchanged.
- The briefing, the mission calculations, the mission dialog and the live tab are split into one function per section or step.
- New tests feed damaged files and packets to every reader, and a CI job runs all tests with the address and undefined-behaviour sanitizers (`-DAPRON_SANITIZE=ON`).
- Tabs only update while they are visible.
- The Windows and Linux builds need OpenJPEG 2.

## 2.5.0-alpha.1 (2026-12-15)

First test build.

### New

- **Weather**: METAR and TAF for departure, arrival and alternate (aviationweather.gov), flight categories, wind/visibility/ceiling on the briefing, weather alerts.
- **Runways**: OurAirports runway database (download or file, cached locally), runway editor per airport, planned runway per mission (manual, from the Little Navmap plan, best wind or longest), head- and crosswind components, crosswind and tailwind limits per aircraft.
- **Takeoff on real conditions**: METAR temperature and QNH (ISA fallback) on the planned runway, takeoff weight from weight and balance, explicit out-of-chart alert.
- **Weight and balance**: BOW, load stations, fuel arm, CG envelope; zero-fuel, ramp, takeoff and landing weight checks with CG; passenger body weights.
- **Post-flight**: actual block and flight times, fuel out/in, landings, actual crew; completes the mission.
- **Pilot logbook** tab with totals per pilot and CSV export.
- **Maintenance** tab: airframe hours and cycles from completed flights, inspections by hours, cycles or days, due-soon and overdue alerts.
- **Dispatch settings**: dispatcher name and licence, station ID, default captain.
- Command-line options `--data-file` and `--screenshots`.

### Changed

- Mission lifecycle is enforced: only valid status moves, dispatcher required to brief or release, Completed only through post-flight, signed releases withdrawn when the plan changes.
- Little Navmap airports are only saved with the mission that uses them; their planned runways are kept.
- The operations board shows alert and maintenance counts and the selected mission's weather and alerts.
- Interface text size is remembered.

### Fixed

- Mission codes could be duplicated.
- The selection jumped to the first row after every save.
- Unnamed passenger rows were counted in baggage totals.
- Daily backups could be pruned together with restore safety copies.
- A damaged data file could be overwritten with sample data.
- The online airport lookup could show results of an earlier search.
- Several dialogs dropped fields they did not show when saving (sign-off, weather, post-flight).

### Developer

- Code split into domain, services, app, printing and UI libraries.
- Qt Test suites for domain, services, controller and UI (offscreen).
- Build scripts for Windows (`scripts/build.ps1`, with packaging and smoke test) and Linux/macOS (`scripts/build.sh`).
- GitHub Actions: CI on Windows and Linux, release workflow on version tags.
