# Getting started

## Install

1. Download `ApronDispatch-<version>-win64.zip` from the repository's **Releases** page.
2. Unzip it to any folder, for example `C:\Games\ApronDispatch`.
3. Run `ApronDispatch.exe`.

Nothing is installed system-wide. To remove the app, delete the folder (and the data folder below if you want your data gone too).

To build it yourself, see [Building](Building.md).

## First launch

The first start creates a data file with sample data: eight airports, four aircraft (one of them, `F-HVLD`, with weight and balance limits and three sample inspections) and three missions. Edit or delete them freely.

Your data lives in one JSON file:

```
%APPDATA%\ApronDispatch\apron-dispatch-data.json
```

See [Data and backups](Data-and-Backups.md) for backups and recovery.

## Set yourself up

1. **File → Settings...**: who you are as dispatcher.

   | Field | Used for |
   |---|---|
   | Dispatcher name | Required before a mission can be **Briefed** or **Released**; printed in the sign-off block. |
   | Dispatcher licence | Printed in the sign-off block (optional). |
   | Station ID | Shown in the window header and on the briefing (for example `LFPB-OPS-01`). |
   | X-Plane host, port, folder | Only needed when X-Plane runs on another PC or in an unusual folder. |

2. **Airline → Airline Profile and Crew...**: the name and code of your airline, your pilots and the default captain. See [Airline and crew](Airline-and-Crew.md).

## The main window

![The Airline menu](../images/menu-airline.png)

Everything the app can do is in the menus. The toolbar only has the two ways to start a mission, and each tab has the few buttons you need there.

| Menu | Contents |
|---|---|
| File | Back up and restore your data, open the data folder, settings. |
| Edit | Undo and redo, with the name of the change: "Undo Delete VA-2612-003". The last 50 changes since the program was started. |
| Mission | New mission, open a Little Navmap flight plan, print the briefing or export it as PDF. |
| Airports | Look up an airport online, add one by hand, download the runways or load them from a file. |
| Airline | Airline profile and crew, add an aircraft, import a Little Navmap performance file. |
| Live Flight | Connect to X-Plane, reload its weather, record the post-flight, iPad view, X-Plane settings. |
| View | Go to a tab, text size (remembered). |
| Help | Open the folder with the log file, for problem reports. About. |

- **Missions**: right-click one for its commands, or use the buttons and **More**.
- **Maintenance** shows in its tab title how many inspections are due.
- **Status bar**: last action, storage state (turns red when the data file is read-only), counts and the UTC clock.

| Keys | Command |
|---|---|
| `Ctrl+N` | New mission |
| `Ctrl+O` | Open a Little Navmap flight plan |
| `Ctrl+L` | Look up an airport online |
| `Ctrl+P` | Print the briefing |
| `Ctrl+Z`, `Ctrl+Y` | Undo and redo the last changes to missions, aircraft and airports |
| `Ctrl+1` to `Ctrl+8` | Go to a tab |

## Command line

```
ApronDispatch.exe [--data-file <path>] [--screenshots <dir>] [--help] [--version]
```

- `--data-file` uses another data file, for example a test copy or a file on a shared drive.
- `--screenshots` renders every tab to PNG in `<dir>` and exits (used for the documentation and the release smoke test).

## A first mission in five minutes

1. Runways are downloaded automatically at the first start (about 4 MB). **Airports → Download Runways for Every Airport...** refreshes them any time.
2. **Fleet Registry**: open `F-HVLD`, check the weights on the *Weight & Balance* page.
3. **New Mission**: pick departure, arrival and aircraft, add passengers with their weights, set the ETD. Or **Open Flight Plan** to start from a Little Navmap flight plan.
4. **Mission Briefing → Fetch Weather** (from X-Plane while it is connected). Read the alerts on the state line and the sheet.
5. **Status → Briefed**, then **Released**. Print or export the PDF.
6. After the flight: **More → Post-Flight...** on the briefing tab to record actual times and fuel. The mission becomes **Completed** and appears in the logbook.
