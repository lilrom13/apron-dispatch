# Fuel and performance

## Fuel plan

The briefing's fuel plan lists taxi, trip, contingency, alternate, reserve and extra fuel, the total in lb, kg and US gal, the usable capacity and the margin.

The source is shown on the sheet:

| Source | Used when |
|---|---|
| **Perf. Tables** | There is an [aircraft file](Aircraft-Files.md) for the aircraft's type: climb, cruise and descent from its tables at the planned cruise level. |
| **Category Est.** | No aircraft file for the type, or one without climb, cruise and descent tables: a burn rate typical for the aircraft category. Usable fuel, taxi fuel and contingency still come from the aircraft file when there is one. |

The trip fuel is for the distance of the attached route, and more than that:

| Added to the trip | When |
|---|---|
| 10 % of the distance | Only while there is **no route**: the distance is then the straight line between the airports. The alert **FUEL WITHOUT A ROUTE** says so. |
| 10 minutes for the departure, the arrival and the approach | Always, with climb, cruise and descent tables. A Little Navmap plan only names the procedures, so their way is not in its distance. The category estimate has such minutes in it already. |
| The minutes that an **entered flight time** is longer than the calculated one | At the cruise fuel flow. A shorter time takes no fuel off. |

The briefing shows them under *Trip includes*. They are typical figures. For a long arrival, expected holding, circuits or a detour around weather, enter **Extra Fuel** in the second step of the mission form. After a flight, the [debrief](Post-Flight-and-Logbook.md#flight-debrief) shows the distance and the fuel against the plan.

A **local flight** (departure and arrival the same) needs an entered flight time for its fuel and its weights. The tables are then read for a distance that fits this time.

The wind of the [route forecast](Weather.md#along-the-route) is counted in both. The alternate leg is without wind and includes a 9-minute missed-approach allowance. Total fuel above the usable capacity raises **INSUFFICIENT FUEL**.

**Refuel** says how much to add. The program knows what is in the tanks when the flight before of the same aircraft has a post-flight record: that flight's fuel at the stand counts. Without such a record, or with a flight still to come in between, the line is not there.

Fuel figures are not entered per aircraft, except the [burn correction](#real-fuel-burn): they come from the [aircraft file](Aircraft-Files.md) of the type. An estimate is shown in red in the aircraft window, the mission form and the fleet table, and raises **FUEL IS A CATEGORY ESTIMATE**. Gallons are worked out with the `fuelType` of the aircraft file: Jet A-1 (6.7 lb/gal) unless it says `avgas` (6.0 lb/gal).

![Aircraft dialog](../images/dialog-aircraft.png)

### Real fuel burn

Aircraft in X-Plane often burn more or less than their handbook. After three recorded flights of an aircraft, its form (*Fleet Registry*, **Edit**, *Fuel & Burn*) says what it really burned from takeoff to landing against the plans, from its last ten flights:

> The last 6 flights burned 12 % more than the plan says without a correction. **[Use +12 %]**

**Burn Correction** changes all fuel of this aircraft except the taxi: trip, alternate and reserve, and with them the weights, the range and the choice of the cruise level. The fuel plan says so (*Perf. Tables +12 %*). Point at the text to see the flights.

- When the correction is 5 points or more off, the missions of the aircraft get the alert **BURNS MORE FUEL THAN PLANNED** (or *LESS*).
- Nothing is corrected by itself: the button and *Save* do it.
- Flights already flown keep the plan they were flown with, so their debrief does not change.
- Left out are diversions, flights without fuel figures, and those with a difference that cannot be right, for example with refuelling on the way. The middle one of the flights counts, so one flight with a long hold does not change much.

## Takeoff performance

For aircraft with an [aircraft file](Aircraft-Files.md) that has a takeoff table, the briefing gives V-speeds and takeoff field length:

- **Runway**: the planned departure runway (not just the longest one).
- **Elevation**: the higher of the field and runway-end elevation.
- **Pressure altitude**: from the METAR QNH when weather has been fetched, otherwise the field elevation.
- **Temperature**: the METAR temperature, otherwise ISA at that pressure altitude.
- **Weight**: the takeoff weight from weight and balance.
- **Flaps**: the setting chosen under *Flaps*, *Departure* in the mission form. *Standard* is the first one in the aircraft file.
- **Anti-ice**: as chosen in the mission form, see [below](#anti-ice).
- **Wind**: a tailwind is counted, gusts included. A headwind is not: it may be gone when the aircraft gets there.
- **Slope**: from the elevation of both runway ends.
- **Surface**: *Auto* is wet when the METAR reports rain or snow, otherwise dry. Choose another surface in the mission form when there is a runway report, for example *Compact snow*.

The sheet states which inputs were used (`METAR` or `ISA`). Conditions outside the chart raise **T/O OUTSIDE CHART** instead of a guess; a field length longer than the runway raises **T/O FIELD LENGTH**.

**MAX TOW** is the lowest of four weights, and the briefing names the one that counts:

| Limit | Meaning |
|---|---|
| STRUCTURE | MTOW |
| CLIMB | the climb with one engine after takeoff |
| RUNWAY | the field length fits the runway |
| LANDING WEIGHT | the landing weight limit at the destination plus the trip fuel |

### Anti-ice

**Anti-Ice ON** in the mission form means on for the whole flight. The figures with anti-ice are then used for the takeoff, the highest takeoff weight, the climb with one engine, and the fuel for the trip, the alternate and the holding reserve. A reserve entered for the aircraft stays as it is.

The program does not switch it on by itself. It warns (**ICING AT DEP, ANTI-ICE OFF**) when the METAR of the departure reports rain, snow or fog at 10 °C or colder. It does not look at clouds above the airport or at the weather on the way.

When the aircraft file has no figures with anti-ice, an alert says which ones are missing: there is no takeoff data then, and the fuel is the one without anti-ice.

## Landing performance

When the file has a landing table, the briefing gives VAPP, VREF and two distances for the planned arrival runway, at the estimated landing weight and with the *Landing Flaps* of the mission:

- **Landing distance**: from 50 ft to a stop, for the arrival weather, surface, slope and tailwind.
- **Plan with**: the runway length needed before departure. It is the dry distance × 1.67, as for commercial jet flights, 15 % more on a wet runway, and at least 115 % of the distance on a covered one. The factor is in **File → Settings**; 1.00 plans without a margin.

A landing distance longer than the runway is a danger (**LANDING DISTANCE**). A runway that is long enough to stop on but shorter than the planning distance is a warning (**LANDING MARGIN**).

## Climb with one engine

With gradient tables the briefing shows the climb after takeoff and after a go-around, in percent and in feet per nautical mile, and the altitude the aircraft can hold with one engine on a standard day. Compare them with the obstacles and the terrain: the program does not know them.

## Trying other conditions

**Performance Tables...** (under **More** on the briefing tab) starts with the mission's values, flaps and anti-ice included, and lets you change every one of them: weight, flaps, temperature, wind, slope, surface, level, power, anti-ice. Nothing is written back to the mission.

| Tab | What it shows |
|---|---|
| Runway Analysis | Every runway of both airports with each flap setting: wind, distance needed, margin, highest weight and its limit. A headwind from the METAR counts here. |
| Cruise Levels | Time, trip fuel and range with this load at each level, with the best for time and for fuel. Each level has its own wind when the mission has a [route forecast](Weather.md#along-the-route). |
| One Engine | Climb gradients after takeoff, enroute and for a go-around. |
| The others | The tables of the aircraft file, with the row for the mission marked. |

Above the tabs:

- **Equal time point**: from here, going on takes as long as going back.
- **Safe return**: the farthest point from which full tanks bring the aircraft back to its departure, with the reserve untouched.

Both follow the headwind of the flight. It starts with the forecast for the route, when there is one.
