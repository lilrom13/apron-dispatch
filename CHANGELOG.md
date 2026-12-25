# Changelog

## Unreleased

### Added

- **Checklists in the cockpit**: the plugin has a checklist window (button **CHECKLISTS**, or *Plugins > Apron Dispatch*) with the normal and emergency checklists of the mission. **READ OUT** says one item at a time and waits for you. Bind *check*, *next item*, *say again* and *go back* to keys or joystick buttons in X-Plane's settings.
- **Emergency checklists**: write the emergency procedures of an aircraft in its new tab **Emergency**. On the tablet, the **Emergency** button of the Checklists page shows them. An aircraft file can also hold them, as `emergencyChecklists`.

## 0.3.0-beta.1 (2026-12-23)

### Added

- **Cockpit plugin `v0.6.13`** has its part of what follows. Update it from *File > Settings*, with X-Plane closed.
- **Flight debrief**: a completed flight against its plan. It shows how late or early it left and landed and what caused it, the fuel at each point with what was used and left above the final reserve, the time, distance and fuel of each phase, the takeoff and the landing (landing rate, G, bounces, speed at 50 ft against VREF, runway, wind, weight), and a diagram of the altitude and the fuel. Open it from the *Pilot Logbook*, the briefing's *More* menu, or the live tab, where it takes the place of *Record Post-Flight...* once the flight is completed. Flights recorded by earlier versions show only what they have.
- **Planning in the mission form**: the departure, arrival and alternate can be typed, with the matching airports suggested. The form has *Plan in Little Navmap* (the airports and the runways for the wind, ready to calculate the route), *Plan in SimBrief* (SimBrief filled in from the form) and *Get SimBrief Plan* (the generated plan back into the form). *Save* is now *Generate Mission*, and asks before saving a mission without aircraft, weather or route.
- **Mission form in two steps, with a map**: first the flight details, then *Go to Flight Planning* for the weather and the route next to a map of the flight. The map shows the route, the alternate and the airports with their weather, and the weather layer you choose: rain, clouds, storms, turbulence, visibility, wind or temperature.
- **Weather in the mission form**: a section of its own with *Fetch X-Plane Weather* (the weather X-Plane flies in, for its time) and *Fetch Real-World Weather* (the real reports of now, whatever X-Plane is set to). It shows the source, each airport's wind with the runway for it, the storms and turbulence on the route with the nearest waypoint, and the cruise level with the least headwind and the fewest hazards, within 6,000 ft of the planned one.
- **Linux package**: every release and every CI build now also has a Linux download next to the Windows one: an AppImage with Qt inside, which runs without installing Qt, and the X-Plane plugin for Linux (`lin_x64`), to copy into X-Plane's `Resources/plugins/`.
- **Navigation log with times and fuel**: the briefing shows for every waypoint the track, the level in the climb, cruise and descent, the planned time and fuel on board, and the least fuel you need there for the rest of the trip, the alternate and the reserve, with room to write down the actual time and fuel. It replaces the coordinates. The tablet page has it as a card, and the text briefing as a table.
- **Fuel to plan in flight**: the live view and the tablet page say how much more or less fuel you have than planned at this point, and what will be left at the landing.
- **Checklists on the tablet**: the iPad view has a new page with the checklists of the aircraft, to tick off with a finger. You write them as plain text in the aircraft window, and the speeds, fuel, flaps, runways and QNH of the mission are filled in. There are standard ones to start from.
- **Duty and rest of the crew**: a mission warns when a pilot would be on duty for too long without a full rest, or fly too many hours in 28 days. Set the limits in *Airline → Airline Profile and Crew*, or switch them off.
- **Trips**: *Mission → New Trip...* plans several legs in one go from a line like `LFPB LFMN LSGG LFPB`. The legs stay together: the lists show *Leg 2/3*, the briefing and the tablet page show the whole trip, and when the departure of one leg changes the later ones can move with it. *Add Next Leg...* adds to the trip.
- **Flight statistics**: *Statistics...* in the *Pilot Logbook* shows the block hours of each month, and the landing rate, the punctuality and the fuel against the plan of the last 40 flights, for all flights or for one pilot, one aircraft or the last months. A double-click opens the debrief of a flight.
- **Open with Apron Dispatch**: the setup file offers the program for Little Navmap's flight plans (`.lnmpln`) in the *Open with* menu of Windows. Starting the program a second time brings the running one to the front, and hands it the file.
- The handwritten notes on the tablet have a form behind them, with a box for every part of the ATIS, the clearance, the taxi route and the approach. *Form* takes it away.
- **A new flight from one line**: type `LFPB LSGG 1400`, `LBG GVA tomorrow 0830` or `LFPB LFMN 24/12 F-HVLD` in *Edit > Go To...* (`Ctrl+K`) and press Enter; the mission form opens with the airports, the time (UTC) and the aircraft filled in.
- **LOAD FLIGHT PLAN** in the cockpit window puts the route of the mission into the aircraft's FMS (X-Plane 12.1 or newer), and shows the alternate and the altitude to type in X-Plane's own flight plan form.
- The cockpit plugin writes its version and the buttons you press to X-Plane's `Log.txt`, so that a crash is easier to explain.
- **One checklist at a time on the tablet**: choose it at the top, and it fills the page with larger lines. When it is complete, a button opens the next one.
- **Fuel and weights in kilograms**: *File > Settings > Fuel and Weights in*, for the forms, the briefing, the debrief, the tablet and the cockpit. The fuel volume is then in litres. Aircraft files stay in pounds.
- **Crew Overview...** in the *Airline* menu: where each pilot is, when they are rested, their next flight, hours, landings and papers.
- **Set Up in X-Plane...** puts the aircraft of a mission on its stand in X-Plane 12.4 or newer, at the time of the mission. X-Plane is started when it is not running.
- **Compare Departure Times...** shows the alerts of a mission for every hour around the planned one (weather, opening hours, night, crew, aircraft) and the best of them.
- **Opening hours** of an airport (`Mon-Fri 07:00-20:00`, `SR-SS`): a mission that is there at another time gets an alert with the earliest departure that fits.
- **ATC Flight Plan...** writes the ICAO flight plan of a mission, to copy or to open in VATSIM or IVAO, with the callsign and equipment of the aircraft.
- The flight debrief can be **saved as a PDF** of one page.
- **METAR and TAF in plain words**: with a button in the airport list of the tablet, below the report on the Live Flight tab and in *Nearest Airports*, and when the mouse rests on the weather of the mission form.
- **Plan Fuel Stop...** (in *More*) for a flight that is too long: airports on the way with both legs worked out, their time, fuel, runway, fuel price and weather. The one you choose makes two legs of the mission.
- **Aircraft file editor**: *Airline > New Aircraft File...* and *Edit Aircraft File...* show the values and the tables of a file. Rows are pasted from a spreadsheet, and the file is checked while you type.
- **Passengers rate the flight** with up to five stars in the debrief: for the arrival time, the landing, the turbulence and a diversion. The average of the newest 20 flights is the reputation of the airline: customers in *Find a Flight* pay up to 10 % more for a good one and up to 25 % less for a bad one.
- **How much to refuel**: when the flight before of the aircraft was recorded, the fuel plan says what is left in the tanks and how much to add, in the mission form, the briefing and on the tablet.
- **Loads in pounds**: *File > Settings > Loads in* shows and takes the weights of passengers, bags, cargo and the payload of an aircraft in pounds, on the screen, in the briefing, in the cockpit and for SimBrief. A passenger list can name its unit (*Weight (lb)*, *185 lb*).
- **Check before takeoff**: the live tab, the tablet and the cockpit say what is not as planned in X-Plane: too little fuel, over the takeoff or landing weight, another load, the wrong airport, another aircraft type, or an empty weight or MTOW that does not fit the weights the program plans with. *From X-Plane* in the aircraft window (tab Weight & Balance) fills them in.
- **Loading graph**: for an aircraft with arms and centre of gravity limits, the briefing and the mission form draw the limits as an area with the take-off, the landing and the zero fuel point in it. The aircraft window shows the limits while you enter them, so a typing mistake is easy to see.
- The mission form offers the terminals (FBO) of earlier missions at the same airport while you type, and shows which one counts when the field stays empty.
- **Dark look** for flying at night: *View > Look > Dark*, from the next start of the program. The printed briefing stays black on white.
- **Suggest...** for the alternate shows the fuel each airport needs and its wind, and puts those with bad weather last.
- **On Time** on the live tab and the tablet: late or early against the plan while you fly, and how long the aircraft then has before its next flight.
- **Save Track...** in the replay of a flight writes the flown track for Google Earth (KML) or for map programs (GPX).
- **Go To** (`Ctrl+K`): type a few letters of a mission, a town, an aircraft, a pilot or a command of the menus, and Enter opens it.
- **Trip sheet for the passengers**: **More > Trip Sheet for the Passengers (PDF)...** on the Briefing tab saves a clean page with the local times, the terminals, the aircraft, the crew and the service on board, for all flights of the trip.
- **Weather minimums** in *Airline > Airline Profile and Crew*: set the lowest ceiling, the least visibility and the strongest wind your airline flies in, and a mission planned in worse weather gets an alert.
- **Local times and daylight**: the briefing, the mission form and the tablet show the local time at both ends, sunrise and sunset, and whether it is night. A landing or takeoff in the dark on a runway without lights is an alert. The logbook counts night hours and night landings, also in the CSV export, and a flight with passengers that lands at night says when its captain has not landed at night in the last 90 days. The time zone of an airport comes from its country; you can enter another one.
- **Airport notices (NOTAM)**: paste them, enter them, or get them with a SimBrief plan. A closed runway is left out of the planning of the flights at that time, a closed airport is an alert, and the briefing and the tablet list what is in effect.
- **Nav log in the cockpit**: the in-sim window shows the next point, whether you are early or late there, and the fuel against the plan and at landing.
- **The arrival in flight**: when to start the descent and how fast, and the landing with the weight of now and X-Plane's report of the arrival: VREF, VAPP, the distance needed against the runway, the wind, and the runway the wind favours when the planned one has a tailwind. On the live tab, the tablet and in the cockpit.
- **Airline colour**: chosen next to the logo, for the headings of the briefing and the bar at the top of the window.
- **Calendar**: *File > Export Calendar...* writes the planned flights to an .ics file for a phone or a calendar program.
- **Next step**: the Operations Board says what the selected mission needs next, from the airports to the debrief, with a button that does it.
- **The TAF counts**: the program reads the forecast for the time you leave and land, shows it in the briefing, the mission form and on the tablet, and plans with it: low clouds, thunderstorms, a wind that does not suit the runway, and whether you need an alternate.
- **Short turnaround alert**: a mission that leaves too soon after the aircraft's flight before it gets a warning. When that flight landed late, its real arrival counts. The least time on the ground is set under *Airline...*.
- **Change history** of each mission (*Briefing > More*): what was changed, when and by whom, for example which edit withdrew a release.
- **Nav log in flight**: the Live tab and the tablet show the time and the fuel at each point of the route as flown, and what to expect at the next ones, against the plan. The debrief lists them.
- **Repeat a flight or a whole trip** on chosen days of the week until a date (*More > Repeat...*). *Undo* takes everything back in one step, and so it does with a new trip and with later legs that were moved.
- **Technical log** on the Maintenance tab: report a defect (also in the post-flight window), defer it to a date with a highest flight level or a restriction, and close it with the work done. An aircraft with an open defect is on the ground until then; the briefing and the tablet list what is deferred.
- **Time of the forecast** on the live map: the other forecast files X-Plane has downloaded, before and after now. The planning of a later flight uses the one for the middle of that flight.
- **Radio frequencies and landing aids** on the briefing and the tablet page: ATIS, ground, tower and approach of the airports, and the ILS of the planned runway with its frequency, identifier and course. They come from X-Plane together with the stands.
- **Find a Route** in the second step of the mission form: the shortest way along the airways with a departure and an arrival for your runways, from X-Plane's own navigation data. You can also type or paste a route. No other program is needed.
- **Week view**: drag a draft or a scheduled mission to another time or another aircraft, and see the week by pilot instead of by aircraft.
- **Map of your flights**: *Flight Statistics → Map of These Flights* draws all flown routes and airports, wider for the ones you fly most.
- **Airport charts**: the briefing (*More*) and the tablet page link to the charts of the departure, the arrival and the alternate on a chart website. You choose it in *File → Settings*.
- **Nearest airports**: the live view and the tablet page list where the aircraft could land from here, with course, distance, time, runway, weather and the fuel that would be left. All airports of the world with an ICAO code and a paved runway count.
- **Suggest an alternate**: a button in the mission form lists the airports around the destination with a runway that is long enough.
- **Find a Flight**: *Mission → Find a Flight...* offers a dozen flights with made-up customers that suit your aircraft and start where they are. Take one, and it opens as a new mission.
- **Send Route to X-Plane** (Mission Briefing, *More*) writes the route as a flight plan for the FMC and the GPS units of X-Plane.
- **Money**: switch it on in *Airline → Airline Profile and Crew*, and every flight shows its income, its costs and its result, before and after the flight. The statistics show the result of each month and each aircraft. An alert says when it pays to take fuel for the next flight along, because it costs less at the departure.
- **Drop a file on the window**: a Little Navmap flight plan starts a mission, an aircraft file is added.
- **New versions**: *Help → Check for a New Version...* asks GitHub, and can do so at every start when you tick it. *Help → User Guide* opens this documentation.
- **Linux**: the cockpit plugin is installed and updated from *File → Settings*, as on Windows, and X-Plane is found in the usual Steam folders.
- **Real fuel burn**: after three recorded flights, the aircraft's form says how much more or less it burned than planned, with a button that corrects all its fuel plans from then on. An alert says so when a plan is 5 points or more off. Flights already flown keep their plan.
- **Diversions**: a flight that lands at its alternate completes by itself there, and one that ends at any other airport of the directory, or back at the departure, is recorded there with *END HERE* in the cockpit plugin or *Landed at* in the post-flight dialog. The logbook, the position of the aircraft in the schedule, the next leg and the debrief use the airport where it really landed. Until now such a flight could not be completed in X-Plane, and was always recorded at the planned arrival.

### Corrected

- **Colours in the cockpit window**: X-Plane could leave out every filled shape, so the bar between the stages of the flight, the colour of the weather alerts and the background of the window and its buttons were missing.
- **Too little fuel**: without a route the fuel was for the straight line between the airports, and with one it left out the way of the departure and the approach, which a Little Navmap plan does not contain. The trip now has 10 % more distance until a route is attached, and always 10 minutes for the departure and the approach. The briefing says how much that is, and warns (*FUEL WITHOUT A ROUTE*). Flight times and the ETA are longer by the same minutes.
- **A bounce** was counted as a second landing, and a stop on the way to the stand after landing as the time on block.
- **Flight recording over a lost link**: when X-Plane's link was lost, or the program was closed, over the landing, the takeoff and the track were deleted or the landing was never recorded. It now counts as the landing of the same flight. When it was not seen, its time is an estimate from the distance and the ground speed, and the logbook remarks say so. Starting again at the departure is still a new flight.
- **Undo of an automatic completion**: the mission completed itself again a second later. It now completes by itself once for each landing.
- **Ending another mission in the cockpit** deleted the recording of the mission being flown.
- **Turbulence between the wind levels**: the briefing looked for turbulence only at the 13 levels of the wind forecast and missed it at FL210, FL270 or FL410. It now reads all levels of X-Plane's turbulence file, every 1,000 ft.
- **Weather Watch**: a briefed storm more than 60 minutes ahead was called cleared, and a storm that grew slowly was never announced again.
- **Weather section of the mission form**: after a change of the route, the hazards and the cruise level were still judged with the forecast of the route before. It now asks for the weather to be fetched again.
- **Cockpit plugin**: *APPLY LOAD* left out the crew, so X-Plane's aircraft was lighter than the briefing. The crew is now loaded in the front seats, as the briefing's BOW less X-Plane's empty weight. Spoken times were wrong when X-Plane's clock differs from the PC's, and acknowledged alerts came back after a reconnect.
- **Plan in Little Navmap and SimBrief** sent the airports twice when the route names their runways (`LFPB/25 ... LSGG/22`).
- **A mission that is refused**, for example for a code already in use, no longer leaves its new airports in the directory.
- **Best cruise level** of the mission form is looked for within 6,000 ft of the planned one: a jet could be sent down to 4,000 ft to avoid a little turbulence in the descent.
- **Point of safe return** was up to half the climb and descent distance away with too little fuel for either.
- **Plan in Little Navmap with Little Navmap open**: an open Little Navmap received the plan but first asked whether to save the one it showed, sometimes behind other windows, so nothing seemed to happen. The plan now replaces the open one without asking.
- **Weather with X-Plane at its menu**: when X-Plane did not answer (closed, or no flight loaded), fetching the weather went to the latest weather online. *Fetch X-Plane Weather* now reads X-Plane's own weather files for the mission's departure time first. A departure later today, for which X-Plane has no file yet, takes its newest one.
- **Weather of the simulator's time**: with X-Plane's clock set back, fetching the weather used the latest weather online unless you had connected to X-Plane first or started the mission. It now looks for X-Plane by itself, waits until its clock and weather setting are known, and says so when it had to use the internet.
- **Airports without weather reports**: when X-Plane has the reports of the time but none for the mission's airports, the status bar names them, with the nearest one that has a report, instead of asking you to wait and fetch again.
- **Parking stands of new airports**: adding an airport filled in its runways but left its stands empty until you pressed *Import XP Parking*. They now come from X-Plane's scenery by themselves, in the background, for every way of adding an airport and for airports already in the directory without any.
- In the printed briefing, a table row at the end of a page could be torn apart, with the name of the waypoint on the next page.
- When both pilots are on duty for too long on the same flights, that is one alert instead of two.
- The mission summary showed an empty `[ROUTE: ]` for a flight plan without a route text.
- Weather Watch estimates the landing fuel from the planned burn of the climb, the cruise and the descent, no longer from the cruise burn all the way: it warned too early in the descent and too late in the climb.
- The ETA on the live tab and the tablet is on the clock of the cockpit. It was on the clock of the PC, which is another time when you fly at another time of the day.
- **Briefing as PDF**: exporting no longer waits for the printers of Windows, says so when the file cannot be written, and prints only the pages that were chosen in the print window.
- A mission made from a Little Navmap plan departs now, as every new mission. It was set to tomorrow, for which there is no weather.
- **Weather Watch**: a visibility of "6+" miles in the briefing was not understood.
- An airport can no longer be saved without a position, and new weather no longer changes the level chosen in the wind chart.
- **A route for other airports**: when the departure or the arrival was changed after a route was attached, the fuel, the times and the map still followed the old route, without a word. It is now left out, and the alert *ROUTE IS FOR OTHER AIRPORTS* says so in the form and on the briefing.
- **The departure time in the mission form**: changing it did not check the forecast and the other flights of the aircraft again until something else changed.
- **Replay in X-Plane**: watching the flight again in X-Plane's replay was taken for flying. It could count another landing, or start a new recording and lose the one of the real flight. A replay is now left out by the program and by the cockpit plugin, and the live tab says *[REPLAY]*.
- **Weather alerts nobody could see in the cockpit**: when the mission was not started from the cockpit plugin, an alert opened the plugin's window with a chime, but on a page that does not show alerts. Every page shows them now, with *ACKNOWLEDGE*. An alert that is held back below 1,000 ft can no longer be acknowledged unseen.
- **Empty mission list in the cockpit**: the plugin received every mission ever made, and with more than about 120 of them it showed none at all. It now gets the 60 that can still be flown, the nearest departure first, with their departure times.
- **Fuel for a longer flight time**: a flight time entered by hand, longer than the calculated one, did not add any fuel. The extra minutes now count at the cruise fuel flow. A shorter time still takes nothing off.
- **Local flights** (departure and arrival the same) had no fuel and no weight and balance. They now follow the entered flight time, and the alert asks for it when it is missing.
- **Live arrival time in the climb** was far too late, as if the whole flight went on at the climb speed.
- **Two storms close together** in the Weather Watch: the farther one took over the alert of the nearer one, with a new message at every check.
- **Runway choice**: a grass or gravel runway is only chosen when there is no paved one, or when you choose it.
- **Cruise levels above FL410** are 4,000 ft apart for one direction (FL430 and FL470 west, FL450 and FL490 east).
- **Mission to track**: with several missions of the same status, the live tab chose the one entered last. It now takes the next to depart.
- **A time-out** of the airport search or of the runway download left the window waiting for ever.
- **Alternate** the same as the destination counted as an alternate: *IMC AT ARR WITHOUT ALTERNATE* was missing.
- **Logbook**: several flights on one day were sorted by mission code. They are now sorted by their off-block time.

### Changed

- **Fuel in the second step** of the mission form, below the route that it depends on, with a new field for *Extra Fuel*.
- **Mission form order**: identification first (airports, ETD, aircraft), then passengers, payload, crew and notes; on the second step weather, *Routing & Planning* (runways, stands, surfaces, flaps, the proposed route and the planning buttons) and fuel.
- **A new mission departs now**: its departure time starts at the current date and time (UTC) instead of tomorrow, so the weather fetched is today's.
- **The briefing does not change the mission**: fetching the weather and *Attach Little Navmap Route* left the Mission Briefing tab; they are in the mission form (*Edit*).
- **Airport lookup**: *Airport Type* starts on *All Types* instead of *Large Airport*, so small fields, heliports and seaplane bases show without changing the filter.

## 0.2.0-beta.3 (2026-12-20)

### Corrected

- **X-Plane crash or freeze on MOVE TO** (cockpit plugin `v0.6.2`): the plugin's *MOVE TO STAND* and *MOVE TO `<ICAO>`* buttons could crash or freeze X-Plane while loading another airport (most often with FlyWithLua installed), or put the aircraft into another one parked at the stand. The buttons are gone and the plugin no longer moves the aircraft: when you are not at the briefed stand, it says **Restart at stand**, and you start the flight there from X-Plane's Flight Configuration, which clears the stand. Update the plugin from *File > Settings*.
- **Release packages** copy only the plugin itself and its `version.txt`; test files left in the build folder can no longer end up in the zip or the setup file.

### Changed

- **Any arrival stand completes the mission**: the planned arrival stand can be taken by X-Plane's parked or AI aircraft, or ATC may send you elsewhere, and a plugin cannot keep it free. After landing, stopping at any stand of the arrival airport (engines off, parking brake set) now completes the mission, in the program and in the cockpit plugin. The logbook remarks name the stand used, such as *LSGG stand 69 (briefed 48A)*. The stand lists on the mission form start with *Any available stand*.
- **Documentation**: the plugin's version is bumped by hand only when the plugin changes, so a new release of the program does not ask you to reinstall an unchanged plugin. Corrected where `version.txt` is installed.
- **For developers**: CMake presets and a Visual Studio Code setup (build, test and debug tasks with gdb).

## 0.2.0-beta.2 (2026-12-19)

### Changed

- **Unified aircraft performance defaults**: one resolution rule for every aircraft figure (tail value, then aircraft JSON file, then category estimate or `MZFW - BOW`). Added optional `aircraft` (`category`, `maxPassengers`, `maxRangeNm`, `minRunwayFt`, `cruiseKtas`, `fuelType`) and `weights.maxPayloadLbs` fields to the aircraft JSON schema. The aircraft dialog shows the matched file, displays *From file* hints for `0` fields, highlights overrides in bold, and replaces the old buttons with a single **Reset to Aircraft File** action.
- **Removed Little Navmap `.lnmperf` import**: aircraft fuel and performance now come from the aircraft JSON file or category estimates (`jet` at 6.7 lb/gal or `avgas` at 6.0 lb/gal).
- **X-Plane 12 cockpit plugin (`v0.6.1`)**: replaced deprecated `sim/cockpit2/controls/parking_brake_ratio` with `sim/cockpit2/controls/wheel_brake_ratio`, removed the legacy X-Plane 11 `sim/flightmodel/misc/cgz_ref_to_default` fallback, and added proper plugin version bumping so *File > Settings* prompts to update from `v0.6.0`.

### Corrected

- **Crashes, hangs, and safety**: fixed a narrow-rect infinite loop in `RouteProfilePainter`, an audio buffer use-after-free in `CockpitChime` (now using immutable PCM buffers, completion callbacks, and `stopAll()` on disable/stop/replay), and `TcpClient` `SIGPIPE` / send error handling.
- **Weather Watch**: fixed destination ETA to use full-route elapsed time, fixed descent icing altitude band ordering (`std::min`/`std::max`), prevented re-evaluation storms when paused/parked/non-real-weather, and fixed `WeatherWatchRunner` race conditions with a rerun flag and generation token.
- **Flight tracking**: fixed `atWrongAirportBeforeStart` to require `onGround`, cleared `m_flightTrack` when switching tracked mission, validated `ParkingSpot` coordinates before `evaluateMissionEnd()`, and added implied-speed / airborne-to-on-ground teleport guards.
- **Plugin protocol & locale parsing**: plugin now respects `voice` and `acknowledged` alert fields, uses locale-independent `std::from_chars` instead of `std::atof`, and separates `abort_mission` from `complete_mission` to avoid duplicate completion chimes/speech.
- **Documentation**: updated README, release notes, and wiki pages; added *Cockpit Plugin and Weather Watch* wiki guide; removed obsolete Weather Watch draft and moved Custom Weather RFC to `docs/rfcs/`.

## 0.2.0-beta.1 (2026-12-18)

### Added

- **Weather charts** on the Mission Briefing tab: the route on a map, significant weather (storms, turbulence, icing), wind and temperature at any level, and the route from the side. They are apart from the briefing and can be printed or exported as a PDF of their own. They replace *Weather Along the Route* and need the forecast files of X-Plane.
- **Flaps and anti-ice for each mission**: the mission form has the flap settings of the aircraft file for takeoff and landing, and a switch for anti-ice. They count in the takeoff and landing data, the highest takeoff weight, the climb with one engine, and the fuel, and are part of the signed release. Until now every mission was worked out with the standard flaps and without anti-ice.
- **Alerts for icing**: rain, snow or fog at the departure at 10 C or colder while anti-ice is off, and anti-ice without figures in the aircraft file.
- **Weather Watch and X-Plane 12 cockpit plugin (`v0.6.0`)**: watches X-Plane weather and forecasts ahead of the flight and warns of storms, icing, turbulence and destination deterioration. The plugin connects directly to Apron Dispatch for mission selection, payload/fuel/CG loading, pre-flight gate checks (departure airport, parking stand, UTC time window and real weather) with quick move/setup actions, an in-flight mission timeline, and cockpit chimes with selectable voice alerts and a volume slider. Install or update it from *File > Settings*.
- **Airport parking stands**: imported from X-Plane `apt.dat` or edited on the airport form, selectable for departure and arrival on the mission form, shown on briefings, the live map and the iPad view, and enforced in the X-Plane plugin and automatic mission completion.
- **Automatic end-of-mission detection**: completes a followed flight automatically after landing when stopped at the destination (and briefed arrival stand) with engines shut down and the parking brake set.

### Changed

- **Cleaner flight tracks**: prevents spurious straight lines on the live map and the iPad view before reaching the departure airport or when repositioning across airports in X-Plane.

### Corrected

- The turbulence on the Live Flight tab and the web view came from a value of X-Plane that stays close to zero in severe turbulence. Now it is measured from the load factor of the aircraft, with the forecast turbulence (EDR) next to it from FL100 to FL450.
- With the simulator's date a day ahead of the real one, the forecast and the airport reports of last year were looked for, so turbulence and every other forecast layer stayed empty. Now it is the day before, as in X-Plane.

## 0.1.0-beta.4 (2026-12-16)

### Corrected

- Opening the program twice could lose work: each copy wrote its whole data file over the other's. The second copy is now read-only and says so.
- The times, fuel and track of a flight that is being followed were lost when the program closed or crashed before the post-flight record. They are kept in a file now and come back at the next start. Closing the program during a flight asks first.
- Bad weather at the alternate gave no alert. Now there is one for LIFR at the alternate, and one when the arrival and the alternate are both IFR.
- The check for an inspection that falls due looked at each flight alone. The planned flights of the aircraft before it count now, so several short flights cannot go past an inspection unnoticed.
- The printed briefing compared the fuel used, which includes taxi, with the trip fuel only. It compares with taxi and trip now, as the text briefing did.

## 0.1.0-beta.3 (2026-12-16)

### Corrected

- Fog reported as `M1/4SM` (less than a quarter mile) without a ceiling was shown as VFR. It is LIFR now, and a report without a visibility is no longer called VFR.
- A calm wind in X-Plane's reports was shown as "N/A" instead of "CALM".
- The ISA temperature above 36,000 ft was too low, so the deviation shown there was wrong: by 6 degrees at FL390.
- Turbulence below the cruise level was reported for the whole route. Now the climb and the descent through it are listed on their own.
- On 31 December and 1 January the forecast of the wrong year could be looked for when X-Plane's weather follows its own clock.
- A damaged forecast file could crash the program.
- *Mark Selected Item Done Now* could fail or crash when data changed while the question was open.
- Choosing another airport in the mission form kept the runway of the one before. It goes back to *Auto*.
- The landing currency counted landings for first officers that the logbook gives to the captain. It is checked for the captain only.
- Extra fuel of an aircraft profile was in the total of the briefing but not in its list.
- The question before deleting a mission said that it cannot be undone.

### Changed

- The Windows build uses the UCRT64 toolchain of MSYS2 instead of MINGW64, which is being phased out. The program works the same.

## 0.1.0-beta.2 (2026-12-16)

- **Crash reports**: when the program crashes it writes a report with the reason, the calls that led there and the last lines of the log. The next start offers to copy it for a bug report. Nothing is sent by itself.
- **Setup file**: installs the program with a Start menu entry and an uninstaller, without an administrator, and replaces an earlier version. The zip is still there for those who do not want to install anything.
- **A folder for aircraft files in Documents**: put a file in `Documents\Apron Dispatch\Aircraft Files` and it is used at once. Files that are added, changed or removed are noticed while the program runs, and a message about a mistake follows the file until it is corrected. Files in the earlier folder still work.

## 0.1.0-beta.1 (2026-12-16)

First public beta.

### What it can do

- **Weather**: METAR and TAF for departure, arrival and alternate (aviationweather.gov), flight categories, wind/visibility/ceiling on the briefing, weather alerts.
- **Runways**: OurAirports runway database (download or file, cached locally), runway editor per airport, planned runway per mission (manual, from the Little Navmap plan, best wind or longest), head- and crosswind components, crosswind and tailwind limits per aircraft.
- **Takeoff on real conditions**: METAR temperature and QNH (ISA fallback) on the planned runway, takeoff weight from weight and balance, explicit out-of-chart alert.
- **Weight and balance**: BOW, load stations, fuel arm, CG envelope; zero-fuel, ramp, takeoff and landing weight checks with CG; passenger body weights.
- **Post-flight**: actual block and flight times, fuel out/in, landings, actual crew; completes the mission.
- **Pilot logbook** tab with totals per pilot and CSV export.
- **Maintenance** tab: airframe hours and cycles from completed flights, inspections by hours, cycles or days, due-soon and overdue alerts.
- Command-line options `--data-file` and `--screenshots`.
- **Airline profile and crew**: name your airline, with its own code and callsign, and keep a list of your pilots with licence, base and notes. The name is in the window and on the briefing, the code starts the mission and release codes, the mission form offers the crew, and the briefing prints their licence numbers. A new data file starts with the *Sample Virtual Airline*.
- **Aircraft files**: performance tables (takeoff, climb, cruise, descent, holding) for any aircraft type, in a file that you add with *Airline > Add Aircraft File*. They give the fuel plan, the takeoff data on the briefing and its alerts. An example and a guide to make your own are included.
- **The release names its aircraft file** with revision and checksum, and the program warns when that file has changed after signing.
- **Takeoff and landing on the real runway**: with an aircraft file, wind, slope and a wet or snow-covered surface are counted. The briefing shows the highest takeoff weight and what limits it, the landing speeds and distance, the runway length to plan with, and the climb with one engine. The mission form has a surface for each runway, taken from the METAR unless you choose one.
- **Performance window**: an analysis of every runway at both airports, a comparison of cruise levels, range with the current load, the equal time point and the point of safe return, all for conditions you can change.
- **Live Flight & WX Map** tab: follows the flight in X-Plane (no plugin) on an OpenStreetMap map, with the planned route, flown track, telemetry, METARs along the route and the live weather radar 120 NM around the aircraft. Takeoff can set the mission In Flight, and the recorded times prefill the post-flight form.
- **Rain and cloud forecast along the whole route**, from the files X-Plane downloads for its real weather, drawn striped beyond the live radar.
- **Weather layers for the whole world** from the same files: rain, cloud cover (low, middle, high), cloud tops and bases, storm clouds (CB), turbulence from FL100 to FL450, visibility, and wind and temperature from the surface to FL530. Also shown, with a note, when the simulator is on preset weather.
- **Weather along the route**: *Fetch Weather* takes the wind at the cruise level from the same files and counts it in the flight time and the fuel. The briefing warns of storms and turbulence in the climb, the cruise and the descent, the performance window compares cruise levels with the wind of each, and a side view shows clouds, icing, storms, turbulence and wind by altitude, on the PC and the iPad.
- **Schedule and crew checks**: alerts for an aircraft or a pilot in two places at once, for an aircraft that is not where the mission starts, for expired licences and medicals, and for too few recent landings. A release asks again when the weather is old or missing.
- **Week view** of the fleet on the Operations Board, and *Add Next Leg* to go on from where a mission ends.
- **Airline logo** at the top of the briefing.
- **Undo and redo** for missions, aircraft and airports. A deleted mission comes back with its signature and its flown track.
- **Runway diagram** on the briefing: the runways of both airports with the planned direction and the wind. The printed release has the mission code and page numbers on every page, and a heading is never left alone at the bottom of a page.
- **Flight replay**: the track of a flight followed in X-Plane is saved with its post-flight record and can be played back from the logbook.
- **Passengers** from earlier missions are offered while you type a name, with their weight, baggage and notes. Lists can be imported from a CSV file.
- **SimBrief import**: *Mission > Import from SimBrief* starts a mission from the latest flight plan of a pilot: route, runways, level, time, aircraft and alternate. The fuel and weights of that plan are put in the notes, to compare them with the plan made here.
- **Airport weather from X-Plane**: while X-Plane is connected, *Fetch Weather*, the live map and the iPad view use its METARs for the simulator's time, including past days, or its own weather when real weather is off. The briefing names the source.
- **iPad view**: the app can serve its live map and weather as a web page for an iPad, tablet or phone on the same Wi-Fi, opened with a QR code. It also has the flight plan with the takeoff and landing data, and a notes pad to type or write on. It cannot change anything on the PC, is protected by an access code, and is off until you start it.
- **Automatic runways**: airports without runways get them from OurAirports in the background, at startup for the existing directory and whenever an airport is added. Runways already present are never overwritten; *Airports > Download Runways for Every Airport* refreshes everything on demand.
- **Free software** under the GNU General Public License, version 3.
- **Program icon** in the style of the window: a jet and its route around a globe, for the window, the taskbar and the iPad's Home Screen.
- **Log file** for problem reports: *Help > Open Log Folder*. It stays on your PC.
