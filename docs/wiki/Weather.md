# Weather

## Fetching

The *Weather* section of the mission form (new mission, or **Edit**, then **Go to Flight Planning**) has two buttons. The [map](Missions-and-Lifecycle.md#the-map-of-the-flight) next to it shows the forecast along the route. Both save the mission first, then get the weather for the departure, arrival and alternate:

- **Fetch X-Plane Weather**: the weather that X-Plane flies in, for its time.
- **Fetch Real-World Weather**: the real METARs and TAFs of now from aviationweather.gov, whatever X-Plane is set to.

For *Fetch X-Plane Weather*, where it comes from depends on X-Plane:

| X-Plane | METAR | TAF |
|---|---|---|
| Not running, or it does not answer (no flight loaded), with a weather file within 2 hours of the departure time | X-Plane's file nearest the departure time | aviationweather.gov when that file is within an hour of now, else none |
| Not running, or it does not answer, and no such file | Latest, from the [aviationweather.gov Data API](https://aviationweather.gov/data/api/) | Same |
| Connected, real weather of now | X-Plane's own file | aviationweather.gov |
| Connected, real weather of another time (the simulator's clock was changed) | X-Plane's file of that time | None: the ones online are for now |
| Connected, preset or manual weather | None. The simulator's wind, visibility, cloud, temperature and QNH are shown instead, marked `[X-PLANE WEATHER SETTING]` | None |

You do not have to connect first: *Fetch X-Plane Weather* looks for X-Plane for up to 2.5 seconds, and stays connected when it answers. Without an answer (X-Plane closed, or still at its menu with no flight loaded) it reads X-Plane's downloaded weather files for the mission's departure time; only when there is none near that time does it use the latest weather online. The status bar says which.

While X-Plane is connected, *Fetch X-Plane Weather* never uses the METARs online. Many small airports publish no reports: one near the aircraft gets the simulator's weather around it, marked as such; any other stays empty, and the status bar names it with the nearest airport of your directory that has a report (up to 50 NM). After a change of the simulator's clock, X-Plane needs about a minute to download the reports of that time. Until then fetching reports that there are none yet, and the mission keeps its previous weather. Fetch again after changing the clock: the briefing does not change by itself.

### The Weather section of the form

![The Weather section](../images/dialog-mission-weather.png)

| Line | Shows |
|---|---|
| Source | Where the weather is from, the time it is for, and when it was fetched. |
| Airports | For each airport the flight category, the wind, and the runway for that wind with its head- and crosswind. Under it, what the TAF says for the time you are there. |
| Hazards | Storms and turbulence on the planned path: how far from the departure, near which waypoint, and at what altitude. |
| Cruise Level | The level with the least headwind and the fewest hazards for the direction of flight (odd levels eastbound, even westbound), within 6,000 ft of the planned one. The planned level stays unless another is better by 5 kt or more. |

Hazards and the cruise level need X-Plane's forecast files, see [below](#along-the-route). After a change of the route they are for the wrong one: the section then asks you to fetch the weather again. The recommended level is advice, the mission keeps the planned one.

### Time and age

The weather is stored with the mission together with the time it was fetched. That fetch time and its age are shown everywhere the weather appears:

| Where | Example |
|---|---|
| State line above the briefing (age refreshed every minute; hover for the full date) | `WX: 08:05Z, 12 MIN AGO` |
| Briefing sheet, *Runways & Weather* header (age at the time the sheet is issued) | `WX FETCHED 2026-12-15 08:05Z (12 MIN AGO)` |
| The same, with weather from X-Plane | `WX FETCHED 2026-12-15 20:32Z (JUST NOW) FROM X-PLANE REAL WEATHER, 15 DEC 2026 11:45Z` |
| Raw teletype / copied text | `WX FETCH     : FETCHED 2026-12-15 08:05Z (12 MIN AGO)` |
| Operations Board, selected mission | `fetched 2026-12-15 08:05Z, 12 min ago` |
| Status bar after a fetch | `WEATHER UPDATED FOR VA-2612-001 AT 08:05Z (3 STATIONS).` |
| Briefing state line tooltip | `Weather fetched 2026-12-15 08:05Z, 12 min ago.` |

**In plain words**: rest the mouse on the airports in the weather section of the [mission form](Missions-and-Lifecycle.md#planning-in-the-mission-form) to read the METARs and TAFs without the code, for example *Wind from the southwest (240°), 12 knots with gusts of 22; visibility 3,000 metres; light rain*. The Live Flight tab and *Nearest Airports* show it below the report, and the tablet has a button for it. The remarks (RMK) are not translated.

Each station also shows when its METAR was observed (`OBS 07:50Z` under the station on the sheet, `[OBS 07:50Z]` in the text version), which can be older than the fetch.

Weather fetched more than **90 minutes** ago is marked **STALE** (state line, sheet header, Operations Board): fetch again before release.

Fetching from aviationweather.gov needs an internet connection. If the service is unreachable the mission keeps its previous weather and a warning explains why. Fetching weather never withdraws a signed release.

## What is shown

The *Runways & Weather* section of the briefing shows, per airport:

- the raw METAR and TAF,
- what the TAF says for the planned times, see [below](#the-forecast-for-your-arrival),
- wind (`250/12G22KT`, `VRB03KT`), visibility, ceiling, temperature, dew point and QNH,
- the **flight category**, coloured on the sheet:

| Category | Ceiling | Visibility |
|---|---|---|
| VFR | above 3000 ft | above 5 SM |
| MVFR | 1000–3000 ft | 3–5 SM |
| IFR | 500–999 ft | 1–3 SM |
| LIFR | below 500 ft | below 1 SM |

## The forecast for your arrival

A METAR tells you the weather of now; you land hours later. So the program reads the TAF for the time you need each airport: the departure at the ETD, the arrival at the ETA, the alternate at the ETA and the flight there. The briefing, the mission form and the tablet show it in one line:

`AT ETA 19:30Z  VFR, 240/12KT, 9999, CEILING 4500 FT; TEMPO IFR, 240/12KT, 3000 M, CEILING 1200 FT, -SHRA`

- **TEMPO** and **PROB** groups within an hour of the time are shown after the main forecast. TEMPO and PROB40 count for the planning, PROB30 does not.
- While the weather changes (**BECMG**), the worse of the two counts.
- When the METAR is more than 90 minutes older than the time you need it for, the alerts about low clouds and visibility use the TAF. They are then called *FORECAST ...*.
- **ALTERNATE NEEDED**: without an alternate, when the TAF has a ceiling below 2,000 ft or less than 3 SM within an hour of the arrival. This is close to what most rules ask for; check your own.
- **FORECAST CROSSWIND** and **FORECAST TAILWIND**: the planned runway does not suit the wind of the TAF, with the runway that fits better. Runways, speeds and distances themselves use the METAR.

A TAF that does not cover the time, or that cannot be read, changes nothing: the METAR counts.

## What the weather changes

- **Runway choice**: with *Auto* runways and known wind, the runway with the most headwind is chosen. See [Runways](Runways.md).
- **Wind components**: head/tailwind and crosswind on the planned runways, checked against the aircraft's limits.
- **Takeoff performance**: the calculation uses the METAR temperature and QNH instead of standard atmosphere. See [Fuel and performance](Fuel-and-Performance.md).
- **Flight time and fuel**: the wind along the route, see below.
- **Alerts**: storms and turbulence on the route, LIFR at departure or arrival, IMC at the arrival without an alternate, crosswind or tailwind over the limit, variable wind that could exceed the crosswind limit.

Gusts are used for the crosswind check: a 15 kt wind gusting 25 is checked at 25 kt.

## Along the route

When X-Plane has downloaded its real weather, fetching the weather also reads its forecast along the planned route and keeps a short summary with the mission: the average head- or tailwind and the temperature at each altitude, and the stretches with storms or turbulence. It does not need a connection to the simulator, only its folder. The files must be for a time within three hours of now, or of the simulator's clock when its weather follows it.

- The wind at the cruise level is counted in the flight time and the trip fuel. A flight time that you enter yourself is left alone. Without an attached flight plan the program assumes a usual level for the distance and the aircraft.
- The briefing has a line for it: `FL350: HEADWIND 42 KT, -54 °C (ISA +3)`.
- **STORMS ON THE ROUTE** appears when storm clouds reach the flight path on 10 % of the area or more, **TURBULENCE ON THE ROUTE** for moderate or severe turbulence within 2,000 ft of it. Turbulence is read every 1,000 ft from FL100 to FL450. The flight path is the climb, the cruise and the descent, from the aircraft file or with usual rates.
- A change of the route makes the summary invalid until the weather is fetched again.

## Weather charts

**Weather Charts...** on the Mission Briefing tab (or a right-click on a mission) opens a set of charts for the route, drawn from the same forecast. They are apart from the briefing: nothing of them is printed with it.

![Significant weather](../images/dialog-weather-charts.png)

| Chart | What it shows |
|---|---|
| Route | The planned route on a plain map, with the alternate. |
| Significant Weather | Storm clouds (wavy line), moderate or severe turbulence within 2,000 ft of the cruise level (black dashes) and cloud between 0 and -20 °C, where ice is likely (blue dashes). |
| Wind & Temperature | Wind barbs and temperatures. It starts at the level closest to the cruise; choose another one above the chart. |
| Vertical Profile | The route from the side, with wind, temperature, clouds and the planned climb and descent. |

![Wind and temperature](../images/dialog-weather-wind.png)

![Vertical profile](../images/dialog-weather-profile.png)

- The numbers of an area stand for its top and base in hundreds of feet: `370` over `330` is FL370 to FL330. *FRQ CB* is a storm area with many cells, *OCNL* and *ISOL* have fewer.
- Wind barbs point to where the wind comes from: half a line is 5 kt, a line 10 kt, a flag 50 kt.
- Small areas of ice or turbulence away from the route are left out. Storms never are.
- Hold the mouse over a place for its values.
- **Print...** and **Export PDF...** give a landscape page for each chart, with the wind at the cruise level and the levels below and above it.

X-Plane has the forecast for about now only. When the departure is at another time, every chart says in red **NOT FOR THE TIME OF THIS FLIGHT**. Without forecast files the charts show the route and say that there is no forecast; that does not mean good weather.

The iPad has the route from the side under **Side view**. For live in-flight hazard monitoring and cockpit alerts while flying in X-Plane, see [Cockpit plugin & Weather Watch](Cockpit-Plugin-and-Weather-Watch.md).
