# Missions and lifecycle

![Missions](../images/02-missions.png)

## Creating a mission

**New Mission** (or `Ctrl+N`) opens the mission dialog:

![Mission dialog](../images/dialog-mission.png)

The form has two steps, in the order of the work:

1. **Flight Details**: identification, passengers, payload, crew and notes. **Go to Flight Planning** opens the next step.
2. **Flight Planning**: weather, routing and planning, and the fuel for that route, next to a [map of the flight](#the-map-of-the-flight). **Generate Mission** saves it. **Back to Flight Details** loses nothing.

When you edit a saved mission, **Generate Mission** is on both steps, so a small correction does not need the second one.

- **Code**: generated as `VA-YYMM-NNN`, starting with the code of [your airline](Airline-and-Crew.md), and unique; you can change it, but two missions can never share a code.
- **Type**: Charter, Cargo / Payload, Owner Flight and others.
- **Route**: departure, arrival and optional alternate from your airport directory, ETD in UTC. Below it stand the local times at both ends, with sunrise and sunset, and *NIGHT* when it is dark there.
- **Runways & parking stands**: *Auto* or a specific runway end for departure and arrival, plus optional **Departure Stand** and **Arrival Stand** (with **Load XP Stands** to import from X-Plane `apt.dat`), or *Any available stand*. The arrival stand is the plan: after landing, any stand of the arrival airport completes the mission. The runway list comes from the runway database (see [Runways](Runways.md)). A runway from a flight plan that the database does not know is kept and marked *(not in runway data)*.
- **Flaps and anti-ice**: for aircraft with an [aircraft file](Aircraft-Files.md), see [Takeoff performance](Fuel-and-Performance.md#takeoff-performance).
- **Aircraft and crew**: aircraft, PIC and SIC (picked from your crew list or typed), FBOs, catering, ground transport, notes. The terminals (FBO) of earlier missions at the airport are offered while you type; a field left empty means the preferred one of the airport, shown in grey.
- **Passengers**: name, role, baggage and body weight, in kilograms or pounds ([your choice](Weight-and-Balance.md)). Rows without a name are ignored in totals. Names from earlier missions are offered while you type, and fill in the rest of the row. **Import CSV...** adds a list saved from a spreadsheet, with a first line of column names (`name` or `first name` and `last name`, `role`, `document`, `baggage`, `weight`, `notes`, in any order). A weight can name its unit, as in `Weight (lb)` or `185 lb`.
- **Payload**: cargo weight and description.
- **Fuel**: worked out from the attached route, with an optional **Extra Fuel** (see [Fuel plan](Fuel-and-Performance.md#fuel-plan)). Make the [route](#the-route) first: without it, the fuel is for the straight line and 10 % more.

The dialog shows a live summary: distance, flight time, fuel and the weight and balance result. Problems appear as alerts on the briefing (see [Alerts reference](Alerts-Reference.md)).

New missions start as **Draft** or **Scheduled**; they can never be created already signed.

## Starting from a Little Navmap plan

**Open Flight Plan** (`Ctrl+O`) reads a `.lnmpln` file. On Windows, after the setup, a right-click on the file offers *Open with > Apron Dispatch* too; when the program runs already, that copy takes the file. From the plan come: departure, destination, alternate, cruise altitude, route string, SID/STAR and the planned runways. Dropping the file on the window does the same.

- Airports from the plan that are not in your directory are proposed as **[NEW]** airports. They are saved only if you save the mission and only if the mission still uses them.
- The plan's runways become the mission's planned runways.
- The great-circle distance is replaced by the route distance of the plan.

You can also load a plan into an existing mission: **Edit**, then **Open LNM Flight Plan**.

## The route

The second step of the form needs nothing but X-Plane on the same computer:

- **Find a Route** looks for the shortest way along the airways at the cruise level of the flight. It starts with a published departure (SID) for the planned runway and ends with an arrival (STAR), when the airports have them. Where there is no airway, such as over an ocean, it goes direct.
- **Type a route** and press `Enter` or **Use**: points, airways, and the names of a departure and an arrival, for example `NOVA1A NOVAN UM133 ABUDA DCT 47N005E`. A route copied from a website works too; airports, levels and speeds in it are left out. When a name is wrong, the program says which one. A route that is there can be corrected in the same field.

Both use X-Plane's navigation data (`Custom Data` first, then `Resources/default data`), so the route fits the FMC of your aircraft. Look at it on the map before you take it: *Find a Route* does not know closed airspace, the rules of real flow control, or the best wind. For those, plan in SimBrief or Little Navmap.

A departure and an arrival belong to a runway. When you change the runway afterwards, find the route again.

## Find a flight

No idea where to fly? **Mission → Find a Flight...** (`Ctrl+F`) offers up to twelve flights of made-up customers, from a board meeting to an organ transport.

- Each one starts where the aircraft is after its last flight, or at its home base, and goes to an airport of your directory that is in reach and has a runway that is long enough.
- Only flights without a red alert are shown: the load fits, and there is fuel for it.
- Choose the aircraft and the longest flight time, or ask for **Other Offers**.
- With [Money](Airline-and-Crew.md#money) switched on, the list shows what the customer pays and what is left of it. Some pay better than others.
- **Take This Flight** opens it as a new mission with its passengers and cargo. Nothing is saved before you save the mission.

![Find a Flight](../images/dialog-offers.png)

## The route in X-Plane

With the cockpit plugin and X-Plane 12.1 or newer, press **LOAD FLIGHT PLAN** in its [window](Cockpit-Plugin-and-Weather-Watch.md#cockpit-plugin-views): the route goes straight into the FMS. Without it:

**Mission Briefing → More → Send Route to X-Plane** writes the route of the mission into X-Plane's folder `Output/FMS plans`, from where the FMC and the GPS units load it. The plan has the code of the mission without its dashes, for example `VA2612005`:

- **FMC**: type the name into *CO ROUTE* on the route page.
- **G1000, GNS 430 and 530**: choose it in the flight plan catalog.

The route goes from point to point. The SID and the STAR are included when X-Plane's navigation data has them; the program says which ones you have to choose in the cockpit. A later *Send* writes over the plan of the same mission. X-Plane needs to be on the same computer.

## Airport charts

**Mission Briefing → More → Airport Charts on the Web** opens the charts of the departure, the arrival or the alternate in your browser. The [tablet page](Live-Flight-Map.md#on-an-ipad-tablet-or-phone) has the same links at the top of its *Plan* page.

The website is your choice, in **File → Settings... → Chart Website**: the address of an airport's page, with `{icao}` in place of the code. It starts with ChartFox, a free website with charts for simulators, which may ask you to sign in. Leave the field empty for no links. Apron Dispatch only opens the page; it does not read or keep any chart.

## Starting from a SimBrief plan

**Mission → Import from SimBrief...** asks for a SimBrief Pilot ID or user name, and starts a mission from the latest flight plan of that pilot: airports, alternate, runways, route, cruise level and departure time. The pilot ID of the default captain is filled in when it is in the [crew list](Airline-and-Crew.md).

- The aircraft with the same registration is chosen, else the first one of the same type.
- Flight time, trip and block fuel, zero-fuel and takeoff weight of the SimBrief plan are written in the mission's notes. The briefing has both, so you can compare. The program still makes its own fuel plan.
- The NOTAMs in the plan are kept as [notices](Runways.md#notices-notam) of the airports, and a closed runway is not used.
- Passengers and cargo are not taken over.
- Only the ID goes to `www.simbrief.com`, and only when you ask for the import.

## Planning in the mission form

Everything the flight needs is planned in the mission form (**New Mission**, or **Edit** from the operations board), and **Generate Mission** saves it. The briefing then shows the mission as it is: to change it, go back to **Edit**.

- **Departure, arrival and alternate** can be typed: an ICAO or IATA code, a name or a city. The airports of the directory that match are suggested as you type; what matches nothing goes back to the airport chosen before.
- **Suggest...**, next to the alternate, lists the airports from 15 to 250 NM around the destination with a paved runway that is long enough for the aircraft, the nearest first. Each has the fuel it needs from the destination, and the flight category and the wind of X-Plane's report; airports in IFR or LIFR weather come last. One that is not in your directory yet is added when you save the mission.
- **Fetch X-Plane Weather** and **Fetch Real-World Weather** save the mission as it is, then get the weather and show what it means for the flight: the runways for the wind, the hazards on the route and the best cruise level (see [Weather](Weather.md#the-weather-section-of-the-form)). The runways left on *Auto* are then chosen for the wind.
- **Plan in Little Navmap** opens Little Navmap with the departure, the destination, the runways of the form (planned, else for the wind) and the route when there is one. An open Little Navmap gets it too, replacing the plan it shows without asking to save it. Calculate the route there, save it, then bring it in with **Open LNM Flight Plan**. Little Navmap is looked for in `C:\Program Files\Little Navmap`; elsewhere you are asked once where `littlenavmap.exe` is.
- **Plan in SimBrief** opens SimBrief in your browser, filled in from the form: airports, aircraft type and registration, departure time (UTC), route and level, planned runways (not *Auto*), passengers, and the zero-fuel weight of the weight and balance (else the cargo: SimBrief ignores cargo when it gets a zero-fuel weight). Weights are in kilograms. You must be signed in to SimBrief there. Generate the plan, then:
- **Get SimBrief Plan** takes your latest SimBrief plan into the form: route, level, runways, alternate, departure time, and SimBrief's flight time, fuel and weights in the notes (replacing those of an earlier plan). A plan for other airports is refused.

**Generate Mission** asks before saving a mission without an aircraft, without weather or without a route.

### The map of the flight

![Flight planning](../images/dialog-mission-planning.png)

*The wind in the picture is made up, on the plain grid that needs no internet.*

The map shows the route with its waypoints, the alternate, and the airports with their flight category and wind once the weather is fetched. It follows every change in the form.

- **Weather** chooses what to see on it: rain and clouds, cloud cover, tops and base, storms, turbulence, visibility, wind or temperature, with the level next to it. These are the layers of the [live map](Live-Flight-Map.md#choosing-the-weather-layer), from the forecast files that X-Plane downloads, so they need no *Fetch*. Without files for the time, the map says so. It also says when the forecast is not for the time of the flight.
- **Fit Route**, the mouse wheel and dragging move the map. **Show on Map** turns the airports, wind barbs and waypoints on and off, and has the map styles.
- Drag the line between the form and the map to give one of them more room.

## Statuses

| Status | Meaning | Next |
|---|---|---|
| Draft | Being planned | Scheduled, Briefed, Cancelled |
| Scheduled | Planned, not yet checked | Briefed, Draft, Cancelled |
| Briefed | Checked and signed by the dispatcher | Released, Scheduled, Cancelled |
| Released | Dispatch release issued (release code) | In Flight, Briefed, Cancelled |
| In Flight | Airborne | Completed (through post-flight), Released |
| Completed | Actuals recorded | (final) |
| Cancelled | Cancelled | Draft |

Change the status from the **Status** button on the Mission Briefing tab. Only the moves in the table are offered.

Rules enforced by the app:

- **Briefed** and **Released** need a dispatcher name in **File → Settings...**.
- Moving to Briefed or Released with **danger** alerts asks for confirmation.
- Releasing also asks when the weather is missing or older than 90 minutes, or when an airport has no runway data.
- **Completed** is reached by recording post-flight data manually or via automatic end-of-mission detection when flying in X-Plane (see [Post-flight and logbook](Post-Flight-and-Logbook.md)).
- Releasing generates a release code and stamps the sign-off with the dispatcher, PIC and time.

### The next step

The summary under the list of the Operations Board says what the selected mission needs next, with a button that does it: choose an aircraft, attach a route, solve a danger alert, fetch the weather, sign, release, record the flight. It is advice; every step can still be done in another order. The weather comes in the last 24 hours before the departure, because earlier it says nothing about the flight.

## Editing a signed mission

The app keeps a fingerprint of everything that affects the plan: code, type, airports, aircraft, ETD, crew, passengers, payload, planned runways, flaps, anti-ice and the flight plan (route, cruise level, distance). If you edit a **Briefed** or **Released** mission and the fingerprint changes, the mission goes back to **Scheduled** and the sign-off is cleared, so a printed release can never disagree with the data. Editing notes, FBO, catering or ground transport, or fetching weather, does not withdraw it. If the edit was a mistake, **Edit → Undo** brings back the mission with its sign-off. **More → Change History...** on the Briefing tab lists what was changed, when, and by which dispatcher; the last 60 changes are kept with the mission.

## The briefing sheet

![Mission briefing](../images/03-mission-briefing.png)

Sections:

1. Flight routing and schedule.
2. Runways and weather.
3. Aircraft, crew and handling.
4. Passengers and payload.
5. Weight and balance.
6. Fuel plan.
7. Takeoff data and flight profile, for aircraft with an [aircraft file](Aircraft-Files.md).
8. Alerts.
9. Post-flight actuals (when recorded).
10. Sign-off.

**Print...** and **Export PDF...** do what they say; every page has the mission code and its number. **More** has the rest: a trip sheet, copy as text, text size, and a raw teletype (ACARS style) printout.

### Trip sheet for the passengers

**More → Trip Sheet for the Passengers (PDF)...** saves a page to give to your passengers: the date, the times and the terminal (FBO) at both ends, the flight time, the aircraft, the crew, the names on board, the catering and the ground transport. A [trip](#more-than-one-flight) has all its flights on it. The times are local ones; where the time zone is not sure the sheet says so, and you can enter it in the airport's window. It shows no weights, no document numbers and no notes of the dispatch.

![First page of the printed release](../images/briefing-print.png)

### Navigation log

With a route attached, the *Proposed Route* section has a line for each waypoint:

| Column | Meaning |
|---|---|
| VIA | Airway to the waypoint, or *DCT* |
| TRK | True track from the waypoint before |
| LEG NM, TOT NM | Distance of the leg, and from the departure |
| LEVEL | Where the planned climb, cruise and descent put you there |
| ETO | Planned time over it, from the ETD and without taxi like the ETA |
| FUEL LB | Fuel on board there, when you load what the fuel plan says |
| MIN LB | The least you need there: the rest of the trip, the alternate and the reserve. With less, land earlier or change the alternate. |
| ACTUAL | Empty, for your own notes |

The climb, the cruise and the descent are counted at their own rates from the aircraft file. Without one, time and fuel are spread evenly over the distance. Of the 10 minutes for the departure and the approach, three are before the first waypoint and the rest before the landing.

## The best time to leave

**Compare Departure Times...** (right-click on a mission, or *Compare...* next to the departure time in the mission form) works the mission out for many times of departure and shows the alerts of each:

![Compare Departure Times](../images/dialog-departure-times.png)

- Weather from the TAFs, [opening hours](Runways.md#opening-hours), night and runway lights, other flights of the aircraft and the crew, rest and duty: everything that depends on the time counts.
- Green times have no alert, brown ones a warning, red ones a danger. Point at a line for the details. What is wrong at every time, for example a load that is too heavy, stands once below the list.
- **BEST** has the fewest alerts and is the nearest to the planned time. **Depart Then** moves the mission to the selected line, and offers to move the later legs of its trip with it.

## Setting up the flight in X-Plane

**Set Up in X-Plane...** (right-click on a mission, or *More* in the briefing) puts your aircraft on its stand in X-Plane, so that you need not look for the airport, the stand and the time there. It needs **X-Plane 12.4** or newer on the same computer.

![Set Up in X-Plane](../images/dialog-set-up-xplane.png)

- **Aircraft**: the aircraft that are installed in X-Plane, those of the right type first. The choice is kept with the aircraft of your fleet.
- **From**: the planned stand, else the planned runway, else the best one for the wind. You can choose any other of the airport.
- **Time**: half an hour before the planned departure, or the real time. The real time is preselected when the departure is less than two hours away.
- When X-Plane is running, this **ends the flight that is loaded there**. When it is not, X-Plane is started with the new flight.
- X-Plane chooses the fuel and the load. **APPLY LOAD** in the [cockpit window](Cockpit-Plugin-and-Weather-Watch.md) then loads those of the mission.

This part is new and uses an interface that is new in X-Plane too. If X-Plane stops while it loads the flight, start X-Plane again from this window: it then gets the flight at its start.

## The flight plan for VATSIM and IVAO

**More → ATC Flight Plan...** (on the mission lists and in the briefing) writes the flight plan in the ICAO form that air traffic control reads:

![ATC Flight Plan](../images/dialog-atc-plan.png)

- Aircraft, times, speed, level, route, destination and alternate come from the mission.
- **Callsign** is the registration without its hyphen. For an airline, type its three letters and a number. The callsign, the **Equipment** and **PBN** stay with the aircraft when you change them. The usual equipment is that of a modern jet or turboprop; the tooltips explain the letters.
- **Open in VATSIM** opens VATSIM's page with the plan and the fuel endurance filled in. You check it and file it there.
- **Copy and Open IVAO** copies the plan and opens IVAO's flight plan page, where you paste it into the import.

Below the plan the window says what is still missing, for example a route.

## More than one flight

- **Week View** on the Operations Board shows a week of the fleet, a row for each aircraft, with times in UTC. A red frame marks a mission with a danger alert. Click a mission for its summary, double-click it for its briefing.
  - **Drag** a draft or a scheduled mission to the left or the right for another time (on the quarter hour), up or down for another aircraft. `Esc` lets go of it, `Ctrl+Z` brings it back. A mission that is briefed stays where it is: set it back to *Scheduled* first.
  - **By Pilot** shows a row for each pilot instead, so you see who flies when.

![Week view](../images/operations-week.png)

- **Mission → New Trip...** (`Ctrl+T`) plans several legs in one go: type the airports in order, for example `LFPB LFMN LSGG LFPB`, choose the first departure, the time on the ground, the aircraft and the crew. The table shows the times, the distances and the danger alerts of every leg as you type. *Create Missions* makes a draft of each leg, with a [route](#the-route) where X-Plane's navigation data has one.
- **Add Next Leg...** (under **More**, or with a right-click) starts a mission from where this one ends, with the same aircraft and crew, 45 minutes after the arrival. It joins the same trip.
- The legs of a trip belong together: the lists show *Leg 2/3* in front of the title, and the briefing and the tablet page list all legs with their times. When you change the departure time of a leg, you are asked whether the later legs move by the same time. Legs that were briefed or released have to be signed again then. A cancelled leg leaves the trip.
- Missions are checked against each other: an aircraft or a pilot in two places at once, and an aircraft that is not where the mission starts. See the [alerts](Alerts-Reference.md).

![New Trip](../images/dialog-trip.png)

### A fuel stop on the way

**More → Plan Fuel Stop...** helps when a flight is too long for the aircraft, or when it is heavy with passengers. The window lists airports on the way with a runway that is long enough and both legs in range. Each one shows both legs, the detour, the whole time with the time on the ground, the fuel to load for each leg and, when the program [counts money](Airline-and-Crew.md), the price of the fuel. Stops where a leg raises a danger alert are at the end, in red, with the reason.

![Plan Fuel Stop](../images/dialog-fuel-stop.png)

**Land There** makes two legs of the mission. The passengers and the load fly on with the second leg, which becomes a mission of its own in the same trip. The alternate and the terminal of the arrival move to it, and an agreed price is shared by the distance. Both legs need a new route, and the first one an alternate. An airport that is not in your directory yet is added. **Edit → Undo** takes it all back. A mission that is briefed already cannot be split.

### Regular flights

**More → Repeat...** on the Missions and Operations tabs plans a mission again on the days of the week you tick, between two dates, at the same time (UTC) with the same aircraft, crew and route. For a leg of a trip it repeats the whole trip if you like. The copies are *Scheduled* (or *Draft* like the original), without weather and sign-off, and without passengers unless you ask for them. Days on which the flight is planned already are left out, so you can extend a timetable later with the same command. At most 100 missions at once; **Edit → Undo** takes them all back in one step.

### The schedule in your calendar

**File → Export Calendar...** writes the flights still to come to an `.ics` file. Open it with the calendar of your phone or PC: each flight is an appointment with its times, airports, aircraft and crew, in your local time. Import a new file after changes: calendar programs know the flights by their number and move them. A flight that you cancelled or deleted has to be removed there by hand.
