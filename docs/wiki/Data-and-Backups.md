# Data and backups

## Where the data is

Everything is in one JSON file:

```
%APPDATA%\ApronDispatch\apron-dispatch-data.json
```

**File → Open Data Folder** shows it. Start the app with `--data-file <path>` to use another file.

The file has a `schemaVersion`. Older files are migrated when loaded. A file written by a newer version of the app is opened **read-only**, so an old version can never damage it; the status bar turns red and saving is refused with a message.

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

The `aircraft-types` folder next to the data file holds the [aircraft files](Aircraft-Files.md) you added. They are **not** in the backups: keep your own copy.

## Runway cache

`ourairports-runways.csv` next to the data file is the last downloaded runway database. Deleting it is harmless; it is downloaded again when an airport needs runways.

## Map cache

The `osm-tiles` folder next to the data file holds the OpenStreetMap tiles already shown on the [live map](Live-Flight-Map.md). Deleting it is harmless; tiles are downloaded again when needed.

The port, access code and automatic start of the [iPad view](Live-Flight-Map.md#on-an-ipad-tablet-or-phone) are stored in the data file, so they are part of its backups.

## Settings outside the data file

The interface font size is stored in the Windows registry under `HKEY_CURRENT_USER\Software\ApronDispatch\ApronDispatch`.
