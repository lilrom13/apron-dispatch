# Weather watch specification

Dec 17, 2026 · @romain margheriti

During a flight, Apron Dispatch looks for weather that will be on the flight path when the aircraft gets there, and an X-Plane plugin tells the pilot in the cockpit when something significant has changed. This tab holds everything needed to build it. Nothing in it has been built yet, except the weather recorder.

## Scope and decisions

**Decided:**

- The pilot is told in the cockpit, by an X-Plane plugin with its own window. A message in the desktop app or on a tablet is not enough.
- Only significant changes raise an alert. Minor changes stay silent.
- Weather is judged where it will be when the aircraft arrives, so its movement counts: a storm drifting off the route is no problem, one drifting onto it is.

**Proposed, open to change:** every number in this tab (limits, times, distances). They are starting values, to be tuned on recorded flights, and belong in one settings structure rather than spread through the code.

**Not part of this work:** loading missions, moving the aircraft, changing the weather, scoring and shared missions. The plugin is built so that they can be added later.

## How the parts work together

The app decides, the plugin shows. All weather logic stays in the app, where it can be tested without X-Plane.

| Part | Does | Does not |
| --- | --- | --- |
| X-Plane | Downloads forecast and METAR files; sends position and live radar by UDP |  |
| Apron Dispatch | Reads the files, predicts the weather on arrival, decides on alerts, keeps their state | Draw anything in the sim |
| Plugin | Shows the window, plays the sound, sends back the pilot’s acknowledgement | Read forecasts or judge weather |

Once a minute:

1. The app works out when the aircraft reaches each point of the remaining route.
2. It moves the weather to those times and finds the hazards on the flight path.
3. It compares them with what the crew already knows.
4. If something significant is new, it sends one alert to the plugin over a local connection.
5. The plugin opens its window in the cockpit and plays a sound.
6. The pilot acknowledges, the plugin reports it, and the app stays quiet about that hazard unless it gets worse.

## Starting point in the code

The app is C++20 with Qt 6, built with CMake. Most inputs exist already.

| File | What it gives |
| --- | --- |
| `src/services/XPlaneForecastReader` | Reads the forecast files. `load()` returns the one closest to a given time; `loadField()` one layer at one altitude |
| `src/domain/RouteWeather` | `sampleRoute()` points every 10 NM, `buildRouteCrossSection()`, `summarizeRoute()`, `hazardsAlong()`, and the storm and turbulence limits |
| `src/domain/SignificantWeather` | Icing rule and hazard areas. Only on the branch `feature/weather-charts`, which on 17 December was neither on GitHub nor on `main` |
| `src/domain/FlightTracking` | `XPlaneAircraftState`, `RouteProgress` (distance flown and remaining), radar cells, `simWeatherTimeUtc()` |
| `src/domain/Models.h` | `RouteHazard`, `FlightPath::altitudeAt()`, `RouteForecast`, `WeatherBriefing` |
| `src/domain/MissionMetrics.cpp` | Existing ceiling, visibility and crosswind alerts |
| `src/services/XPlaneClient` | UDP link to X-Plane: position, clock, weather source, radar |
| `src/app/DispatchController` | Joins all of this; `xplaneWeatherTimeUtc()` is the time to use for weather |

Two things must change first:

- `XPlaneForecastReader` returns only the closest forecast and keeps four layers in memory. It needs the forecasts **before and after** a given time, and a cache large enough for both.
- The one-minute refresh lives in `FlightTrackerTab` and only runs while that tab is visible. The weather watch must run in the application layer, whatever tab is open.

## Weather data available

X-Plane writes its real-weather files to `Output/real weather`. File names carry the time they are valid for, in UTC.

| Data | File or source | Time | Detail |
| --- | --- | --- | --- |
| Storm clouds: base, top, cover | `cbbs-v2`, `cbtp-v2`, `cbcv-v2` | Every 3 h | 15 NM |
| Turbulence (EDR) | `turb-v2` | Every 3 h | FL100 to FL450 |
| Wind, temperature | `wind-v2`, `temp-v2` | Every 3 h | Surface to FL530, 60 NM |
| Cloud cover, base, top | `ccov`, `calt` | Every 3 h | 15 NM |
| Rain | `prcp` | Every 3 h | 60 NM |
| Visibility | `svis` | Every 3 h | Surface |
| Airport reports | `metar-*.txt` | 15 or 30 min | Per airport |
| Live radar: cloud base and top, cloud, rain | UDP message `RADR` | Continuous | 1 NM, 120 NM around the aircraft |

X-Plane keeps the forecast before and after the current time. On 16 December at 20:13Z it had the 18Z and 21Z files; for a sim time of 11:44Z on 15 December it had 09Z and 12Z. So the second forecast is between 0 and 3 hours ahead, never more.

EDR is the eddy dissipation rate, the usual measure of turbulence. CB in the code means cumulonimbus, a storm cloud.

## Detection

Put the logic in a new `src/domain/WeatherWatch` with no network, file or window code. It receives the aircraft state, route, two forecasts, airport reports, briefing and its own previous state, and returns the new state and the alerts to send.

### When it runs

- Every 60 seconds, and at once when a forecast or METAR file changes.
- From off-block to landing, for the tracked mission, while X-Plane is connected.
- Only when X-Plane’s weather source is real weather (`weather_source` = 1). Otherwise the plugin shows “Weather watch off: real weather is not in use”.
- Not while the sim is paused.
- Always with `xplaneWeatherTimeUtc()`, never the PC clock: the sim can fly in the weather of another day.

Reading the forecast files takes time. Do it on a worker thread so that the window does not freeze.

### Step 1: when the aircraft gets where

Take the route points still ahead that are reached within 60 minutes, plus the destination.

- **In cruise:** the average ground speed of the last 5 minutes.
- **In climb and descent:** the planned cruise speed corrected for the forecast headwind. The current ground speed would give arrival times that are far too late.
- **Altitude at each point:** `FlightPath::altitudeAt()`. In cruise, use the actual altitude when it differs from the plan by more than 1,000 ft.

### Step 2: how the weather moves

Call the two forecasts F0 (valid at T0) and F1 (valid at T1). Work out one speed and direction per 60 NM of route, once per forecast pair, in two independent ways:

- **By wind:** the average forecast wind from FL100 to FL180 around the point. Storms roughly follow the wind at that height.
- **By matching:** take the storm cover of F0 within 90 NM of the point and find the shift that fits F1 best. Search up to 90 NM around the shift the wind predicts, in 15 NM steps, and compare with the normalised correlation. Accept a match of 0.6 or better. Without storms in both forecasts there is no match.

Use the match when there is one, otherwise the wind.

### Step 3: the weather on arrival

For a point x reached at time t, with the movement V:

```latex
\begin{aligned}
T_0 \le t \le T_1: \quad F(x,t) &= (1-a)\,F_0\big(x - V(t-T_0)\big) + a\,F_1\big(x + V(T_1-t)\big), \qquad a = \frac{t-T_0}{T_1-T_0} \\
t > T_1: \quad F(x,t) &= F_1\big(x - V(t-T_1)\big)
\end{aligned}
```

In words: look back along the movement in the first forecast, look forward along it in the second, and mix the two by time. This lets a storm travel between the forecasts. Mixing them without V would make it fade out in one place and appear in another, without ever crossing the route between.

- Apply V to storm cover and rain. “No storm” counts as 0 in the mix; take the storm base and top from whichever forecast has the storm, or the wider range of both.
- For turbulence, wind and temperature set V to 0. They belong to the large-scale flow and do not drift like a storm.
- **Keep V switchable.** It is not yet known whether X-Plane moves storms or only blends them (see Open checks). If it only blends, V = 0 matches what the pilot will see.

### Step 4: hazards on the flight path

Check each point on the route and 10 and 20 NM to both sides. A hazard within 10 NM is on the path. One only found at 20 NM passes nearby and is shown in the app, without an alert. Join neighbouring points into one stretch, as `summarizeRoute()` does.

| Hazard | Caution | Warning | Ends below |
| --- | --- | --- | --- |
| Storm whose top reaches within 2,000 ft below the aircraft or higher | Cover 10 % | Cover 30 % | 7 % |
| Turbulence within 2,000 ft of the flight path | EDR 0.20 | EDR 0.45 | 0.17 |
| Icing: cloud cover of 50 % or more, 0 to -20 °C | 20 NM or longer | None | 10 NM |
| Destination or alternate, ceiling or visibility | Below 1,000 ft or 3 SM | Below 500 ft or 1 SM | 20 % better than the limit |
| Crosswind with gusts on the planned runway | 80 % of the aircraft limit | Above the limit | 70 % |
| Fuel at landing with the current wind | Below reserve plus contingency | Below reserve | 5 % more than the limit |

Rain alone never raises an alert. The storm, turbulence and 500 ft / 1 SM limits are those the app already uses; the others are new.

Airport reports describe the present, not the arrival. More than 60 minutes out, a worse report is shown in the app only.

### Step 5: confidence

| Confidence | When | Effect |
| --- | --- | --- |
| High | Wind and match agree, or the live radar shows rain or cloud tops where the hazard should be now | Alert |
| Medium | Wind only, no match, arrival before T1 | Alert, marked “medium” |
| Low | Wind and match differ by more than 15 kt and more than half the wind speed, or arrival after T1 without support from the radar | App only, until it rises |

Turbulence, icing and airport hazards do not depend on movement: high before T1, medium after.

## What counts as a significant change

Compare each hazard with **what the crew already knows**: the hazards in the released briefing, then everything already sent as an alert. Never compare with the previous minute, because slow changes would slip through. The briefing’s route hazards are in `WeatherBriefing::route`; use them only when their `routeKey` still matches the mission.

Two hazards are the same when they are of the same kind, overlap or lie within 30 NM of each other along the route, and their altitudes overlap. For airports: same airport and same kind.

| Change | Significant? |
| --- | --- |
| A hazard the crew does not know about | Yes |
| Caution has become warning | Yes |
| The affected stretch is at least 50 % and 20 NM longer | Yes |
| Storm tops were below the flight path and now reach it | Yes |
| Values change within the same level | No |
| The hazard moved along the route but is otherwise the same | No, update the window silently |
| A briefed hazard is gone | No alert, shown as “cleared” |

### Moving weather, case by case

| Weather now | On arrival | Result |
| --- | --- | --- |
| On the route | Drifted clear | No alert |
| Beside the route | Drifted onto it | Alert |
| On the route | Still there, briefed | No alert, unless it got worse |
| On the route | Still there, not briefed | Alert |
| Beside the route | Passes between 10 and 20 NM away | App only |

Example: a storm is 30 NM beside the route and drifts towards it at 40 kt; the aircraft flies at 420 kt.

- **140 NM ahead:** the aircraft arrives in 20 minutes. The storm has moved 13 NM and is still 17 NM away: app only.
- **315 NM ahead:** the aircraft arrives in 45 minutes. The storm has moved 30 NM and is on the route: alert.

### Life of an alert

| State | Enters when | Leaves when |
| --- | --- | --- |
| Candidate | A significant hazard is found for the first time | Found again at the next check: Active. Not found: dropped |
| Active | Confirmed by two checks in a row; the alert is sent | The pilot acknowledges, or it clears |
| Acknowledged | The pilot pressed Acknowledge | It gets a level worse: Active again. It clears |
| Cleared | Below its “ends below” limit, or passed, for two checks in a row | Removed after 5 minutes |

- A warning less than 10 minutes ahead skips the Candidate state and is sent at once.
- An active warning that is not acknowledged sounds once more when it is 15 minutes ahead. A caution never repeats.
- If several alerts come up in one check, send them all but play one sound, for the highest level.
- Save the state with the flight recording (`live-flight.json`), so that restarting the app does not repeat every alert.

## Cockpit plugin

### The window

One small floating window inside the sim, for example:

```
+--------------------------------------------------+
| APRON DISPATCH                          LINKED   |
| WARNING   Storm on route             in 24 min   |
| 168 to 205 NM ahead, tops FL380, 35 % cover      |
| Moving onto the route from the left at 40 kt     |
| Not in the briefing            Confidence: high  |
|                                                  |
| [ ACKNOWLEDGE ]        1 of 2          [ HIDE ]  |
+--------------------------------------------------+
```

- It opens by itself on a caution or warning, and can be opened at any time from the menu.
- Amber for caution, red for warning, always with the word as well as the colour.
- Distance and time count down between messages from the app.
- With no alerts it shows “No significant change on the route” and the time of the last check.
- It states facts and never tells the pilot what to do.
- It remembers its size and position, can be moved to a separate screen, and works in VR.

### Behaviour

- **Never take the keyboard.** A window that grabs the keys during a flight is dangerous for the player’s controls.
- **Quiet near the ground.** Below 1,000 ft above ground, cautions wait until after. Warnings show without voice.
- **Sound:** one chime for a caution, two for a warning, played on the cockpit’s own sound channel. Off in the menu. The spoken text is extra and off by default, because X-Plane only speaks if the player has enabled it.
- **Menu** *Plugins > Apron Dispatch*: Show window, Acknowledge, Sound, Speech, Test alert.
- **Commands** for a key or a joystick button: `apron_dispatch/toggle_window` and `apron_dispatch/acknowledge`.
- **App not running:** the window says “Apron Dispatch is not connected” and opens nothing by itself.

### X-Plane SDK functions

| Need | Function ([display](https://developer.x-plane.com/sdk/XPLMDisplay/), [utilities](https://developer.x-plane.com/sdk/XPLMUtilities/), [sound](https://developer.x-plane.com/sdk/XPLMSound/)) |
| --- | --- |
| Window | `XPLMCreateWindowEx`, decoration `xplm_WindowDecorationRoundRectangle`, layer `xplm_WindowLayerFloatingWindows` |
| VR, separate screen | `XPLMSetWindowPositioningMode` with `xplm_WindowVR` or `xplm_WindowPopOut` |
| Text | `XPLMDrawString` |
| Chime | `XPLMPlayPCMOnBus` |
| Speech | `XPLMSpeakString` |
| Regular work | `XPLMCreateFlightLoop`, about 5 times a second |
| Menu, commands | `XPLMAppendMenuItem`, `XPLMCreateCommand` |
| Sim weather at a place (recorder, checks) | [`XPLMGetWeatherAtLocation`](https://developer.x-plane.com/sdk/XPLMWeather/), only near the aircraft |

- `XPLMCreateWindowEx` needs a function for every callback, also the unused ones.
- Call X-Plane functions only from X-Plane’s own callbacks, never from another thread.
- The network code must never wait: use non-blocking sockets and read them in the flight loop.

### Build and install

- A separate CMake target in the same repository, in a `plugin/` folder. C++20, **without Qt**, so that it cannot clash with other plugins.
- SDK for X-Plane 12 (`XPLM400`, X-Plane 12.04 and newer). Read its licence before adding its files to the public repository.
- Result: `Resources/plugins/ApronDispatch/win_x64/ApronDispatch.xpl`.
- Link the compiler’s runtime statically, so that the player needs no extra files.
- The app offers *Install plugin* in the X-Plane settings: it copies the folder, shows the installed version and asks first. X-Plane must be closed to replace it.

## Messages between app and plugin

The app listens on `127.0.0.1`, TCP port 8771 (the tablet view uses 8770). The plugin connects, and tries again every 5 seconds. Either program can start first. Each message is one line of JSON in UTF-8, ended by a line feed.

| Message | From | Purpose |
| --- | --- | --- |
| `hello` | Both | First message: protocol number and program version |
| `status` | App | Is the watch running, time of the last check, mission code |
| `alert` | App | A new or changed alert; the same `id` replaces the earlier one |
| `clear` | App | Remove an alert, with the reason `passed`, `improved` or `mission_ended` |
| `ack` | Plugin | The pilot acknowledged an alert |
| `ping` | Both | Every 10 seconds; 30 seconds of silence means the link is lost |

```json
{"type":"hello","protocol":1,"program":"ApronDispatch","version":"0.2.0"}
{"type":"status","watch":"on","checkedUtc":"2026-12-17T18:42:00Z","mission":"VA-1042"}
{"type":"alert","id":"storm-3","revision":2,"level":"warning","sound":true,"kind":"storm","title":"Storm on route","lines":["168 to 205 NM ahead, tops FL380, 35 % cover","Moving onto the route from the left at 40 kt"],"note":"Not in the briefing","confidence":"high","distanceNm":168,"reachedUtc":"2026-12-17T19:06:00Z","acknowledged":false}
{"type":"ack","id":"storm-3","revision":2}
{"type":"clear","id":"storm-3","reason":"improved"}
```

Each line of the example is a separate message.

- **Text comes from the app.** The plugin shows `title`, `lines` and `note` as they are, so new kinds of hazard need no new plugin. Send plain characters only: X-Plane's built-in font does not have all of them.
- **`watch`** is `on`, `off_no_mission`, `off_not_real_weather`, `off_no_forecast` or `off_on_ground`. The plugin shows the reason.
- **Times** are X-Plane's weather time in UTC. The plugin counts down from the moment the message arrives, not from the PC clock.
- **After a reconnect** the app sends `status` and every open alert again, with `sound` false.
- **`sound`** is decided by the app; the plugin plays a sound only when it is true.
- Unknown message types and fields are ignored. A different `protocol` number shows “Please update the plugin”.
- Accept connections from this PC only, one plugin at a time, and lines up to 16 KB. Send no names of crew or passengers.

## When something goes wrong

| Situation | Behaviour |
| --- | --- |
| No forecast files, or only one | With one: no movement, low confidence. With none: watch off, reason shown |
| X-Plane is still writing a file | Keep the previous forecast, try again in 15 seconds |
| Sim clock or weather is changed | Drop all candidates, load the new forecasts, keep acknowledged alerts |
| Aircraft is moved, or leaves the route by more than 50 NM | Pause the watch until it is back on the route, and say so |
| Faster sim time | Arrival times follow the sim clock; check at least every 5 minutes of sim time |
| Plugin missing | The alert appears in the app and in the status bar, with a hint to install the plugin |
| App closes | The plugin marks open alerts as “not updated” after 30 seconds |

## Recording real flights

The limits can only be tuned on real data. `scripts/record-weather.py` in the Apron Dispatch repository records a flight; on Windows, double-click `record-weather.cmd`. It needs Python, installs nothing in X-Plane and changes nothing in the sim. It was tested against a simulated X-Plane, not yet in a real flight. On 17 December it was not yet committed, so it must be pushed before work starts on another PC.

Each recording is a folder in `Documents\ApronDispatch-recordings`:

| File | Content |
| --- | --- |
| `aircraft.csv` | Position, speeds, fuel, clock, pause and time acceleration, every second |
| `weather.csv` | All of X-Plane 12’s weather values at and around the aircraft, every 10 seconds |
| `radar/*.csv.gz` | Live radar out to 120 NM, one picture a minute |
| `real-weather/` | Every forecast and METAR file, copied when it appears or changes |
| `files.csv` | When each of those files was first seen |
| `info.json` | Start, end, units and values X-Plane never sent |

The recording does not contain the planned route. Keep the mission in Apron Dispatch, or note its code.

Write a small test program that plays a recording through `WeatherWatch` and lists the alerts it would have sent. Useful flights to record: one with storms near the route, one that crosses a forecast change (00, 03, 06Z and so on), one in calm weather, and one with poor weather at the destination.

## Tests

Automatic tests for `WeatherWatch`, with made-up forecasts:

| Case | Expected |
| --- | --- |
| Storm on the route drifts away before arrival | No alert |
| Storm 30 NM beside the route, 40 kt towards it, 315 NM ahead at 420 kt | One alert |
| The same storm, 140 NM ahead | App only |
| Storm already in the briefing, unchanged | No alert |
| Briefed storm grows from 12 % to 35 % cover | One warning |
| Cover swings between 9 % and 11 % for 10 checks | At most one alert |
| Turbulence grows in steps of 0.01 EDR from 0.15 to 0.25 | One alert, at 0.20 |
| Storm in F0 and F1, 120 NM apart | Halfway in time it is found halfway between, at full strength |
| The same with V = 0 | Two half-strength storms |
| Forecast changes at 21Z with the same storm | No second alert |
| App restarts after an acknowledged alert | No repeat |
| Preset weather | Watch off, reason shown |

By hand in X-Plane: window in 2D, on a second screen and in VR; keyboard stays with the sim; app started before and after the sim; app closed during a flight; no visible effect on the frame rate.

**Done when** all tests pass, a calm recorded flight gives no alert, and a recorded flight with storms gives alerts only for those that really met the route.

## Build order

1. Record two or three flights.
2. Find out how X-Plane moves the weather between two forecasts (first open check).
3. Load the forecast pair; build `WeatherWatch` with its tests.
4. Build the replay program and tune the limits on the recordings.
5. Run the watch in the app and show alerts there.
6. Build the plugin with *Test alert*, then connect the two.
7. Fly with it, then write the user guide page.

## Open checks

- [ ] **Does X-Plane move storms between two forecasts, or only blend them?** Compare the recorded radar pictures over an hour with both versions of the formula in step 3. This decides whether V is used.
- [ ] Does X-Plane load the next forecast exactly at its valid time, or earlier? `files.csv` shows it.
- [ ] Does the `RADR` cloud and rain match the storms of the forecast closely enough to confirm a hazard?
- [ ] Does X-Plane send all 400 or so weather values the recorder asks for? `info.json` lists the missing ones.
- [ ] Can the plugin be built with the project’s MinGW compiler, or does it need Microsoft’s?
- [ ] Is 1,000 ft the right height for holding back cautions?
