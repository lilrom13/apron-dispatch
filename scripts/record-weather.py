"""
Records everything X-Plane 12 tells about the weather during a flight, to develop and tune the weather watch.

Start it before or during a flight (or double-click record-weather.cmd) and stop it with Ctrl+C. It only reads:
nothing is installed in X-Plane and nothing in the simulator is changed.

Each recording is a folder of its own in Documents\\ApronDispatch-recordings:

  info.json         when, which X-Plane folder, the columns that never got a value
  aircraft.csv      position, speeds, fuel, clock and simulator state, every second
  weather.csv       every sim/weather/aircraft and sim/weather/region dataref, every 10 seconds
  radar/*.csv.gz    X-Plane's live weather radar, 120 NM around the aircraft, one picture a minute
  real-weather/     X-Plane's forecast (GRIB) and METAR files, copied when they appear or change
  files.csv         when each of those files was first seen

Units are those of the datarefs (DataRefs.txt in X-Plane's Resources/plugins folder); radar heights are metres.

  python record-weather.py                       record
  python record-weather.py --summary <folder>    what a recording contains

Only the Python standard library is needed.
"""

import argparse
import csv
import gzip
import json
import math
import os
import re
import shutil
import socket
import struct
import sys
import time
from datetime import datetime, timedelta, timezone
from pathlib import Path

AIRCRAFT = {
    "lat_deg": "sim/flightmodel/position/latitude",
    "lon_deg": "sim/flightmodel/position/longitude",
    "alt_msl_m": "sim/flightmodel/position/elevation",
    "agl_m": "sim/flightmodel/position/y_agl",
    "groundspeed_mps": "sim/flightmodel/position/groundspeed",
    "tas_mps": "sim/flightmodel/position/true_airspeed",
    "ias_kts": "sim/flightmodel/position/indicated_airspeed",
    "heading_true_deg": "sim/flightmodel/position/true_psi",
    "track_true_deg": "sim/flightmodel/position/hpath",
    "pitch_deg": "sim/flightmodel/position/theta",
    "roll_deg": "sim/flightmodel/position/phi",
    "vertical_speed_fpm": "sim/flightmodel/position/vh_ind_fpm",
    "g_normal": "sim/flightmodel/forces/g_nrml",
    "fuel_kg": "sim/flightmodel/weight/m_fuel_total",
    "on_ground": "sim/flightmodel/failures/onground_any",
    "ice_frame": "sim/flightmodel/failures/frm_ice",
    "paused": "sim/time/paused",
    "sim_speed": "sim/time/sim_speed",
    "ground_speed_factor": "sim/time/ground_speed",
    "zulu_sec": "sim/time/zulu_time_sec",
    "day_of_year": "sim/time/local_date_days",
}

# Where DataRefs.txt cannot be read: the values the weather watch needs
FALLBACK_WEATHER = (
    [f"sim/weather/region/{n}" for n in ("weather_source", "rwx_time_source", "change_mode", "rain_percent",
                                         "visibility_reported_sm", "sealevel_pressure_pas", "sealevel_temperature_c")]
    + [f"sim/weather/aircraft/{n}" for n in ("precipitation_on_aircraft_ratio", "temperature_ambient_deg_c",
                                             "wind_now_speed_msc", "wind_now_direction_degt")]
    + [f"sim/weather/region/{n}[{i}]" for n in ("cloud_type", "cloud_coverage_percent", "cloud_base_msl_m",
                                                "cloud_tops_msl_m") for i in range(3)]
    + [f"sim/weather/region/{n}[{i}]" for n in ("wind_altitude_msl_m", "wind_speed_msc", "wind_direction_degt",
                                                "turbulence") for i in range(13)]
)

WEATHER_EVERY_SEC = 10
RADAR_EVERY_SEC = 60
FILES_EVERY_SEC = 15
SUBSCRIBE_EVERY_SEC = 15
LOST_AFTER_SEC = 10
STALE_AFTER_SEC = 5    # values come every second; an older one is not written down as the present one
RADAR_POINTS_PER_FRAME = 75  # as Apron Dispatch asks for
RADAR_BUCKETS_PER_DEG = 90   # finer than the 1 NM scan, so neighbouring points stay apart
FILE_WINDOW = timedelta(hours=7)  # forecasts and reports this close to the weather's time are kept
FREE_SPACE_MB = 500

FILE_TIME = re.compile(r"(\d{4})-(\d{1,2})-(\d{1,2})-(\d{1,2})\.(\d{2})")


def utc_now():
    return datetime.now(timezone.utc)


def find_xplane(configured):
    if configured:
        return Path(configured)
    listing = Path(os.environ.get("LOCALAPPDATA", "")) / "x-plane_install_12.txt"
    if listing.is_file():
        for line in listing.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.strip() and Path(line.strip()).is_dir():
                return Path(line.strip())
    return None


def weather_datarefs(xplane):
    """Every numeric dataref of X-Plane 12's weather, arrays as one entry per element."""
    path = xplane / "Resources/plugins/DataRefs.txt" if xplane else None
    if not path or not path.is_file():
        return list(FALLBACK_WEATHER)
    out = []
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        parts = line.split("\t")
        if len(parts) < 2 or not re.match(r"sim/weather/(aircraft|region)/", parts[0]):
            continue
        kind = re.fullmatch(r"(?:int|float|double)(?:\[(\d+)\])?", parts[1].strip())
        if not kind:
            continue
        size = int(kind.group(1) or 0)
        out += [f"{parts[0]}[{i}]" for i in range(size)] if size else [parts[0]]
    return out or list(FALLBACK_WEATHER)


def rref_request(frequency, index, path):
    return struct.pack("<5sii400s", b"RREF\0", frequency, index, path.encode("ascii"))


def radar_request(points):
    return struct.pack("<5s10s", b"RADR\0", str(points).encode("ascii"))


def parse_rref(data):
    for pos in range(5, len(data) - 7, 8):
        yield struct.unpack_from("<if", data, pos)


def parse_radar(data):
    """X-Plane 12: longitude, latitude, cloud base and top in metres, cloud and rain from 0 to 1."""
    if (len(data) - 5) % 24:
        return
    for pos in range(5, len(data), 24):
        lon, lat, base, top, cloud, rain = struct.unpack_from("<6f", data, pos)
        values = (lon, lat, base, top, cloud, rain)
        if all(map(math.isfinite, values)) and abs(lat) <= 90 and abs(lon) <= 180 and (abs(lat) > 1e-4 or abs(lon) > 1e-4):
            yield values


def text(value):
    return "" if value is None else f"{value:.7g}"


class Recording:
    def __init__(self, root, xplane, weather_columns):
        started = utc_now()
        self.folder = root / started.strftime("%Y-%m-%d_%H%M%SZ")
        (self.folder / "radar").mkdir(parents=True)
        (self.folder / "real-weather").mkdir()
        self.weather_columns = weather_columns
        self.info = {
            "format": 1,
            "startedUtc": started.isoformat(timespec="seconds"),
            "xplaneFolder": str(xplane) if xplane else None,
            "aircraftColumns": AIRCRAFT,
            "weatherEverySec": WEATHER_EVERY_SEC,
            "radarEverySec": RADAR_EVERY_SEC,
        }
        self.files = {name: open(self.folder / f"{name}.csv", "w", newline="", encoding="utf-8")
                      for name in ("aircraft", "weather", "files")}
        self.csv = {name: csv.writer(f) for name, f in self.files.items()}
        self.row("aircraft", ["utc", *AIRCRAFT])
        self.row("weather", ["utc", *weather_columns])
        self.row("files", ["seen_utc", "saved_as", "original", "valid_utc", "written_utc", "bytes"])
        self.copied = {}
        self.counts = {"aircraft": 0, "weather": 0, "radar": 0, "files": 0}
        self.save_info()

    def row(self, name, values):
        self.csv[name].writerow(values)
        self.files[name].flush()  # nothing is lost when the window is closed

    def save_info(self, **more):
        self.info.update(more)
        (self.folder / "info.json").write_text(json.dumps(self.info, indent=2), encoding="utf-8")

    def radar(self, cells):
        if not cells:
            return
        now = utc_now()
        with gzip.open(self.folder / "radar" / f"{now:%Y%m%d-%H%M%SZ}.csv.gz", "wt", newline="", encoding="utf-8") as f:
            out = csv.writer(f)
            out.writerow(["lat_deg", "lon_deg", "base_m", "top_m", "cloud_ratio", "precip_ratio", "age_sec"])
            clock = time.monotonic()
            for (lon, lat, base, top, cloud, rain), seen in cells:
                out.writerow([f"{lat:.4f}", f"{lon:.4f}", f"{base:.0f}", f"{top:.0f}", f"{cloud:.3f}", f"{rain:.3f}",
                              f"{clock - seen:.0f}"])
        self.counts["radar"] += 1

    def copy_weather_files(self, source, moments):
        """Copies forecasts and reports near one of the moments. A file X-Plane replaces later is kept twice."""
        if not source or not source.is_dir():
            return
        for path in sorted(source.iterdir()):
            found = FILE_TIME.search(path.name)
            if not found:
                continue
            try:
                valid = datetime(*map(int, found.groups()), tzinfo=timezone.utc)
                stat = path.stat()
            except (ValueError, OSError):
                continue
            if not any(abs(valid - m) <= FILE_WINDOW for m in moments):
                continue
            versions = self.copied.setdefault(path.name, [])
            stamp = (stat.st_mtime_ns, stat.st_size)
            if stamp in versions or time.time() - stat.st_mtime < 5 or not stat.st_size:
                continue  # known, or X-Plane is still writing it
            if shutil.disk_usage(self.folder).free < FREE_SPACE_MB * 1024 * 1024:
                print("  The disk is almost full: forecast files are no longer copied.")
                return
            name = path.name if not versions else f"{path.stem}.v{len(versions) + 1}{path.suffix}"
            target = self.folder / "real-weather" / name
            try:
                shutil.copy2(path, target)
            except OSError as error:
                print(f"  {path.name} could not be copied yet: {error}")
                target.unlink(missing_ok=True)
                continue
            versions.append(stamp)
            written = datetime.fromtimestamp(stat.st_mtime, timezone.utc)
            self.row("files", [utc_now().isoformat(timespec="seconds"), name, path.name, valid.isoformat(),
                               written.isoformat(timespec="seconds"), stat.st_size])
            self.counts["files"] += 1

    def close(self, never_received):
        self.save_info(endedUtc=utc_now().isoformat(timespec="seconds"), counts=self.counts,
                       neverReceived=never_received)
        for f in self.files.values():
            f.close()


def weather_moments(values):
    """The times X-Plane's weather can be for: now, and the simulator's clock (it does not tell the year)."""
    now = utc_now()
    moments = [now]
    day, seconds = values.get(AIRCRAFT["day_of_year"]), values.get(AIRCRAFT["zulu_sec"])
    if day is not None and seconds is not None:
        for year in (now.year, now.year - 1):
            # The day is the local one, the time is UTC: the day before and after cover both sides of midnight
            base = datetime(year, 1, 1, tzinfo=timezone.utc) + timedelta(days=int(day), seconds=float(seconds))
            moments += [base + timedelta(days=d) for d in (-1, 0, 1)]
    return moments


def record(args):
    xplane = find_xplane(args.xplane)
    print(f"X-Plane folder: {xplane or 'not found, forecast files are not copied (use --xplane)'}")
    weather = weather_datarefs(xplane)
    names = list(AIRCRAFT.values()) + weather
    index_of = {i + 1: name for i, name in enumerate(names)}
    root = Path(args.output) if args.output else Path.home() / "Documents" / "ApronDispatch-recordings"
    source = xplane / "Output/real weather" if xplane else None

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 * 1024 * 1024)
    sock.bind(("", 0))
    sock.settimeout(0.2)
    address = (socket.gethostbyname(args.host), args.port)

    def subscribe(on, only=None):
        for index, name in index_of.items():
            if only is None or name in only:
                sock.sendto(rref_request(1 if on else 0, index, name), address)
                if index % 50 == 0:
                    time.sleep(0.01)  # not all at once, or packets get lost
        sock.sendto(radar_request(RADAR_POINTS_PER_FRAME if on else 0), address)

    values, received, radar, recording = {}, {}, {}, None
    ever = set()
    last_packet = last_status = 0.0
    due = {"subscribe": 0.0, "aircraft": 0.0, "weather": 0.0, "radar": 0.0, "files": 0.0}
    live = False
    print("Waiting for X-Plane. Load a flight, then just fly. Ctrl+C stops the recording.")
    try:
        while True:
            try:
                data, sender = sock.recvfrom(65535)
                if sender[0] == address[0]:
                    if data[:4] == b"RREF":
                        last_packet = time.monotonic()
                        for index, value in parse_rref(data):
                            if index in index_of and math.isfinite(value):
                                name = index_of[index]
                                values[name], received[name] = value, last_packet
                                ever.add(name)
                    elif data[:4] == b"RADR":
                        seen = time.monotonic()
                        for cell in parse_radar(data):
                            key = (round(cell[1] * RADAR_BUCKETS_PER_DEG), round(cell[0] * RADAR_BUCKETS_PER_DEG))
                            radar[key] = (cell, seen)
            except (TimeoutError, ConnectionResetError):
                pass  # no data yet, or X-Plane is not running

            now = time.monotonic()
            for name in [n for n, at in received.items() if now - at > STALE_AFTER_SEC]:
                del values[name], received[name]
            if now >= due["subscribe"]:
                due["subscribe"] = now + (SUBSCRIBE_EVERY_SEC if live else 4)
                try:
                    # Once it runs, ask again only for what is missing; X-Plane keeps sending the rest
                    subscribe(True, None if not live else [n for n in names if n not in values])
                except OSError:
                    pass
            was_live, live = live, last_packet > 0 and now - last_packet < LOST_AFTER_SEC
            if was_live and not live:
                print("  X-Plane stopped sending. Waiting for it; the recording goes on when it is back.")
                values.clear()
                received.clear()
                radar.clear()
                due["subscribe"] = now
            if not live or AIRCRAFT["lat_deg"] not in values:
                continue

            if recording is None:
                recording = Recording(root, xplane, weather)
                print(f"Recording to {recording.folder}")
                due["weather"] = now + 3  # until every value has arrived once
                due["radar"] = now + RADAR_EVERY_SEC
            utc = utc_now().isoformat(timespec="milliseconds")
            if now >= due["aircraft"]:
                due["aircraft"] = now + 1
                recording.row("aircraft", [utc, *(text(values.get(n)) for n in AIRCRAFT.values())])
                recording.counts["aircraft"] += 1
            if now >= due["weather"]:
                due["weather"] = now + WEATHER_EVERY_SEC
                recording.row("weather", [utc, *(text(values.get(n)) for n in weather)])
                recording.counts["weather"] += 1
            if now >= due["radar"]:
                due["radar"] = now + RADAR_EVERY_SEC
                recording.radar(list(radar.values()))
                radar.clear()
            if now >= due["files"]:
                due["files"] = now + FILES_EVERY_SEC
                recording.copy_weather_files(source, weather_moments(values))
            if now - last_status >= 30 and recording.counts["weather"] and "sim/weather/region/weather_source" in values:
                last_status = now
                kind = {0: "preset", 1: "real weather", 2: "control pad", 3: "plugin"}.get(
                    int(values["sim/weather/region/weather_source"]), "unknown")
                count = recording.counts
                print(f"  {datetime.now():%H:%M:%S}  weather: {kind}, {count['weather']} samples, "
                      f"{count['radar']} radar pictures, {count['files']} forecast and METAR files")
                if kind != "real weather":
                    print("    X-Plane's real weather is off: there is no forecast to compare with.")
    except KeyboardInterrupt:
        print("\nStopping.")
    finally:
        try:
            subscribe(False)
        except OSError:
            pass
        sock.close()
        if recording:
            recording.radar(list(radar.values()))
            recording.copy_weather_files(source, weather_moments(values))
            recording.close([n for n in names if n not in ever])
            summary(recording.folder)
        else:
            print("Nothing was recorded: X-Plane did not send any data.")


def summary(folder):
    folder = Path(folder)
    with open(folder / "aircraft.csv", newline="", encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    with open(folder / "weather.csv", newline="", encoding="utf-8") as f:
        weather = list(csv.DictReader(f))
    with open(folder / "files.csv", newline="", encoding="utf-8") as f:
        files = list(csv.DictReader(f))
    print(f"\n{folder}")
    if rows:
        length = datetime.fromisoformat(rows[-1]["utc"]) - datetime.fromisoformat(rows[0]["utc"])
        print(f"  Flight data   {len(rows)} samples over {str(length).split('.')[0]}")
    if weather:
        filled = [c for c in weather[0] if c != "utc" and any(r[c] for r in weather)]
        changed = [c for c in filled if len({r[c] for r in weather if r[c]}) > 1]
        print(f"  Weather       {len(weather)} samples, {len(filled)} of {len(weather[0]) - 1} values received, "
              f"{len(changed)} of them changed")
    print(f"  Radar         {len(list((folder / 'radar').glob('*.gz')))} pictures")
    forecasts = sorted({r["valid_utc"][:16] for r in files if r["original"].startswith("GRIB")})
    replaced = sum(1 for r in files if r["saved_as"] != r["original"])
    print(f"  Forecasts     {len(forecasts)} times: {', '.join(forecasts) or 'none'}"
          + (f"; {replaced} files were replaced during the flight" if replaced else ""))
    print(f"  METAR files   {sum(1 for r in files if r['original'].lower().startswith('metar'))}")
    size = sum(p.stat().st_size for p in folder.rglob("*") if p.is_file())
    print(f"  Size          {size / 1024 / 1024:.0f} MB")


def main():
    parser = argparse.ArgumentParser(description="Records X-Plane's weather during a flight.")
    parser.add_argument("--xplane", help="X-Plane 12 folder (found automatically)")
    parser.add_argument("--output", help="folder for the recordings (Documents\\ApronDispatch-recordings)")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=49000)
    parser.add_argument("--summary", metavar="FOLDER", help="show what a recording contains")
    args = parser.parse_args()
    if args.summary:
        summary(args.summary)
    else:
        record(args)


if __name__ == "__main__":
    sys.exit(main())
