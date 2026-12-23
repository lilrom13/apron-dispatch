# Post-flight and logbook

## Recording the flight

When a mission is **Released** or **In Flight**, **More → Post-Flight...** on the briefing tab (or **Status → Completed**) opens the post-flight dialog:

| Field | Notes |
|---|---|
| Off-block, takeoff, landing, on-block | UTC. Takeoff and landing are optional (tick *Record takeoff/landing times*). |
| Fuel out / fuel in | Fuel on board at off-block and at on-block, lb. Pre-filled from the plan. |
| Landings | Number of landings (touch-and-goes included). |
| Landed at | The planned arrival. Choose the alternate, the departure or any other airport of the directory after a [diversion](#landing-somewhere-else). |
| Actual PIC / SIC | Pre-filled from the mission crew. |
| Remarks | Free text. |

The dialog shows block time, flight time and fuel used against the plan, and lists problems (times out of order, fuel in above fuel out). **Save & Complete Flight** stores the record and sets the mission to **Completed**. A completed mission can be corrected by opening the dialog again.

The briefing gets a *Post-flight (actuals)* section with the times, fuel used and the difference from the plan.

If you flew the mission in X-Plane with the [live map](Live-Flight-Map.md) connected, you can either let **automatic end-of-mission detection** complete the flight when you shut down engines and set the parking brake at the destination (at any of its stands), or use **Record Post-Flight...** on the live tab with the times and fuel already filled in. A mission completes by itself once for each landing: after an **Undo**, it is yours to complete.

The recording is kept when the program closes or crashes during the flight, and goes on when you open the program and connect again. The status bar says that it was restored. If the aircraft lands while the program is closed or X-Plane's link is lost, the landing counts once both are connected again at the arrival. Its time is then an estimate from the distance and the last ground speed, and the logbook remarks say so: correct it with **More → Post-Flight...** if you know better. An unfinished recording is dropped after a day. To start a flight over, use **Clear Flown Track** on the live map.

## Landing somewhere else

A flight that ends at another airport than planned, or back at its departure, is recorded where it landed:

- **At the alternate** the mission completes by itself, as at the destination: engines off and parking brake set.
- **At another airport of the directory** it may be a stop on the way, so the program waits for you. The live tab says where you are. Press **END HERE** in the cockpit plugin, or use **Record Post-Flight...**, which has the airport already chosen in *Landed at*.
- **At an airport that is not in the directory**, add it on the *Airports Directory* tab first.

The logbook shows the real airport with *(DIV)*, and the CSV file has the planned one in the column `diverted_from`. The aircraft is then at that airport for the schedule, and **Add Next Leg...** starts from it. The debrief names the diversion and does not compare the landing time and the runway with a plan for another airport. The briefing keeps the plan as it was signed.

## Flight debrief

![Flight debrief](../images/dialog-debrief.png)

The debrief compares a completed flight with its plan. Open it with **Flight Debrief...** in the *Pilot Logbook*, in **More** on the briefing tab, or on the live tab, where the button takes the place of *Record Post-Flight...* once the flight is completed.

| Part | What it shows |
|---|---|
| Diagram | Altitude (scale on the left) and fuel on board (on the right) since off block, with the phases and the final reserve. Point at it to read the values. |
| On time | Off block against the ETD and landing against the ETA, late or early, and how much of it comes from the departure, the taxi and the flight. More than 15 minutes late is red. The ETA is the ETD and the flight time, without taxi. |
| Fuel | At off block, for the taxi, from takeoff to landing, left at landing and on block, and whether the final reserve was kept. |
| Landing | Landing rate, G, bounces, speed at 50 ft against VREF, touchdown speed, runway, wind, pitch and bank, weight against the plan and the limit. |
| Takeoff | Runway, weight, lift-off speed against VR, wind. |
| Flight | Distance, highest altitude and speed, wind in the cruise, turbulence felt, ice. |
| Nav log | Each point of the route: time since takeoff and fuel on board, planned and flown. |
| Phases | Time, distance, fuel and average flow of taxi out, climb, cruise, descent and taxi in. |

- **Times** are those of X-Plane's clock when it was recorded, so a flight set to the evening counts against an evening ETD. More than three hours from the ETD, the flight was flown at another time and is neither late nor early. If you correct the times by hand, yours count.
- **Landing rate**: up to 180 fpm is *smooth*, up to 360 *normal*, up to 600 *firm*, more is *hard*. Above the maximum landing weight, *hard* starts at 360 fpm: transport aircraft are built for 600 fpm at that weight, and for 360 above it. With a bounce, the hardest contact counts.
- **Runway**: X-Plane does not name it, so it comes from the heading. Parallel runways cannot be told apart: the planned one is shown if it is among them.
- **Without a recording** of X-Plane, or with one of an earlier version, only the times and the fuel (and the track) are there.
- **Copy as Text** copies everything, for a message or a forum.
- **Save as PDF...** puts the diagram and all figures on one page.

### What the passengers say

With passengers on board, and when the program saw the landing, the debrief ends with their rating. A flight without a complaint gets 4.5 stars. A punctual arrival and a smooth landing add a little. More than 15 minutes late, a firm or a hard landing, bounces, turbulence from 0.5 g and another airport than planned take some away, and the debrief says how much.

The average of the newest 20 rated flights, with at least three, is the reputation of the airline. It stands in *Find a Flight*. When the program [counts money](Airline-and-Crew.md), customers there pay up to 10 % more for a good reputation and up to 25 % less for a bad one; four stars mean the usual price.

## Pilot logbook

![Logbook](../images/07-pilot-logbook.png)

The **Pilot Logbook** tab lists every completed flight once per pilot on board: date, mission, route, aircraft, pilot and role (PIC or SIC), block and flight time, night time, and landings, with an *N* for a landing at night.

Night is from the end of the civil twilight in the evening to its start in the morning, as in a real logbook. The night time is part of the block time. It is worked out along the shortest way at a steady speed.

- **Pilot** filter: one pilot or everyone.
- **Totals** table: flights, block hours, flight hours and landings per pilot.
- Double-click a flight to open its briefing.
- **Flight Debrief...** opens the debrief of the selected flight.
- **Replay Flight...** plays the recorded track of the selected flight on the map, above its altitude (blue) and ground speed (orange). Drag the slider or click in the diagram to go to a time. Only flights that were followed on the [live map](Live-Flight-Map.md) have a track. It is saved when you record the post-flight, in the `tracks` folder next to the data file, and is deleted with the mission. **Save Track...** in the same window writes it for other programs: KML for Google Earth, where the flight stands over the ground as a curtain, or GPX for map programs.
- **Export CSV...** writes the filtered list for a spreadsheet.

![Replay of a flight](../images/dialog-replay.png)

Block time is used when no takeoff and landing times were recorded.

## Statistics

**Statistics...** in the *Pilot Logbook* puts all completed flights together. Choose a pilot, an aircraft or the last months at the top.

![Flight statistics](../images/dialog-statistics.png)

- **Block hours per month**, for the last twelve months.
- **Landing rate** of each flight that was followed in X-Plane, with the lines above which a landing is *firm* (360 ft/min) and *hard* (600 ft/min).
- **Landed later or earlier than planned**. A flight counts as on time up to 15 minutes late. One that was flown more than three hours from its planned departure is left out, and so is a diversion.
- **Trip fuel more or less than planned**. When most bars are on one side, correct the fuel burn in the [aircraft's form](Fuel-and-Performance.md).

The line at the top has the totals. *Usual* is the middle figure of all flights, so one strange flight does not change it. Point at a flight for its figures, double-click it for its [debrief](#flight-debrief).

**Map of These Flights...** shows the routes and airports of the same flights on the map: the wider a line, the more flights. Point at an airport for its routes.
