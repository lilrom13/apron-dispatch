# Data and backups

## Where the data is

Everything is in one JSON file:

```
%APPDATA%\ApronDispatch\apron-dispatch-data.json
```

**File → Open Data Folder** shows it. Start the app with `--data-file <path>` to use another file.

The file has a `schemaVersion`. Older files are migrated when loaded. A file written by a newer version of the app is opened **read-only**, so an old version can never damage it; the status bar turns red and saving is refused with a message.

Only one copy of the program can write to a data file. If you open the program again while it is running, the second window is **read-only** and says so. The file `apron-dispatch-data.json.lock` marks a data file in use. It goes away when the program closes, and one left by a crash is ignored. Only when the data file is on a shared drive and the *other* computer crashed do you have to delete it yourself.

The flight being followed on the [live map](Live-Flight-Map.md) is kept in `live-flight.json` in the same folder until its post-flight record is made. It is not in the backups.

## Automatic backups

The `backups` folder next to the data file holds:

| File | When |
|---|---|
| `apron-dispatch-data-daily-YYYYMMDD.json` | A copy of the data file as it was when the app was first started that day. The newest 10 are kept. |
| `apron-dispatch-data-before-restore-<time>.json` | Before every restore. Never deleted automatically. |

## Corrupt file recovery

If the data file cannot be read, it is renamed to `apron-dispatch-data.corrupt-<time>.json` (never overwritten) and the app loads the newest daily backup instead, with a warning. If no backup can be read it shows sample data, and the damaged copy is still there for you to repair.

## Manual backup and restore

- **File → Back Up Data...** writes a copy wherever you want.
- **File → Restore Backup...** asks for confirmation, saves a *before-restore* copy, then loads the chosen file.

## Aircraft files

The [aircraft files](Aircraft-Files.md) you added are in `Documents\Apron Dispatch\Aircraft Files`, and in the `aircraft-types` folder next to the data file if you added them with an earlier version. They are **not** in the backups: keep your own copy.

## Log and crash reports

The `logs` folder next to the data file holds what you need for a problem report. **Help → Open Log Folder** opens it.

| File | What |
|---|---|
| `apron-dispatch.log` | What the program did, line by line, with every error it noticed. Above 1 MB a new one begins and the old one becomes `apron-dispatch.log.old`. |
| `crash-<date>-<time>.txt` | Written when the program crashes (Windows): the reason, the calls that led there, and the last lines of the log. The newest 10 are kept. |

After a crash the next start shows a message. **Copy Report** puts the report on the clipboard, to paste it into a bug report on GitHub; **Show Details** lets you read it first. Nothing is ever sent by itself.

The report leaves out the name of your Windows user folder. It can still hold names of missions, airports and files.

A program that hangs, or that Windows closes from outside, leaves no crash report. The log then shows what it did last.

## Runway cache

`ourairports-runways.csv` next to the data file is the last downloaded runway database. Deleting it is harmless; it is downloaded again when an airport needs runways.

## Map cache

The `osm-tiles` folder next to the data file holds the OpenStreetMap tiles already shown on the [live map](Live-Flight-Map.md) and the map of the mission form. Deleting it is harmless; tiles are downloaded again when needed.

The port, access code and automatic start of the [iPad view](Live-Flight-Map.md#on-an-ipad-tablet-or-phone) are stored in the data file, so they are part of its backups.

## Settings outside the data file

The interface font size is stored in the Windows registry under `HKEY_CURRENT_USER\Software\ApronDispatch\ApronDispatch`.
