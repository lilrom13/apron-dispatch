# Weight and balance

## Aircraft data

**Fleet Registry → Edit → Weight & Balance**:

| Field | Meaning |
|---|---|
| BOW and BOW arm | Basic operating weight including crew, and its arm (inches aft of datum). |
| Max ramp, MTOW, MLW, MZFW | Structural limits in lb. |
| Fuel arm | Arm of the fuel load. |
| Load stations | Seats, baggage and cargo compartments: name, kind (Pax, Baggage, Cargo), arm, maximum weight, seats. |
| CG envelope | Forward and aft limits at several gross weights; limits between rows are interpolated. The graph beside the table shows them while you type. |

A weight left at 0 comes from the [aircraft file](Aircraft-Files.md#which-value-is-used) of the type; the field shows it as *From file: ...*. Enter arms, stations and the envelope from your aircraft's documentation to enable the CG check.

**Kilograms or pounds.** *File → Settings... → Loads in* chooses the unit for passengers, bags, cargo and the maximum payload of an aircraft: in the forms, on the briefing, in the cockpit and in the plan that is sent to SimBrief. *Fuel and Weights in* does the same for fuel and aircraft weights, which are in pounds at first; with kilograms, the fuel volume is in litres. The Fleet Registry form and the aircraft files with their tables stay in pounds.

**From X-Plane.** While the program is connected to X-Plane, a button takes the weights of the loaded aircraft: BOW is its empty weight and one pilot, MTOW its maximum weight. Add a second pilot, bags and catering yourself. The check before the takeoff (below) compares both: another type, a BOW that leaves no room for a crew or is far too high, or another MTOW.

**Before takeoff.** As long as the followed mission has not taken off, the program compares the aircraft in X-Plane with the plan: is it at the departure airport, is the planned fuel on board, is it over its takeoff weight or its landing weight on arrival, is the load the planned one. The line *Before Takeoff* of the *Live Flight* tab, the tablet and the window in the cockpit (in amber) say what is not as planned, and the program says it once more when the aircraft leaves the stand.

Checks when saving, with the aircraft's own weights completed by the file: BOW below MTOW, MLW not above MTOW, max ramp not below MTOW, MZFW above BOW.

Aircraft without weights still work; the weight checks are then skipped and the briefing says so.

## How the load is computed

- **Passengers**: each passenger's body weight plus baggage (kg on screen, converted per passenger to lb).
- **Baggage and cargo**: the mission payload.
- **Fuel**: the required fuel from the fuel plan.
- Passengers fill the Pax stations front to back; baggage and cargo go to their compartments. Compartment limits are checked.

X-Plane's *empty weight* is not the BOW: it has no crew. The zero fuel weight of the briefing is therefore higher than X-Plane's empty weight by the crew and the load.

## The four checks

| Condition | Weight | Limit |
|---|---|---|
| Zero fuel | BOW + passengers + baggage + cargo | MZFW |
| Ramp | Zero fuel + total fuel | Max ramp |
| Takeoff | Ramp − taxi fuel | MTOW |
| Landing | Takeoff − trip fuel | **MLW** |

For each condition the briefing shows the weight, the limit, the margin and (with an envelope) the CG and its limits. Over a limit, or CG outside the envelope, is a **danger** alert. A mission that is fine at takeoff can still be too heavy to land after a short flight: that is the landing check.

**The loading graph.** For an aircraft with arms and an envelope, the briefing and the mission form draw the limits as an area, with the centre of gravity across and the weight upwards. The solid line is the flight, from the takeoff (TOW) to the landing (LDW); the dotted line goes on to the aircraft without fuel (ZFW). A point in red is over a weight or outside the limits.
