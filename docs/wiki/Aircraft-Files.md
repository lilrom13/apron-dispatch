# Aircraft files

An aircraft file gives Apron Dispatch the performance tables of one aircraft type: takeoff and landing speeds and distances, climb, cruise, descent and holding. The program comes with the method and **no tables of real aircraft**. You add the file for your aircraft, made by you or by someone who shares theirs.

Without a file everything else works. The fuel plan then uses an estimate for the aircraft's category, and the briefing has no takeoff speeds.

![Performance tables](../images/dialog-performance.png)

*The picture shows the example file, an aircraft that does not exist.*

## Adding a file

Put the `.json` file in this folder, which the program makes at its first start:

```
Documents\Apron Dispatch\Aircraft Files
```

**Airline → Open Aircraft Files Folder** opens it. Or use **Airline → Add Aircraft File (Performance Tables)...**, which checks the file first and then copies it there. You can also drop the file on the window of the program.

That is all. Every aircraft in your fleet with one of the file's ICAO types uses it at once. The *Aircraft File* column of the Fleet Registry shows which one.

Files that you add, change or remove are noticed within about a second while the program runs. The status bar says what was loaded. A signed release whose aircraft file has changed gets an alert.

A file with a mistake is not used, and a message names the table and the row. You can leave the message open while you correct the file: it follows every save, and closes when all files are in order.

Earlier versions kept the files in `%APPDATA%\ApronDispatch\aircraft-types`. That folder still works. If two files cover the same ICAO type, the one in Documents is used, and within a folder the first by file name.

With `--data-file` only the `aircraft-types` folder next to that data file is read.

Aircraft files are not part of the backups. Keep your own copy.

## What it changes

| Where | With a file |
|---|---|
| Fuel plan | Trip fuel and time from the climb, cruise and descent tables at the planned level. The source reads **Perf. Tables**. |
| Aircraft window | A line at the top names the file that matches the ICAO type (or the model name). Fields left at 0 show the file's value, such as *From file: 1,710 kg*. |
| Capacity and limits | Category, max passengers, max payload, cruise speed, range, minimum runway, weights and wind limits come from the file when the aircraft has none of its own. |
| Briefing | Takeoff speeds and field length, the highest takeoff weight and what limits it, landing speeds and distance, climb with one engine, and the flight profile. |
| Alerts | Takeoff or landing outside the chart, weight limits, and distances longer than the runway. The wind limits of the type, when the aircraft has none of its own. |
| Performance Tables... | The tables with the rows for the mission marked, and fields to try other conditions. In the **More** menu, the right-click menu of a mission, and the mission form. |

### Which value is used

One rule for every figure:

1. **The aircraft's own value**, when one is entered (not 0). A value that differs from the file is shown in bold in the aircraft window.
2. **The aircraft file's value**, otherwise.
3. **An estimate**, when neither gives one: max payload as MZFW − BOW, everything else a typical figure for the category. The fleet table shows estimates as *~1000*, and an alert that uses one says *estimate*.

Leave a field at 0 to follow the file: when the file is corrected, every aircraft of that type follows. **Reset to Aircraft File** in the aircraft window sets all of them back to 0. Arms, stations and maintenance are kept.

## Emergency checklists

An aircraft file can hold the emergency procedures of its type, one line for each entry, written like the checklists in the [iPad view](Live-Flight-Map.md#checklists):

```json
"emergencyChecklists": [
  "# Name of the emergency",
  "First action ... ANSWER",
  "Second action ... ANSWER"
]
```

Those written in the aircraft window, under **Emergency**, come before these.

## How the tables are read

- **Takeoff**: the next higher pressure altitude and temperature of the chart, and the weight in between two rows. Below the chart, its lowest values are used, which is on the safe side.
- **Landing**: read like takeoff.
- **Wind**: between the columns for 10 kt tailwind, no wind and 10, 20 and 30 kt headwind. More headwind than 30 kt is not counted; more tailwind than 10 kt is outside the chart.
- **Slope**: between the slopes of the table. Downhill at takeoff and uphill at landing count as level when the file has no figures for them.
- **Wet and covered runways**: at takeoff the rows for `wet`, otherwise the condition table, read with the distance on a dry runway after wind and slope.
- **What the file has no figures for is named**: *NOT COUNTED: TAILWIND, WET RUNWAY*. The distance is then too short, and an alert says so.
- **Above the chart nothing is calculated.** The briefing says *outside chart* and raises a danger alert. This also counts when the chart of a high airport stops at a lower temperature than the one for sea level.
- **Climb, cruise, descent, holding**: the row nearest in altitude, then in weight.
- **Reserve**: 45 minutes of holding at 5,000 ft, unless the aircraft has its own reserve.
- **Missions use the first** flap setting, cruise mode and descent mode of the tables, without anti-ice. Other flaps and anti-ice are chosen [in the mission](Fuel-and-Performance.md#takeoff-performance); the other modes are for the Performance Tables window.

## Making a file

**Airline → New Aircraft File...** opens the editor with an empty file, and **Airline → Edit Aircraft File...** one of your files. A file from another folder, such as the example, is the start of a new one: give it another name and ICAO type.

![Aircraft file editor](../images/dialog-aircraft-file.png)

- The list on the left has the single values and the thirteen tables. The line above a table says what it is for, and a column with a star is needed.
- **Paste** (`Ctrl+V`) takes rows from a spreadsheet and writes them from the selected cell on. When the first row has the names of the columns, they can be in any order, and the rows replace the table or are added to it.
- **Copy Table** puts the whole table with its column names on the clipboard, to be changed in a spreadsheet and pasted back.
- *12,500*, *12 500* and *0,85* are read as numbers, *yes* and *no* as true and false. An empty cell or a dash means that the chart has no figure there.
- The line at the bottom says what is still missing or wrong, and **Show** goes to the cell. An incomplete file can be saved, to go on later. It is not used until it is in order.

### By hand

Copy `aircraft-types\example-light-jet.json` from the program's folder (with the setup file that is `%LOCALAPPDATA%\Programs\Apron Dispatch`), and replace the numbers. All of its numbers are invented. It is a text file in JSON format; rows can be pasted from a spreadsheet.

> Only share numbers that you are allowed to share. The tables in a manufacturer's manual usually belong to the manufacturer. For flight simulation only.

```json
{
  "format": "apron-aircraft-type",
  "formatVersion": 1,
  "name": "Example Light Jet",
  "icaoTypes": ["EXLJ"],
  "revision": "1",
  "author": "Your name",
  "source": "Where the numbers come from",
  "license": "How others may use the file",

  "weights": { "bowLbs": 7600, "maxRampLbs": 12600, "mtowLbs": 12500, "mlwLbs": 11600, "mzfwLbs": 9800 },
  "fuel": { "usableLbs": 4200, "taxiLbs": 100, "alternateKtas": 320, "alternateFuelLbsPerHour": 800 },

  "takeoff": {
    "enrouteClimbKias": 145,
    "columns": ["flaps", "antiIce", "pressureAltFt", "oatC", "weightLbs", "v1", "vr", "v2", "fieldFt"],
    "rows": [
      ["10", false, 0, 15, 10500, 94, 97, 106, 2860],
      ["10", false, 0, 15, 12500, 102, 105, 114, 3480]
    ]
  }
}
```

### Sections

`weights`, `fuel`, and either `takeoff` or the three tables `climb`, `cruise` and `descent` are needed. The rest is optional: start small and add tables later.

| Section | Values and columns |
|---|---|
| *(top)* | `name` and `icaoTypes` are needed. `modelContains` lists words in the model name, for aircraft entered without an ICAO type. |
| `weights` | `bowLbs` (basic operating weight, crew included), `mtowLbs`. Optional: `maxRampLbs`, `mlwLbs`, `mzfwLbs`, `maxPayloadLbs` (the certified maximum payload), `typicalTakeoffLbs`. |
| `aircraft` | All optional: `category` (one of *Very Light Jet*, *Light Jet*, *Midsize Jet*, *Super-Midsize Jet*, *Heavy Jet*, *Ultra-Long-Range*, *Turboprop*), `maxPassengers`, `maxRangeNm`, `minRunwayFt`, `cruiseKtas`, `fuelType` (`jet`, the default, or `avgas`: 6.7 or 6.0 lb per US gallon). A section without a table. Without `cruiseKtas`, the cruise speed is the fastest of the first cruise mode at its highest level. |
| `fuel` | `usableLbs`, `alternateKtas`, `alternateFuelLbsPerHour`. Optional: `taxiLbs`, `contingencyPercent` (5), `typicalLoadLbs`. |
| `takeoff` | `flaps`, `antiIce`, `pressureAltFt`, `oatC`, `weightLbs`, `v1`, `vr`, `v2`, `fieldFt`. Beside the table: `enrouteClimbKias`. Optional: `runway` (`dry` or `wet`), and the field length and V1 with wind: `fieldTw10Ft`, `fieldHw10Ft`, `fieldHw20Ft`, `fieldHw30Ft`, `v1Tw10`, `v1Hw10`, `v1Hw20`, `v1Hw30`. |
| `takeoffLimits` | `flaps`, `antiIce`, `pressureAltFt`, `oatC`, `maxLbs`: the highest weight that climbs well enough with one engine. |
| `returnSpeeds` | `antiIce`, `weightLbs`, `vapp`, `vref`: the speeds for coming back after takeoff. |
| `climb` | `antiIce`, `altitudeFt`, `weightLbs` (at takeoff), `minutes`, `nm`, `fuelLbs`, `fpm`. Optional: `kias`. Beside the table: `schedule`, a text. |
| `cruise` | `mode`, `altitudeFt`, `weightLbs`, `ktas`, `fuelLbsPerHour`. Optional: `kias`, `mach`, `n1`, `nmPer100LbHw50`, `nmPer100Lb`, `nmPer100LbTw50`. Beside the table: `antiIceFuelFactor`. |
| `descent` | `mode`, `antiIce`, `altitudeFt`, `weightLbs`, `minutes`, `nm`, `fuelLbs`, `kias`. |
| `holding` | `antiIce`, `altitudeFt`, `weightLbs`, `kias`, `fuelLbsPerHour`. |
| `landing` | `flaps`, `pressureAltFt`, `oatC`, `weightLbs`, `vapp`, `vref`, `distanceFt` from 50 ft on a dry runway. Optional: `distanceTw10Ft`, `distanceHw10Ft`, `distanceHw20Ft`, `distanceHw30Ft`. |
| `landingLimits` | `flaps`, `pressureAltFt`, `oatC`, `maxLbs`: the highest weight for a go-around with one engine and for the brakes. Optional: `slopePercent` and `windKts`, zero or negative (downhill, tailwind). |
| `climbGradients` | `segment` (`second` after takeoff, `enroute` or `approach`), `flaps`, `antiIce`, `pressureAltFt`, `oatC`, `weightLbs`, `percent` without wind. |
| `runwayConditions` | `phase` (`takeoff` or `landing`), `flaps`, `condition`, `dryFt`, `requiredFt`. Optional: `tailwindFactor`. The condition is a name of your choice, such as *Compact snow*; it appears in the mission form. For landing, `Wet` is the wet runway. |
| `runwaySlopes` | `phase`, `flaps`, `slopePercent` (negative = downhill), `levelFt`, `correctedFt`. Optional: `antiIce` and `runway`. |
| `limits` | `maxTailwindKts`, `maxCrosswindKts`, `maxAltitudeFt`, `maxAirportAltitudeFt`. A section without a table. |
| `altitudeForDistance` | `belowNm`, `altitudeFt`: the cruise level for a trip without a flight plan. The last row has `null` for any distance. |

### Rules

- Columns can be in any order. Temperatures are in °C, speeds in knots, weights in pounds.
- `null` for `v1`, `vr`, `v2` and `fieldFt` together means that the chart gives no figure there. The program then warns.
- The same goes for `vapp`, `vref` and `distanceFt` together, and for a single column with wind.
- In the takeoff table, every altitude and temperature needs a row for every weight.
- Climb, cruise and descent minutes and distances count from sea level to the altitude, or back.
