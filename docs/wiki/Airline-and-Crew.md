# Airline and crew

Apron Dispatch is the program; the airline is yours. Name it, and keep your pilots in one list, under **Airline → Airline Profile and Crew...**

![Airline profile and crew](../images/dialog-airline.png)

## Airline

| Field | Used for |
|---|---|
| Name | The window title and header, and the top of every briefing. |
| Code | One to four letters or digits. Starts the codes of new missions (`VA-2612-001`) and of dispatch releases, and is shown in the header (`VA-OPS`). |
| Logo | A PNG or JPEG picture, printed above the name on every briefing. It is kept in the data file, so a backup has it too. |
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

### Duty limits

Under the crew list: the longest duty, the least rest between two duties and the flight time in 28 days. A mission that breaks one of them gets a warning, with the hours of the pilot. Recorded flights count as they were flown, by the pilots who flew them; drafts and cancelled missions do not count. Set a limit to 0 to switch it off.

The limits (13, 10 and 100 hours) are usual ones for charter flights, not the exact rules of a country.

## Where it is saved

In the data file, together with everything else, so it is part of every [backup](Data-and-Backups.md). A data file from an older version keeps its airline name and default captain.

The dispatcher who signs the releases is set separately, in **File → Settings...** (see [Getting started](Getting-Started.md#set-yourself-up)).
