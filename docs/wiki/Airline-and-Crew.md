# Airline and crew

Apron Dispatch is the program; the airline is yours. Name it, and keep your pilots in one list, under **Airline → Airline Profile and Crew...**

![Airline profile and crew](../images/dialog-airline.png)

## Airline

| Field | Used for |
|---|---|
| Name | The window title and header, and the top of every briefing. |
| Code | One to four letters or digits. Starts the codes of new missions (`VA-2612-001`) and of dispatch releases, and is shown in the header (`VA-OPS`). |
| Logo | A PNG or JPEG picture, printed above the name on every briefing. It is kept in the data file, so a backup has it too. |
| Colour | Of the section headings and the airline's name on the briefing, and of the bar at the top of the window. The text on it is black or white, whichever is easier to read. |
| Callsign | Radio callsign. Kept with the profile; nothing else uses it yet. |

A new data file starts with the sample airline *Sample Virtual Airline*, code `VA`. Changing the code does not rename missions you already have.

## Crew

Add a line for each pilot: name, position, licence number, the last valid day of licence and medical (`yyyy-MM-dd`, optional), home base, SimBrief ID and notes.

- The captain and first officer fields of a mission offer these names. You can still type any other name.
- A mission after one of the dates gets a danger alert, and a note in the last 30 days before it.
- The briefing prints the licence number next to the name when the pilot is in the list.
- **Default captain** is put on new missions, and signs as pilot in command when a mission has no captain.
- The SimBrief ID is offered by **Mission → Import from SimBrief...**, see [Missions](Missions-and-Lifecycle.md#starting-from-a-simbrief-plan).

Removing somebody from the list changes nothing in past missions or in the [logbook](Post-Flight-and-Logbook.md).

### Crew overview

**Airline → Crew Overview...** shows all pilots at a glance, to see who can take a flight:

![Crew Overview](../images/dialog-crew.png)

- **Attention**: what to look at before you give out a flight. Red: the papers have expired.
- **Is at**: the airport where the last flight ended. **Rested from** is the earliest departure after a full rest.
- The hours of the last 7 and 28 days, against your limit.
- **Landings** of the last 90 days in the logbook. With three of them the captain may carry passengers, **until** the day shown.

Pilots who have flown but are not in the crew list stand at the end.

### Duty limits

Under the crew list: the longest duty, the least rest between two duties and the flight time in 28 days. A mission that breaks one of them gets a warning, with the hours of the pilot. Recorded flights count as they were flown, by the pilots who flew them; drafts and cancelled missions do not count. Set a limit to 0 to switch it off.

The limits (13, 10 and 100 hours) are usual ones for charter flights, not the exact rules of a country.

### Limits of the airline

Set one to 0 to switch it off.

- **Time on the ground** is for the aircraft: a mission that leaves sooner after the aircraft's flight before it gets the alert *SHORT TURNAROUND*.
- **Lowest ceiling**, **Least visibility** and **Strongest wind** (with the gusts) are the weather your airline flies in, for example stricter ones for a new pilot. They are off at first. The departure, the arrival and the alternate are compared with them: with the METAR when it is recent, else with the [TAF for the time you are there](Weather.md#the-forecast-for-your-arrival). The minimums on the approach chart still count; the program does not know them.

## Money

Tick **Money** in the same window to have the income, the costs and the result of every flight counted. It is a game for your virtual airline: the figures it starts with are made up.

| What | Where you set it | Counts |
|---|---|---|
| Income | *Charter Price* in the aircraft's window, or a *Price* agreed in the mission form | The charter price for the planned hours, also when the flight takes longer. Owner and positioning flights bring in only an agreed price. |
| Fuel | The airline's price for a US gallon, or the *Fuel Price* of the departure airport | What the flight burns, taxi included |
| Aircraft | *Operating Cost* in the aircraft's window | The block hours: maintenance, insurance and lease |
| Crew | *Crew, a block hour* | The block hours, all pilots together |
| Fees | *Each landing* | Each landing |

- The **mission form** shows the expected result in step 2, under the fuel.
- The **[debrief](Post-Flight-and-Logbook.md#flight-debrief)** compares it with the time and the fuel of the real flight.
- The **[statistics](Post-Flight-and-Logbook.md#statistics)** show the result of each month and each aircraft.
- Prices are not kept with a flight: after a change, old flights count with the new ones too.

**Cheaper fuel at the departure**: when a gallon costs less there than at the destination, an alert says how much more you can take for the next flight within the tanks and the weight limits, and what it saves. About 4 % of this fuel an hour is burned by carrying it, and that is taken off. Enter it as *Extra Fuel*.

## Where it is saved

In the data file, together with everything else, so it is part of every [backup](Data-and-Backups.md). A data file from an older version keeps its airline name and default captain.

The dispatcher who signs the releases is set separately, in **File → Settings...** (see [Getting started](Getting-Started.md#set-yourself-up)).
