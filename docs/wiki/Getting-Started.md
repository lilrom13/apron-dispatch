# Getting started

## Install

Download Apron Dispatch from the repository's **Releases** page. For Windows 10 and 11 (64-bit) there are two files with the same program, for Linux there is [one](#linux).

**Setup file**, `ApronDispatch-<version>-setup.exe`

1. Run it and choose the language, **English** or **French**. It proposes the language of your Windows, and English when that is neither of the two. The program then starts in the language you choose here.
2. Go through the pages. No administrator is needed: it installs for you only, in `%LOCALAPPDATA%\Programs\Apron Dispatch` unless you choose another folder.
3. Start *Apron Dispatch* from the Start menu.

A later version is installed the same way, over the old one. Close the program first. To remove it, use **Settings → Apps** in Windows.

**Zip file**, `ApronDispatch-<version>-win64.zip`

1. Unzip it to any folder, for example `C:\Games\ApronDispatch`.
2. Run `ApronDispatch.exe`. To remove the program, delete the folder.

Both keep your data in the same place (see below), so you can change from one to the other. Updating or removing the program never deletes it.

**"Windows protected your PC"** appears because the program is not signed. Choose *More info*, then *Run anyway*. Download it from the Releases page only.

### Linux

`ApronDispatch-<version>-linux-x86_64.tar.gz`, for 64-bit PCs:

1. Unpack it to any folder and start the `.AppImage` in it. Qt is inside, there is nothing to install. If it does not start, allow it to run as a program in its file properties, or with `chmod +x`.
2. For the [cockpit plugin](Cockpit-Plugin-and-Weather-Watch.md), leave the folder `Resources` next to it and use **File → Settings... → Install X-Plane Plugin...**.

To build it yourself, see [Building](Building.md).

## First launch

The first start creates a data file with sample data: eight airports, four aircraft (one of them, `F-HVLD`, with weight and balance limits and three sample inspections) and three missions. Edit or delete them freely.

Your data lives in one JSON file:

```
%APPDATA%\ApronDispatch\apron-dispatch-data.json
```

On Linux it is `~/.local/share/ApronDispatch/apron-dispatch-data.json`.

See [Data and backups](Data-and-Backups.md) for backups and recovery.

## New versions

**Help → Check for a New Version...** asks GitHub which versions are published, and opens the download page when there is a newer one. Tick *Check every time the program starts* in its message to be told without asking; it is off until you do. Nothing about you or your data is sent, and nothing is downloaded or installed by itself.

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
| Edit | Undo and redo, with the name of the change: "Undo Delete VA-2612-003". The last 200 changes since the program was started; what was made in one go, such as a trip, is undone in one go. |
| Mission | New mission, open a Little Navmap flight plan, print the briefing or export it as PDF. |
| Airports | Look up an airport online, add one by hand, download the runways or load them from a file. |
| Airline | Airline profile and crew, add an aircraft, add an aircraft file. |
| Live Flight | Connect to X-Plane, reload its weather, record the post-flight, iPad view, X-Plane settings. |
| View | Go to a tab, text size (remembered), and **Look**: *Classic*, or *Dark* for flying at night. A new look comes with the next start of the program; the printed briefing stays black on white. **Language**: *English* or *Français*, see [below](#language). |
| Help | Open the folder with the [log and the crash reports](Data-and-Backups.md#log-and-crash-reports), for problem reports. About. |

- **Missions**: right-click one for its commands, or use the buttons and **More**.
- **Maintenance** shows in its tab title how many inspections are due.
- **Status bar**: last action, storage state (turns red when the data file is read-only), counts and the UTC clock.

| Keys | Command |
|---|---|
| `Ctrl+K` | **Go To**: type a few letters of a mission, a town, an aircraft, a pilot or a menu command, and press Enter. The arrow keys choose another line. **A new flight** can be typed there too: `LFPB LSGG 1400`, `LBG GVA tomorrow 0830`, `LFPB LFMN 24/12 F-HVLD`. Times are UTC. |
| `Ctrl+N` | New mission |
| `Ctrl+T` | New trip with several flights |
| `Ctrl+F` | Find a flight |
| `Ctrl+O` | Open a Little Navmap flight plan |
| `Ctrl+L` | Look up an airport online |
| `Ctrl+P` | Print the briefing |
| `Ctrl+Z`, `Ctrl+Y` | Undo and redo the last changes to missions, aircraft and airports |
| `Ctrl+1` to `Ctrl+8` | Go to a tab |

## Language

The program is in **English** and **French**. The setup file asks which one you want. The zip file and the Linux package take French on a French system and English on every other.

To change it later, use **View → Language** (*Affichage → Langue / Language*). It comes with the next start of the program.

The language counts for the windows, the briefing and its PDF, the debrief, the alerts and the iPad view. These stay as they are in both:

- your own texts (titles, notes, names, checklists) and the data file, so you can change the language at any time;
- METAR, TAF, the ICAO flight plan and the usual codes (ETD, MTOW, V1);
- the buttons and the voice of the [cockpit plugin](Cockpit-Plugin-and-Weather-Watch.md), which are English. Alerts and mission data arrive there in the language of the program, without accents.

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
4. **Go to Flight Planning**, then **Fetch X-Plane Weather**. It shows the runways for the wind, the hazards on the route and the best cruise level, next to a map of the flight.
5. Optional: **Plan in Little Navmap** or **Plan in SimBrief** for a real route, then bring it back into the form.
6. **Generate Mission**. Read the alerts on the state line and the sheet of the briefing.
7. **Status → Briefed**, then **Released**. Print or export the PDF.
8. After the flight: **More → Post-Flight...** on the briefing tab to record actual times and fuel, unless X-Plane was connected: then the mission completes by itself at the stand. The mission becomes **Completed** and appears in the logbook.
