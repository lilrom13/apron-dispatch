# Alerts reference

Alerts appear on the briefing, the state line of the briefing tab and the operations board. **Danger** alerts ask for confirmation before Briefed or Released; **warnings** and **info** are shown only.

| Alert | Level | Cause |
|---|---|---|
| SAME DEPARTURE & ARRIVAL | Warning | Departure and arrival are the same airport. A local flight needs an entered flight time for its fuel. |
| NO AIRCRAFT ASSIGNED | Info | The mission has no aircraft. |
| EXCEEDS AIRCRAFT RANGE | Danger | Route longer than the aircraft's range. [Plan Fuel Stop](Missions-and-Lifecycle.md#a-fuel-stop-on-the-way) finds an airport on the way. |
| NEAR MAXIMUM RANGE | Warning | Route uses most of the aircraft's range. |
| PAX CAPACITY EXCEEDED | Danger | More passengers than seats. |
| MAX PAYLOAD EXCEEDED | Danger | Passengers, baggage and cargo above the payload limit. |
| INSUFFICIENT FUEL | Danger | Required fuel above usable capacity. |
| ROUTE IS FOR OTHER AIRPORTS | Danger | The departure or the arrival was changed after the route was attached. The old route is not used for the distance, the fuel, the map and the briefing: attach a new one, or clear it. |
| FUEL WITHOUT A ROUTE | Warning | No route is attached: the fuel is for the straight line between the airports and 10 % more. |
| FUEL IS A CATEGORY ESTIMATE | Warning | No aircraft file for the type, or one without climb, cruise and descent tables: trip fuel and reserve are typical figures for the category. |
| MZFW EXCEEDED | Danger | Zero-fuel weight above MZFW. |
| MAX RAMP WEIGHT EXCEEDED | Danger | Ramp weight above maximum ramp weight. |
| EST. MTOW EXCEEDED | Danger | Takeoff weight above MTOW. |
| MLW EXCEEDED | Danger | Landing weight above MLW. |
| CG OUT OF LIMITS | Danger | CG outside the envelope at one of the conditions. |
| COMPARTMENT LIMIT | Warning | A load station above its maximum weight. |
| SHORT DEP / ARR RUNWAY | Warning | Planned runway shorter than the aircraft minimum. |
| UNKNOWN DEP / ARR RUNWAY | Warning | Planned runway not found or closed. |
| NIGHT, AND NO RUNWAY LIGHTS (DEP / ARR) | Warning | It is dark when you leave or land, and the planned runway has no lights in the runway list. |
| AIRPORT NOT OPEN AT THAT TIME (DEP / ARR / ALTN) | Warning | The flight is there outside the [opening hours](Runways.md#opening-hours) of the airport. The text has the time it opens. |
| ... CLOSES ... MIN AFTER THE ARRIVAL / DEPARTURE | Info | Less than half an hour is left before closing time. |
| RUNWAY CLOSED AT DEPARTURE / ARRIVAL / ALTERNATE | Warning | A [notice](Runways.md#notices-notam) closes a runway when the flight is there. |
| DEPARTURE / ARRIVAL / ALTERNATE AIRPORT CLOSED | Danger | A notice closes the airport, or all of its runways. |
| NO RUNWAY DATA | Info | Airport without runway list. |
| SHORT ALT RUNWAY | Warning | Alternate runway shorter than the aircraft minimum. |
| DEP / ARR CROSSWIND LIMIT | Danger | Crosswind (gusts included) on the planned runway above the aircraft limit. |
| DEP / ARR TAILWIND LIMIT | Danger | Tailwind above the aircraft limit. Choose another runway. |
| DEP / ARR TAILWIND | Warning | Any tailwind component below the limit. The text says whether the takeoff or landing distance counts it. |
| DEP / ARR VARIABLE WIND | Warning | Variable wind strong enough to exceed the crosswind limit on any runway. |
| LIFR AT DEP / ARR | Warning | Low IFR conditions. |
| LIFR AT ALT | Warning | Low IFR conditions at the alternate. |
| IMC AT ARR AND ALT | Warning | The arrival is IFR or worse, and the alternate is IFR too. |
| IMC AT ARR WITHOUT ALTERNATE | Warning | IFR or worse at the arrival and no alternate planned. |
| T/O OUTSIDE CHART | Danger | Weight, pressure altitude or temperature outside the takeoff table of the [aircraft file](Aircraft-Files.md). |
| NO TAKEOFF FIGURE | Danger | The aircraft file has no takeoff table for the flaps and anti-ice of the mission. |
| ICING AT DEP, ANTI-ICE OFF | Warning | Rain, snow or fog at 10 °C or colder at the departure, and [anti-ice](Fuel-and-Performance.md#anti-ice) is off in the mission. |
| BURNS MORE FUEL THAN PLANNED | Warning | The last flights of the aircraft burned at least 5 points more than its [burn correction](Fuel-and-Performance.md#real-fuel-burn) says. |
| BURNS LESS FUEL THAN PLANNED | Info | The same, but less: you carry fuel you do not need. |
| FUEL WITHOUT ANTI-ICE | Warning | Anti-ice is on, but there are no climb and descent figures for it, so the fuel is too low. |
| CRUISE FUEL WITHOUT ANTI-ICE | Warning | Anti-ice is on, but the aircraft file has no `antiIceFuelFactor`. |
| CLIMB LIMIT NOT KNOWN | Warning | The aircraft file has takeoff weight limits for the climb, but not for these flaps and anti-ice. |
| TAKEOFF WAT LIMIT | Danger | The takeoff table gives no figure for this weight, altitude and temperature. |
| T/O FIELD LENGTH | Danger | Required takeoff field length longer than the runway. |
| TAKEOFF CLIMB LIMIT | Danger | Takeoff weight above the one that still climbs well enough with one engine. |
| TAKEOFF / LANDING FIGURE INCOMPLETE | Warning | The aircraft file has no figures for the wet or sloping runway. The distance is too short. |
| RUNWAY MAY BE COVERED | Warning | Snow or ice in the METAR and no surface chosen. The distances are for a wet runway. |
| NO LANDING FIGURE | Danger | Weight, altitude, temperature, tailwind or surface outside the landing table, or no figures for the landing flaps. |
| LANDING DISTANCE | Danger | Landing distance longer than the runway. |
| LANDING MARGIN | Warning | The runway is shorter than the planning distance (landing distance × 1.67, more when wet). |
| LANDING WEIGHT LIMIT | Danger | Landing weight above the limit for a go-around with one engine or for the brakes. |
| AIRPORT TOO HIGH | Danger | Pressure altitude above the limit of the aircraft type. |
| CRUISE LEVEL TOO HIGH | Danger | The flight plan cruises above the limit of the aircraft type. |
| AIRCRAFT FILE CHANGED | Warning | The [aircraft file](Aircraft-Files.md) is not the one the briefing was signed with. Sign or release again after checking the figures. |
| AIRCRAFT DOUBLE BOOKED | Danger | The aircraft flies another mission at the same time. Drafts and cancelled missions do not count. |
| CREW DOUBLE BOOKED | Danger | The captain or first officer flies another mission at the same time. |
| AIRCRAFT NOT AT DEPARTURE | Warning | The aircraft's mission before this one ends at another airport. |
| SHORT TURNAROUND | Warning | The aircraft lands less than the [least time on the ground](Airline-and-Crew.md#limits-of-the-airline) before this flight, or after its departure time. A flight that was recorded counts with its real arrival, so a delay shows on the next flight. |
| LICENCE / MEDICAL EXPIRED | Danger | The date in the [crew list](Airline-and-Crew.md) is before the day of the flight. |
| LICENCE / MEDICAL EXPIRES SOON | Info | Less than 30 days after the flight. |
| LANDING CURRENCY | Info | A flight with passengers, and fewer than three landings of the captain in the logbook in the 90 days before. Only for captains who have flights in the logbook, which gives the landings of a flight to its captain. |
| NIGHT CURRENCY | Info | A flight with passengers that lands at night, and no night landing of the captain in the logbook in the 90 days before. As above, only for captains who have flights in the logbook. |
| CREW DUTY TOO LONG | Warning | A pilot is on duty for more than 13 hours, from an hour before the first flight to half an hour after the last. Flights with less than 10 hours of rest between them are one duty. The [limits](Airline-and-Crew.md#duty-limits) are yours to set. |
| CHEAPER FUEL AT DEPARTURE | Info | Only with [Money](Airline-and-Crew.md#money): it pays to take fuel for the next flight along. |
| CREW FLIGHT HOURS | Warning | More than 100 hours of flight in the 28 days up to the end of this flight. |
| FORECAST LIFR / IMC ... | Warning | The same as the alerts for low clouds and visibility above, but from the [TAF for the time you are there](Weather.md#the-forecast-for-your-arrival). |
| ALTERNATE NEEDED | Warning | No alternate, and the TAF has a ceiling below 2,000 ft or less than 3 SM within an hour of the arrival. |
| BELOW THE AIRLINE'S WEATHER MINIMUMS (DEP / ARR / ALT) | Warning | The ceiling, the visibility or the wind breaks a [limit of your airline](Airline-and-Crew.md#limits-of-the-airline). The text says which one, and whether the METAR or the TAF was used. |
| THUNDERSTORMS FORECAST AT DEP / ARR | Warning | The TAF has thunderstorms or CB within an hour of the departure or the arrival. |
| FORECAST CROSSWIND / TAILWIND AT DEP / ARR | Warning | The wind of the TAF is above the crosswind limit on the planned runway, or gives 5 kt or more of tailwind. |
| STORMS ON THE ROUTE | Warning | Storm clouds reach the flight path, in the climb, the cruise or the descent, see [Weather](Weather.md#along-the-route). |
| TURBULENCE ON THE ROUTE | Warning / Info | Severe / moderate turbulence within 2,000 ft of the flight path, in the climb, the cruise or the descent. |
| MAINTENANCE OVERDUE | Danger | The aircraft has an overdue inspection. |
| MAINTENANCE DUE BEFORE ARRIVAL | Danger | An inspection falls due during the flight: too few hours or landings left, or the due date is before arrival. The planned flights of the aircraft that leave before this one count too; drafts do not. |
| MAINTENANCE DUE SOON | Warning | The aircraft has an inspection due soon. |
| DEFECT NOT CLEARED | Danger | The [technical log](Maintenance.md#technical-log) has a defect that is neither fixed nor deferred. |
| DEFECT PAST ITS DATE | Danger | A deferred defect has to be fixed before this flight lands. |
| CRUISE ABOVE THE LIMIT OF A DEFECT | Danger | A deferred defect limits the flight level, and the planned cruise is higher. |
| DEFERRED DEFECT | Warning / Info | The aircraft flies with a deferred defect. A warning when it has a restriction. |
