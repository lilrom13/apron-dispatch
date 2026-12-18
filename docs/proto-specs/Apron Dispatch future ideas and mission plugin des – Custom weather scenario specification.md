# Custom weather scenario specification

Dec 17, 2026 · @romain margheriti

A mission can bring its own weather instead of X-Plane's real weather. The mission author describes the conditions, for example an icy runway in Alaska with a gusting crosswind at the limit of the aircraft, and when the mission starts the cockpit plugin gives that weather to X-Plane. The briefing, the takeoff and landing figures, the map and the weather watch then use the same scenario, and everything says where its weather comes from. Nothing in it has been built yet.

## Scope and decisions

**Decided:**

- Real weather stays the default. A custom scenario is a choice made per mission.
- Every weather value the pilot sees says where it comes from: X-Plane's real weather, the mission scenario, or another source.

**Proposed, open to change:** everything else in this tab, in particular the presets, the fields of a scenario and every number.

**Not part of this work:** weather that changes during the flight on a schedule (a front arriving at a set time), shared or downloadable scenarios, scoring. A scenario is built so that a timeline can be added later.

## Why

Missions are tied to the real weather, or to whatever X-Plane gives when real weather is off. Neither lets an author set up a particular situation: a landing at the crosswind limit, a contaminated runway, an approach to minimums, a cold soak, turbulence on the way down. Real crews train for these in the simulator with set weather; a mission should be able to do the same.

It also answers a question that came up on 17 December: which weather is the pilot looking at. With a scenario, the app knows exactly what X-Plane flies, because it wrote it.

## How the parts work together

The app decides, the plugin applies. The scenario lives in the mission, in the app.

| Part | Does | Does not |
| --- | --- | --- |
| Apron Dispatch | Keeps the scenario with the mission; builds the briefing, the weather reports, the performance figures, the map and the weather watch from it | Talk to X-Plane's weather directly |
| Plugin | Receives the scenario with the mission and hands it to X-Plane when the mission starts | Invent or change weather |
| X-Plane | Flies in the weather it was given, blended between the points | |

When a mission starts:

1. The plugin sets the date and time, the aircraft position, payload, fuel and centre of gravity, as it does today.
2. Instead of switching X-Plane to real weather, it sends the scenario: weather at the airports, weather points along the route, and the runway condition.
3. It asks X-Plane to apply it at once, not over the next minute or two.
4. It tells the app that the scenario is in place. The app compares what X-Plane reports at the aircraft with the scenario and says so if they differ.

## Starting point in the code

| Where | What is there |
| --- | --- |
| `plugin/src/PluginMain.cpp` | Mission set-up: time and date, position, payload, fuel, centre of gravity. `enableLiveWeather()` sets `sim/weather/region/change_mode` to 7, real weather. This is the step a scenario replaces. |
| `plugin/CMakeLists.txt` | Built against SDK 4.0 (`XPLM400`). The weather functions below need 4.2 (`XPLM410`, `XPLM420`). X-Plane 12.4.5 has them. |
| `plugin/src/Protocol.*`, `src/services/PluginLinkServer.*` | The messages between app and plugin. `aircraft_config` carries the mission set-up today; the scenario would travel with it. |
| `src/domain/Models.h`, `Mission` | `departureSurface` and `arrivalSurface` ("dry", "wet" or a condition of the aircraft file) already feed the takeoff and landing figures. `weather` holds the briefing. |
| `src/services/XPlaneWeatherReader`, `XPlaneForecastReader` | Read X-Plane's downloaded reports and forecast files. With a scenario they are not used for that mission. |

## What a scenario holds

One scenario per mission. All values in the units pilots use; the plugin converts.

**At each airport** (departure, arrival, alternate; each one optional):

| Field | Example (Alaska) |
| --- | --- |
| Wind direction, speed, gust | 250° / 25 kt gusting 40 |
| Visibility | 1/2 SM |
| Weather | Snow, moderate |
| Cloud layers (up to 3): cover, base, type | OVC 400 ft, stratus |
| Temperature, dewpoint | −15 °C / −17 °C |
| QNH | 991 hPa |
| Runway condition | Icy |

**Along the route** (optional), at points the author places or at every N NM:

| Field | Note |
| --- | --- |
| Winds aloft, up to 13 layers | Direction, speed, gust, shear |
| Turbulence per wind layer | Light, moderate or severe; see the open checks for the scale |
| Cloud layers, up to 3 | Cover, base, top, type including CB |
| Temperatures aloft, up to 13 levels | Or one temperature offset from ISA |
| Radius and top of each point | X-Plane's defaults are 30 NM and 10,000 ft |

**For the whole area:** snow on the ground (0 to 100 %), and how much the weather varies from place to place.

**Presets** fill a scenario that the author then adjusts: for example *Icy runway, gusting crosswind*, *CAT I minimums*, *Moderate turbulence in the descent*, *Cold soak*, *Thunderstorms near the arrival*. A preset should take the aircraft's limits from the aircraft file where it can, such as its demonstrated crosswind.

## What the app does with it

- **Mission form:** a choice of *Real weather* or *Custom scenario*, then the preset and the fields above. The runway surface for departure and arrival follows the scenario's runway condition.
- **Briefing:** the airport reports are written as METARs from the scenario, marked as scenario weather, not real. *Fetch Weather* does not overwrite them.
- **Performance:** takeoff and landing figures use the scenario's wind, temperature, QNH and runway condition, with the contaminated runway figures of the aircraft file where it has them.
- **Alerts:** the existing ones (crosswind, LIFR, icing and so on) work from the scenario.
- **Live map:** the forecast layers are replaced by the scenario. The caption says *mission scenario*.
- **Weather watch:** during the flight it judges the scenario instead of the forecast files. Since the scenario does not change, it mainly confirms that the pilot meets what was briefed.

## Cockpit plugin

### X-Plane SDK functions

| Function | Use |
| --- | --- |
| `XPLMBeginWeatherUpdate`, `XPLMEndWeatherUpdate(isIncremental, updateImmediately)` | One batch for the whole scenario. Not incremental, so an older scenario is cleared; immediate, so the weather is there before the flight starts. |
| `XPLMSetWeatherAtAirport(icao, info)` | Departure, arrival, alternate. Replaces X-Plane's downloaded report for that airport instead of being one more sample. |
| `XPLMSetWeatherAtLocation(lat, lon, elevation, info)` | The points along the route. |
| `XPLMEraseWeatherAtAirport`, `XPLMEraseWeatherAtLocation` | When the mission ends or is cancelled. |
| `XPLMGetWeatherAtLocation` | To check what X-Plane made of the scenario. |
| `sim/weather/region/runway_friction` | Dry 0, wet 1–3, puddles 4–6, snowy 7–9, icy 10–12, snowy and icy 13–15. |
| `sim/weather/region/snow_cover` | Snow on the ground, 0 to 1. |

Laminar marks the weather functions as experimental: the API should stay, but how X-Plane uses the data may change between versions. They are called from the flight loop before the flight, never every frame.

### Behaviour

- The scenario is applied once, at mission start, before the engines are started. Changes take one to two minutes unless they are applied immediately, which would be a visible jump in flight.
- When the mission ends, the plugin erases its weather, sets the runway back to dry and returns X-Plane to real weather if that is what the pilot had before.
- If X-Plane refuses or the functions are missing (an older X-Plane), the mission does not start with a scenario; the plugin says why.

## Messages between app and plugin

The scenario travels with the mission set-up that `aircraft_config` already carries, as a new block. The plugin answers `mission_started` as today, with one more field: whether the weather was applied.

## When something goes wrong

| Case | What happens |
| --- | --- |
| X-Plane older than 12.4, no weather functions | The mission can still be flown in real weather; the app says the scenario was not applied |
| Pilot turns real weather back on during the flight | The app notices (`weather_source` is no longer 3, plugin) and says the scenario is no longer flown |
| App closed during the flight | The scenario stays in X-Plane until the mission ends or X-Plane restarts |
| Mission cancelled | The plugin erases its weather and the runway condition |

## Tests

Automatic tests, without X-Plane:

| Case | Expected |
| --- | --- |
| Alaska preset | Briefing METAR shows 25G40KT, 1/2SM, SN, OVC004, M15/M17, Q0991 |
| Scenario with an icy arrival runway | Landing figures use the icy figures of the aircraft file, or say that it has none |
| Crosswind above the aircraft's limit | The existing crosswind alert appears |
| Fetch Weather on a mission with a scenario | The scenario is kept |
| Mission saved and opened again | The same scenario |

By hand in X-Plane: the weather at the airport matches the scenario (wind, visibility, cloud, temperature, QNH); the runway is icy and braking is poor; turbulence is felt where it was set and not elsewhere; ending the mission brings the real weather back.

**Done when** the Alaska mission flies as briefed, and a mission in real weather is unchanged.

## Build order

1. The checks below, in X-Plane, with a small test version of the plugin. Nothing else is built before they are answered.
2. The scenario in the mission, its presets and the mission form.
3. Briefing, performance and alerts from the scenario.
4. The plugin applies and erases it.
5. Live map and weather watch.

## Open checks

To be answered in the simulator first, about half an hour:

- **Runway condition:** `runway_friction` is a value for the region. It probably makes every runway nearby icy, not only the arrival. Is that acceptable, or does it need to follow the aircraft?
- **Real weather:** does X-Plane have to leave real weather to fly a scenario, or does it blend the scenario with the downloaded weather? What does `weather_source` say once a plugin has set weather?
- **Turbulence scale:** the SDK calls the turbulence of a wind layer a ratio and gives no range, while X-Plane's turbulence datarefs are documented as 0 to 10. On 17 December those datarefs read 0.035 while the aircraft went from −0.1 to 2.2 g, so the documented scale cannot be trusted. Set known values and measure what the aircraft feels before choosing what light, moderate and severe mean.
- **Precipitation:** a scenario sets a rate at ground level. Does X-Plane draw snow or rain from the temperature, and does it put it on the windshield?
- **Points along the route:** how far apart can they be before X-Plane fills the gaps with something else?
