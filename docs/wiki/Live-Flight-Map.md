# Live flight and weather map

The **Live Flight & WX Map** tab follows your flight in X-Plane on an OpenStreetMap map, with X-Plane's own weather around the aircraft and along the route. Basic UDP tracking and map radar need no plugin; for in-cockpit mission setup, payload/fuel loading, and live enroute Weather Watch alerts, install the optional [X-Plane 12 cockpit plugin](Cockpit-Plugin-and-Weather-Watch.md).

![Live flight and weather map](../images/04-live-flight-wx-map.png)

## Connecting

1. Start X-Plane 12 and load a flight.
2. Pick the mission under **Tracked Mission**.
3. Click **Connect X-Plane**. The badge turns to *LIVE* when data arrives.

The address (default `127.0.0.1`, port `49000`) and the X-Plane folder are in **Live Flight → X-Plane Settings...**. The folder is found automatically for a normal installation.

X-Plane sends its radar to one program at a time. If another program asks for it too, the two take turns and the picture fills in more slowly.

## Weather on the map

| Layer | Source | Reach | Detail |
|---|---|---|---|
| **Live Radar** | X-Plane's live weather radar data | 120 NM around the aircraft (dashed *LIVE RADAR* box). This is X-Plane's limit. | 1 NM |
| **Weather** | The forecast files (GRIB) X-Plane downloads for its real weather | World-wide, so the whole route | 15 NM; rain, wind and temperature 60 NM |
| **WX Stations** | X-Plane's METAR file for the time of its weather, or the simulator's own weather when real weather is off | Departure, arrival, alternate, and airports of your directory near the route or the aircraft | Per airport |

### Choosing the weather layer

Pick a layer under **Weather**, and a level next to it where there is a choice:

| Layer | Levels | Shows |
|---|---|---|
| **Rain and clouds** | | Forecast rain and cloud around the live radar picture |
| **Rain** | | The same without clouds |
| **Cloud cover** | All, low, middle, high | Few, scattered, broken, overcast |
| **Cloud tops** | Highest, low, middle, high | Altitude of the tops in feet |
| **Cloud base** | Lowest, low, middle, high | Altitude of the base in feet above **sea level**, not above the ground |
| **Storm clouds (CB)** | | Altitude of the storm tops as colour; point at one for its base and how much of the area it covers |
| **Turbulence** | FL100 to FL450, every 1,000 ft | Light, moderate, severe (EDR, the eddy dissipation rate) |
| **Visibility** | | Only where it is below 5 SM, in the colours of the flight categories |
| **Wind** | Surface, 2,000 ft to FL530 | Speed as colour, direction and speed as wind barbs |
| **Temperature** | Surface, 2,000 ft to FL530 | Degrees Celsius; blue is below freezing |

The box after the level chooses the **time of the forecast**. *Now* follows the time of X-Plane's weather; the others are the files X-Plane has downloaded within a day of it, usually one every three hours. The live radar is hidden while you look at another time.

The map in the mission form, the weather charts and the route winds that count in the fuel use the forecast for the middle of the flight when X-Plane has one and is not running. While it is running they follow its time, because that is the weather you will fly in.

The live radar is shown with the two rain layers only. The altitudes are standard pressure levels, so over high ground the lowest ones lie below the surface. Cloud tops and bases are averages of the hours before the forecast time, shown where the forecast has at least 10 % cloud.

X-Plane's datarefs only describe the weather around the aircraft. Everything beyond comes from these files, the same ones X-Plane's own weather map draws as GRIB layers. The turbulence colours start at EDR 0.15, 0.20 and 0.45, the usual limits for a medium-weight airliner. A light jet feels the same air more strongly.

| Cloud cover | Cloud tops |
|---|---|
| ![Cloud cover](../images/live-cloud-cover.png) | ![Cloud tops](../images/live-cloud-tops.png) |
| **Cloud base** | **Rain** |
| ![Cloud base](../images/live-cloud-base.png) | ![Rain](../images/live-rain.png) |
| **Turbulence at FL190** | **Wind at FL340** |
| ![Turbulence at FL190](../images/live-turbulence.png) | ![Wind at FL340](../images/live-wind.png) |
| **Temperature on the surface** | **Visibility** |
| ![Temperature](../images/live-temperature.png) | ![Visibility](../images/live-visibility.png) |

*The pictures use weather files that X-Plane saved, played back by a test program in place of the simulator. The live radar in them is made up from the rain forecast.*

### Reading the rain layers

Solid colours are the live radar; **diagonal stripes are forecast rain**. Grey (light blue on the dark map) is cloud. Point at the map to read the values.

| Colour | Forecast rain |
|---|---|
| Green | 0.2 to 2 mm/h |
| Amber | 2 to 8 mm/h |
| Red | 8 to 25 mm/h |
| Magenta | 25 mm/h and more |

About the forecast:

- There is one file every three hours. The map uses the closest one and shows its time at the top left.
- Rain is averaged over 60 NM. It shows wet areas to expect, not single showers.
- It is for **one moment**, not for the time you will reach each point of the route.
- X-Plane only flies in it when its real weather is on. With preset or manual weather the forecast stays on the map, marked *NOT USED BY THE SIM*. X-Plane may then not download new files.
- When real weather follows the simulator's date and time, the forecast and the airport reports of that moment are used, also for past days. X-Plane downloads them about a minute after you change the clock; until then the map says that there are none yet. A date up to a day ahead means the day before at the same time, as in X-Plane; one further ahead means that day last year.
- Airports without a METAR show the weather around the aircraft when they are within 50 NM of it, marked `[X-PLANE AROUND AIRCRAFT]`.

Turbulence has two values, both at the aircraft:

- **Felt** is the largest bump of the last 15 seconds, measured from the load factor of your aircraft: light from 0.15 g, moderate from 0.5 g, severe from 1.0 g. It is there only while connected and in the air. A hard pull on the controls counts too.
- **Forecast** is the EDR from the real-world forecast file X-Plane downloaded, from FL100 to FL450 and with real weather on. The map layer shows the same file, connected or not, at the level picked above the map. The program downloads no turbulence itself.

The two can differ: the forecast is an average over a wide area. X-Plane's own turbulence datarefs are not used, they stay close to zero even in severe turbulence.

## Nav log in flight

The page **4. Nav Log** next to the weather table lists the points of the attached route with the plan and what became of it:

- **Bold**: points that were passed, with the time since takeoff and the fuel on board there.
- The others are **expected**: the rest of the flight takes as long and burns as much as planned, counted from the last point.
- **TIME +/-** and **FUEL +/-** compare with the plan: *+3* is three minutes later, *-120* is 120 lb less than planned.
- A **red** line has less fuel than the rest of the trip, the alternate and the reserve need from there.
- *left out*: the point was not flown, for example after a direct clearance.

The *Plan* page of the tablet shows the same, and the [debrief](Post-Flight-and-Logbook.md#flight-debrief) keeps it.

## Map controls

- Drag to move, mouse wheel to zoom. **Follow Aircraft** keeps the aircraft centred; **Fit Route** shows the whole route.
- **Show on Map** turns the live radar, the weather stations, the parking stands, the wind barbs and the waypoints on and off, and clears the flown track.
- The route is drawn as a great circle; the alternate leg is dashed.
- The map styles are there too: OpenStreetMap, a dark version, and a grid that needs no internet.

Map tiles are kept in the `osm-tiles` folder next to the data file, so places you have already seen also work offline.

## On an iPad, tablet or phone

The app can show this map, its weather and the flight plan in the browser of another device on the same Wi-Fi network.

![The map on an iPad](../images/ipad-layers.png)

1. Click **iPad View...** on this tab (or in the *Live Flight* menu), then **Start**.
2. If Windows asks about network access, tick **private networks** and allow it.
3. Point the iPad's camera at the **QR code** in the window and tap the link. That is all: the code is part of it.

Without a camera, open Safari, type the address shown, for example `http://192.168.1.20:8770` (with `http://`), and enter the 6-digit access code. The iPad remembers it.

![iPad view window](../images/dialog-ipad.png)

To open it like an app, use Safari's Share button and **Add to Home Screen**.

The page shows the mission chosen under **Tracked Mission**:

- **Map**: the route and track, live radar, forecast, the weather at the aircraft, and METARs and TAFs. Tap an airport for its reports, or the map for the values there. **Layers** has the same choice of weather and level, and the dark map.
- **Side view**: clouds, icing, storms, turbulence and wind along the route by altitude, see [Weather](Weather.md#along-the-route).
- **Flight plan**: alerts, times, takeoff and landing data, fuel and weights. They follow every change on the PC.
- **Checklists**: one list at a time over the whole page, chosen at the top. Tap an item to tick it; the next one is marked, and when a list is complete a button leads to the one after it. The speeds, fuel, runways, flaps and QNH of the mission are filled in. What is ticked stays on the device, for each mission. See [below](#checklists) to write your own.
- **Notes**: one page for each mission, to type or to write on with a finger or a pencil. Behind the writing is a form with a box for every part of the ATIS, the clearance, the taxi route and the approach; the **Form** button takes it away. Notes stay on the device.

| Side view | Flight plan | Notes |
|---|---|---|
| ![Side view](../images/ipad-side.png) | ![Flight plan](../images/ipad-plan.png) | ![Notes](../images/ipad-notes.png) |

Things to know:

- The app must stay open on the PC, with X-Plane connected for the live data.
- The page cannot change anything on the PC. Names of crew and passengers are not sent, unless you tick **Also show the briefing sheet**: then the whole briefing is at the bottom of the flight plan.
- **New Code** locks out every device until it gets the new code.
- Only devices on the local network are answered. The connection is not encrypted, so use it on your own Wi-Fi, not a public one.
- Tick **Start the web view together with the application** to have it on every time.
- A web page cannot keep the iPad awake. For a long flight, set *Settings > Display & Brightness > Auto-Lock* on the iPad.

### Nearest airports on the tablet

Under the flight data, **Nearest airports** opens the same list as [below](#nearest-airports), up to date with the flight.

### Checklists

![Checklists on the tablet](../images/ipad-checklists.png)

Open the aircraft in the *Fleet Registry* and write its checklists in the tab **Checklists**:

```
# Before start
Parking brake ... SET
Fuel on board ... {FUEL}

# Before takeoff
V1 / VR / V2 ... {V1} / {VR} / {V2}
Flaps ... {TO FLAPS}
```

A line with `#` begins a list, every other line is an item, with its answer after two or more dots. The names in braces are filled in from the mission; the window lists them all. *Start from Standard Checklists* gives you lists for any aircraft to change.

An aircraft without checklists uses those of another aircraft with the same ICAO type, otherwise the standard ones. An item loses its tick when its figure changes, for example after more fuel was planned: check it again.

#### Emergency checklists

Write them in the tab **Emergency** of the aircraft, in the same way, with one `#` list per emergency. On the tablet, tap **Emergency** on the Checklists page, then the emergency. They can also come from the [aircraft file](Aircraft-Files.md#emergency-checklists). An aircraft with none of its own uses those of its file, else those of another aircraft with the same ICAO type. There are no standard ones.

#### In the cockpit

The X-Plane plugin shows the same lists: **CHECKLISTS** in its window, or *Plugins > Apron Dispatch > Checklists*. Click an item to tick it. **READ OUT** says the first open item and waits. Bind these in X-Plane under *Settings > Keyboard* or *Joystick* (search for *checklist*): check the item and go on, next item without checking, say the item again, go back one item, and show or hide the window. They act while a list is open in the window. Ticks stay until another mission is selected or X-Plane is closed.

If the page does not open:

- Check that both devices are on the same network, and not on a guest Wi-Fi.
- Check that Windows treats the PC's network as *private*, and that its firewall allows ApronDispatch.
- If the window shows a second address, try that one. If the port is in use, choose another.

## During the flight

- The right side shows position, speeds, fuel, distance off course, time remaining and the weather at the aircraft.
- **Fuel to Plan** compares the fuel on board with the [navigation log](Missions-and-Lifecycle.md#navigation-log) at the point of the route where you are, and says what is left at the landing when the rest burns as planned. It turns amber when that is less than the alternate and the reserve, and red below the reserve. The tablet page has the same line.
- **Descent** counts down to the top of descent. It takes the planned descent from the height you fly at, and gives the rate for your ground speed now.
- **Landing** has the approach speeds and the runway distance for the weight you will land with, and the wind of X-Plane's newest report for the arrival. It names another runway when the planned one has a tailwind, and turns red when the runway is too short. The figures need an [aircraft file](Aircraft-Files.md).
- **Before Takeoff** says what is not as planned as long as you stand on the ground; see [Weight and Balance](Weight-and-Balance.md).
- **On Time** says how late or early you will land against the plan, and how long the aircraft then has before its next flight. It turns amber when that is less than the [time on the ground](Airline-and-Crew.md#limits-of-the-airline) your airline plans. It stays empty when you fly more than three hours away from the planned time. The times are on the clock of the cockpit, like the ETA.
- With **Live Flight → Set Released Missions In Flight at Takeoff** ticked, a Released mission moves to In Flight at takeoff.
- Off-block, takeoff, landing and on-block times are recorded. **Record Post-Flight...** opens the post-flight form with them filled in.
- **Automatic end-of-mission detection:** after landing, once stopped at the destination with engines shut down and the parking brake set, Apron Dispatch completes the mission automatically and saves the flown track. The [flight debrief](Post-Flight-and-Logbook.md#flight-debrief) is then behind the button that was *Record Post-Flight...*. Any stand of the arrival airport will do, not only the planned one: X-Plane's parked or AI aircraft can take it, and a plugin cannot keep it free. The stand you stopped at (within 50 m) goes into the logbook remarks, such as *LSGG stand 69 (briefed 48A)*.
- **Track cleanup:** pre-departure ground positions away from the departure airport and simulator teleport jumps are filtered out so cross-country lines are not drawn on the map.
- **Weather Watch bar:** shows the live `WATCH:` and `PLUGIN:` status, active/nearby enroute weather alerts, and an **Acknowledge** button (see [Cockpit plugin & Weather Watch](Cockpit-Plugin-and-Weather-Watch.md)).

### Nearest airports

A passenger is ill, or a warning light comes on: **Nearest Airports...** lists the ten airports closest to the aircraft where it could land.

| Column | Meaning |
|---|---|
| Course | True course to it |
| Distance, Time | In a straight line without wind, with some minutes for the approach |
| Longest Runway | Only paved runways, at least as long as the *Min Runway* of the tracked aircraft (3,000 ft without one) |
| Fuel Left | What would be in the tanks there, in red when it is not enough |
| Weather | The flight category of X-Plane's report. Select a line to read the report. |

All airports with an ICAO code are in it, not only those of your directory. They come from the runway list of OurAirports; until that is downloaded (*Airports → Download Runways for Every Airport*) you see only your own. The list does not look at the performance tables, the wind or the width of the runway: it is a first idea for a simulator, not a decision.
