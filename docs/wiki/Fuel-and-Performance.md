# Fuel and performance

## Fuel plan

The briefing's fuel plan lists taxi, trip, contingency, alternate, reserve and extra fuel, the total in lb, kg and US gal, the usable capacity and the margin.

The source is shown on the sheet:

| Source | Used when |
|---|---|
| **Perf. Tables** | There is an [aircraft file](Aircraft-Files.md) for the aircraft's type: climb, cruise and descent from its tables at the planned cruise level. |
| **LNM Profile** | The aircraft has a Little Navmap `.lnmperf` profile: climb, cruise and descent fuel flows, taxi, reserve and contingency from the file. |
| **Category Est.** | Neither: a burn rate typical for the aircraft category. |

The wind of the [route forecast](Weather.md#along-the-route) is counted in all three. The alternate leg is without wind and includes a 9-minute missed-approach allowance. Total fuel above the usable capacity raises **INSUFFICIENT FUEL**.

Import a `.lnmperf` file with **Airline → Import Little Navmap Performance File...** or from the aircraft dialog. Importing keeps the weight and balance, limits and maintenance you already entered. An example with invented numbers is in `profiles/`.

![Aircraft dialog](../images/dialog-aircraft.png)

## Takeoff performance

For aircraft with an [aircraft file](Aircraft-Files.md) that has a takeoff table, the briefing gives V-speeds and takeoff field length:

- **Runway**: the planned departure runway (not just the longest one).
- **Elevation**: the higher of the field and runway-end elevation.
- **Pressure altitude**: from the METAR QNH when weather has been fetched, otherwise the field elevation.
- **Temperature**: the METAR temperature, otherwise ISA at that pressure altitude.
- **Weight**: the takeoff weight from weight and balance.
- **Flaps**: the setting chosen under *Takeoff Flaps* in the mission form. *Standard* is the first one in the aircraft file.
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
