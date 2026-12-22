# Post-flight and logbook

## Recording the flight

When a mission is **Released** or **In Flight**, **More → Post-Flight...** on the briefing tab (or **Status → Completed**) opens the post-flight dialog:

| Field | Notes |
|---|---|
| Off-block, takeoff, landing, on-block | UTC. Takeoff and landing are optional (tick *Record takeoff/landing times*). |
| Fuel out / fuel in | Fuel on board at off-block and at on-block, lb. Pre-filled from the plan. |
| Landings | Number of landings (touch-and-goes included). |
| Actual PIC / SIC | Pre-filled from the mission crew. |
| Remarks | Free text. |

The dialog shows block time, flight time and fuel used against the plan, and lists problems (times out of order, fuel in above fuel out). **Save & Complete Flight** stores the record and sets the mission to **Completed**. A completed mission can be corrected by opening the dialog again.

The briefing gets a *Post-flight (actuals)* section with the times, fuel used and the difference from the plan.

If you flew the mission in X-Plane with the [live map](Live-Flight-Map.md) connected, you can either let **automatic end-of-mission detection** complete the flight when you shut down engines and set the parking brake at the destination (at any of its stands), or use **Record Post-Flight...** on the live tab with the times and fuel already filled in. A mission completes by itself once for each landing: after an **Undo**, it is yours to complete.

The recording is kept when the program closes or crashes during the flight, and goes on when you open the program and connect again. The status bar says that it was restored. If the aircraft lands while the program is closed or X-Plane's link is lost, the landing counts once both are connected again at the arrival. Its time is then an estimate from the distance and the last ground speed, and the logbook remarks say so: correct it with **More → Post-Flight...** if you know better. An unfinished recording is dropped after a day. To start a flight over, use **Clear Flown Track** on the live map.

## Pilot logbook

![Logbook](../images/07-pilot-logbook.png)

The **Pilot Logbook** tab lists every completed flight once per pilot on board: date, mission, route, aircraft, pilot and role (PIC or SIC), block and flight time, and landings.

- **Pilot** filter: one pilot or everyone.
- **Totals** table: flights, block hours, flight hours and landings per pilot.
- Double-click a flight to open its briefing.
- **Replay Flight...** plays the recorded track of the selected flight on the map, above its altitude (blue) and ground speed (orange). Drag the slider or click in the diagram to go to a time. Only flights that were followed on the [live map](Live-Flight-Map.md) have a track. It is saved when you record the post-flight, in the `tracks` folder next to the data file, and is deleted with the mission.
- **Export CSV...** writes the filtered list for a spreadsheet.

![Replay of a flight](../images/dialog-replay.png)

Block time is used when no takeoff and landing times were recorded.
