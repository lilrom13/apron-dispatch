# Full Codebase & Documentation Review — Apron Dispatch `v0.2.0-beta.1`

- **Date:** 2026-12-18
- **Target commit / tag:** `feb0ccb` (`v0.2.0-beta.1` on `release/0.2.0-beta.1` and `main`)
- **Scope:** Full audit of `src/domain/`, `src/app/`, `src/services/`, `src/ui/`, `src/printing/`, `src/web/`, `plugin/`, `tools/`, `tests/`, `scripts/`, `.github/`, `CMakeLists.txt`, `README.md`, `CHANGELOG.md`, `docs/wiki/`, `docs/release-notes/`, `docs/proto-specs/`, and `docs/images/`.
- **Live CI / Release status at review time:**
  - `Release` (`v0.2.0-beta.1`, run `50193522131`): **Passed & published** (`setup.exe`, `win64.zip`, `symbols.zip`).
  - `CI` (`main`, run `50193521529`): **Windows** and **Linux** jobs passed; **Linux ASan/UBSan (`Memory checks`) failed** on a heap-use-after-free in `tst_controller` (see [C1](#c1-asan-heap-use-after-free-breaking-main-ci)).

---

## Table of Contents

1. [Critical Bugs](#1-critical-bugs)
2. [High-Severity Bugs](#2-high-severity-bugs)
   - [2.1 Flight Tracking & Mission Lifecycle](#21-flight-tracking--mission-lifecycle)
   - [2.2 Weather Watch & Weather Calculations](#22-weather-watch--weather-calculations)
   - [2.3 X-Plane Cockpit Plugin, Network & Services](#23-x-plane-cockpit-plugin-network--services)
   - [2.4 User Interface](#24-user-interface)
3. [Medium-Severity Bugs](#3-medium-severity-bugs)
   - [3.1 Domain & Flight Tracking](#31-domain--flight-tracking)
   - [3.2 App Controller, Charts, Web & Printing](#32-app-controller-charts-web--printing)
   - [3.3 X-Plane Cockpit Plugin, Services & CLI Tools](#33-x-plane-cockpit-plugin-services--cli-tools)
   - [3.4 User Interface & Build/Packaging Scripts](#34-user-interface--buildpackaging-scripts)
4. [Low-Severity Bugs & Polish](#4-low-severity-bugs--polish)
5. [Architecture & Code Quality Assessment](#5-architecture--code-quality-assessment)
6. [Test Suite & CI Coverage Gaps](#6-test-suite--ci-coverage-gaps)
7. [Documentation Audit](#7-documentation-audit)
   - [7.1 Broken or Factually Wrong Documentation](#71-broken-or-factually-wrong-documentation)
   - [7.2 Missing Documentation for `v0.2.0` Features](#72-missing-documentation-for-v020-features)
   - [7.3 Outdated, Orphaned & Missing Screenshots](#73-outdated-orphaned--missing-screenshots)
   - [7.4 Repository & Documentation Hygiene](#74-repository--documentation-hygiene)
8. [Recommended Remediation Roadmap](#8-recommended-remediation-roadmap)

---

## 1. Critical Bugs

### C1. ASan heap-use-after-free breaking `main` CI
- [ ] **Files:** [tests/tst_controller.cpp](../tests/tst_controller.cpp#L781-L821)
- **Cause:** `const Airport* dep = m_ctl->findAirport(saved->departureAirportId);` (line 781) holds a raw pointer into `AirportTableModel`'s `QList<Airport>`. At line 810, `restart()` destroys `m_ctl` and frees that buffer. Line 821 then reads `dep->latitude + 0.25` instead of the already-copied `depLat` (line 783).
- **Failure scenario:** Deterministic AddressSanitizer `heap-use-after-free` abort in `ControllerTest::flightRecordingSurvivesARestart()` (currently failing the `Memory checks` CI job on `main`).
- **Fix:** Replace `dep->latitude + 0.25` at line 821 with `depLat + 0.25`.

### C2. Use-after-free & data race on FMOD audio buffer in `CockpitChime`
- [ ] **Files:** [plugin/src/Chime.h](../plugin/src/Chime.h#L20-L23), [plugin/src/Chime.cpp](../plugin/src/Chime.cpp#L48-L72), [plugin/src/PluginMain.cpp](../plugin/src/PluginMain.cpp#L1828)
- **Cause:** `CockpitChime::play()` resizes and mutates a single member buffer `m_playPcm`, then passes `m_playPcm.data()` to `XPLMPlayPCMOnBus(..., nullptr, nullptr)` without registering an `XPLMPCMComplete_f` callback or tracking the returned `FMOD_CHANNEL*`. Per `XPLMSound.h:158-181`, X-Plane/FMOD reads the caller-owned PCM buffer asynchronously on its audio mixer thread.
- **Failure scenarios:**
  1. Clicking *TEST CHIME* twice rapidly, or a caution chime (0.32 s) followed immediately by a warning chime (0.57 s, larger vector), reallocates/frees `m_playPcm` while FMOD is still reading it (heap UAF crash inside X-Plane). Even without reallocation, overwriting `m_playPcm` in-place is an unsynchronized data race.
  2. Unloading/reloading the plugin (`XPluginStop`) destroys `CockpitChime` without stopping active channels via `XPLMStopAudio()`.
- **Fix:** Remove `m_playPcm`, pass immutable `m_cautionPcm` / `m_warningPcm` directly and control gain via `XPLMSetAudioVolume(ch, vol)`, track active `FMOD_CHANNEL*` handles with an `XPLMPCMComplete_f` callback, and call `XPLMStopAudio()` on active channels in `~CockpitChime()` and `XPluginDisable()`.

### C3. `WeatherWatch` truncates `destEtaMin` at `lookaheadMin` (60 min), breaking landing-fuel warnings and airport lookahead
- [ ] **Files:** [src/domain/WeatherWatch.cpp](../src/domain/WeatherWatch.cpp#L792-L813), [src/domain/WeatherWatch.cpp](../src/domain/WeatherWatch.cpp#L1079-L1172)
- **Cause:** Line 812 breaks out of the route-sampling loop as soon as `elapsedMin > cfg.lookaheadMin && !isDest` (default `lookaheadMin = 60`), so `ahead` stops at ≤ 60 min on any flight with more than 1 hour remaining. Line 1079 then computes `destEtaMin = !ahead.isEmpty() ? ahead.last().minutesAhead : ...`, capping `destEtaMin` at ≤ 60 min for the entire flight.
- **Failure scenarios:**
  1. **Missed low-fuel warnings (`:1153-1154`):** `hoursRem = destEtaMin / 60.0` is ≤ 1.0 hr. On a 4-hour flight burning 2,000 lb/hr with 3,500 lb on board and 1,500 lb reserve, `estLandingFuel` computes `3500 - 2000 = 1500 lb` (no alert) instead of `-4500 lb`.
  2. **Premature airport alerts (`:1081`):** `withinAirportWindow = destEtaMin <= cfg.airportLookaheadMin` (60 min) is always `true`, firing destination/alternate ceiling/vis and crosswind alerts immediately after takeoff on multi-hour flights (making the `nearbyHazards` fallback on lines 1119 & 1145 unreachable).
  3. **Wrong ETA (`:1080`):** `destEtaUtc` on airport and fuel alerts is wrong by hours.
- **Fix:** Compute `destEtaMin` from total remaining route distance divided by groundspeed (independent of the 60-min `ahead` horizon).

### C4. Infinite loop (GUI thread hang) & out-of-bounds reads in `RouteProfilePainter`
- [ ] **Files:** [src/app/RouteProfilePainter.cpp](../src/app/RouteProfilePainter.cpp#L54), [src/app/RouteProfilePainter.cpp](../src/app/RouteProfilePainter.cpp#L86-L169), [src/app/RouteProfilePainter.cpp](../src/app/RouteProfilePainter.cpp#L229-L288)
- **Cause:**
  1. `paintRouteProfile()` does not check `f.plot.width() <= 0 || f.plot.height() <= 0`. When `area.width() <= 68` (e.g., collapsed splitter, narrow resize, or pre-layout paint), `while (f.plot.width() * step / f.totalNm < 70) step *= 2;` (line 169) stays true indefinitely, overflows signed 32-bit `int` (UB) to `0`, and hangs the GUI thread permanently.
  2. `RouteCrossSection::isValid()` only checks `points.size() >= 2 && !altitudesFt.isEmpty()`, while `paintClouds`, `paintStorms`, `paintRain`, `paintFreezingLevel`, `paintWinds`, and `describeRouteProfile` index the parallel weather vectors without checking sizes.
  3. `describeRouteProfile()` (`:267-269`) divides by `f.plot.width()`/`f.plot.height()` without checking `> 0` and does not clamp `i` to `[0, s.points.size() - 1]`.
- **Fix:** Return early when `f.plot.width() <= 1.0 || f.plot.height() <= 1.0`; cap `step` in `paintScales()`; bounds-check all `RouteCrossSection` vectors and clamp `i` in `describeRouteProfile()`.

---

## 2. High-Severity Bugs

### 2.1 Flight Tracking & Mission Lifecycle

- [ ] **H1. `atWrongAirportBeforeStart` omits `state.onGround`, permanently blocking mid-air tracking** — [src/app/DispatchController.cpp](../src/app/DispatchController.cpp#L1720-L1728)
  - Connecting Apron Dispatch (or restarting without `live-flight.json`) when already airborne > 5 NM from departure sets `atWrongAirportBeforeStart = true` for the entire flight, blocking track recording, milestones (despite `FlightTracking.cpp:442` explicitly handling mid-air start), `Released → InFlight`, and auto-completion.
  - **Fix:** Prefix the condition with `state.onGround &&`.
- [ ] **H2. `setTrackedMissionId()` does not clear `m_flightTrack`** — [src/app/DispatchController.cpp](../src/app/DispatchController.cpp#L1455-L1468)
  - Switching missions resets milestones and watch state but leaves old points in `m_flightTrack`, disabling `atWrongAirportBeforeStart` (`m_flightTrack.isEmpty()`) and appending Mission B's track onto Mission A's (or drawing a cross-country jump line after ≥ 20 min).
  - **Fix:** Clear `m_flightTrack` inside `setTrackedMissionId()`.
- [ ] **H3. Auto-end-of-mission permanently blocked if briefed arrival parking stand lacks coordinates (`(0, 0)`)** — [src/domain/FlightTracking.cpp](../src/domain/FlightTracking.cpp#L558-L566)
  - Unlike `arrivalAirport` (`:551-552`) and `DispatchController.cpp:2026`, `evaluateMissionEnd()` skips checking `ParkingSpot` for finite non-zero coordinates, so a manually added stand defaulting to `(0, 0)` makes `arrivalParkingOk` permanently `false`.
- [ ] **H4. Teleport/restart ≤ 25 NM is not filtered, allowing mid-flight sim reset to trigger fake touchdown & premature auto-completion** — [src/domain/FlightTracking.cpp](../src/domain/FlightTracking.cpp#L130-L136), [src/domain/FlightTracking.cpp](../src/domain/FlightTracking.cpp#L458-L462), [src/domain/FlightTracking.cpp](../src/domain/FlightTracking.cpp#L533-L569)
  - `isTrackTeleportJump()` always returns `false` when `movedNm <= 25.0`, even for a 1-second 10–20 NM reset (e.g., short hop or round-robin flight reset cold-and-dark to the ramp), logging a fake `landingUtc` and immediately auto-completing the mission.
- [ ] **H5. Plugin local auto-completion desync risks wiping unlogged flights** — [plugin/src/Protocol.cpp](../plugin/src/Protocol.cpp#L982), [plugin/src/Protocol.cpp](../plugin/src/Protocol.cpp#L1047-L1055), [plugin/src/PluginMain.cpp](../plugin/src/PluginMain.cpp#L624-L640), [plugin/src/PluginMain.cpp](../plugin/src/PluginMain.cpp#L1259-L1269), [src/app/DispatchController.cpp](../src/app/DispatchController.cpp#L104-L119)
  - The plugin sets `tl.completed = true` locally, chimes/speaks `"Mission completed"`, and tells the pilot *"Flight logged automatically in Apron Dispatch. Click END MISSION when ready"* before Apron Dispatch confirms completion. If UDP wasn't caught up, clicking **END MISSION** sends `end_mission`, which wipes `m_flightTrack` and `m_flightMilestones` without logging. When Apron Dispatch *does* auto-complete, `mission_completed` replays a duplicate chime and voice announcement.
  - **Fix:** Make Apron Dispatch the single source of truth for completion; distinguish `abort_mission` from `complete_mission`.

### 2.2 Weather Watch & Weather Calculations

- [ ] **H6. Stale-state race & alert duplication/resurrection in `WeatherWatchRunner` + `DispatchController`** — [src/app/WeatherWatchRunner.cpp](../src/app/WeatherWatchRunner.cpp#L136-L163), [src/app/DispatchController.cpp](../src/app/DispatchController.cpp#L1866-L1875), [src/app/DispatchController.cpp](../src/app/DispatchController.cpp#L1920-L1959)
  - `m_pendingJob` snapshots `m_watchState` *before* Job 1 completes, then runs after Job 1 updates `m_watchState`, overwriting newer state (re-emitting alerts, resurrecting cleared alerts, colliding `nextAlertSeq`). There is also no monotonic generation token to reject in-flight results after mission end/reset, empty `missionId` results bypass the guard, and `onWorkerFinished()` ignores `!m_running` after `stop()`.
  - **Fix:** Replace `std::optional<WeatherWatchJob> m_pendingJob` with `bool m_rerunPending` that triggers a fresh snapshot after `evaluationFinished`, add a `quint64 m_watchGeneration` token, and guard `if (!m_running) return;`.
- [ ] **H7. Tight 100% CPU & disk spin loop when X-Plane is paused, parked, or Real Weather is off** — [src/app/DispatchController.cpp](../src/app/DispatchController.cpp#L1825-L1833), [src/app/WeatherWatchRunner.cpp](../src/app/WeatherWatchRunner.cpp#L26-L54), [src/domain/WeatherWatch.cpp](../src/domain/WeatherWatch.cpp#L674-L695)
  - Early returns in `evaluateWeatherWatch()` (`simPaused`, `weatherSource != 1`, `OffOnGround`) exit before updating `st.lastCheckedUtc`. Once `lastCheckedUtc` is ≥ 300 s old, `simJumped` triggers at 5 Hz on every telemetry packet, deep-copying airports/radar and re-parsing GRIB/METAR files from disk continuously.
  - **Fix:** Update `lastCheckedUtc` (or a separate `lastEvaluatedUtc`) on early returns, and short-circuit `Worker::evaluate()` before reading disk files when paused/parked/non-real-weather.
- [ ] **H8. `WeatherWatch` icing alerts during descent can never confirm (`baseFt > topFt`)** — [src/domain/WeatherWatch.cpp](../src/domain/WeatherWatch.cpp#L483-L486), [src/domain/WeatherWatch.cpp](../src/domain/WeatherWatch.cpp#L1062-L1063), [src/domain/WeatherWatch.cpp](../src/domain/WeatherWatch.cpp#L1326-L1328)
  - Lines 1062–1063 assign `baseFt = ahead[a].altFt` and `topFt = ahead[b].altFt` without `min`/`max`. Descending through an icing layer > 2,000 ft thick produces `baseFt > topFt`, causing `altitudesOverlap()` to return `false` on the next check and deleting the `Candidate` before `confirmCount` reaches 2.
- [ ] **H9. `WeatherWatch` baseline drift prevents `movedSignificantly` countdowns & gradual `grew` re-alerts** — [src/domain/WeatherWatch.cpp](../src/domain/WeatherWatch.cpp#L1260-L1302), [src/domain/WeatherWatch.cpp](../src/domain/WeatherWatch.cpp#L1313-L1316)
  - `a.distanceNm`, `a.reachedUtc`, `a.fromNm`, and `a.toNm` are overwritten on every 60 s check even when no update was pushed, so steady 7.5 NM/min closure (< 15 NM) or 10 NM/min storm expansion (< 20 NM) never crosses the trigger threshold.
- [ ] **H10. Briefing turbulence blind to cruise levels between wind pressure levels (FL210, FL260–FL280, FL410–FL420)** — [src/domain/RouteWeather.cpp](../src/domain/RouteWeather.cpp#L49-L58), [src/domain/RouteWeather.cpp](../src/domain/RouteWeather.cpp#L190-L203), [src/domain/RouteWeather.cpp](../src/domain/RouteWeather.cpp#L250-L253)
  - `readTurbulence()` samples only at the 13 wind/temp pressure levels (gaps up to 6,500 ft), while `hazardsAlong()` matches only within `±2,000 ft`. Severe turbulence at FL410/420 or FL260–280 produces zero cruise hazards in mission briefings while `WeatherWatch` (sampling every 1,000 ft) later alerts it.
- [ ] **H11. `describeFieldValue()` crashes (div-by-zero / OOB) on invalid `ForecastGrid` & triggers UB on `NaN` cells** — [src/domain/WeatherLayers.cpp](../src/domain/WeatherLayers.cpp#L138-L178), [src/domain/WeatherForecast.cpp](../src/domain/WeatherForecast.cpp#L9-L33)
  - `ForecastGrid::column()` divides by `columns` without checking `isValid()`; `describeFieldValue()` omits sub-grid validity/dimension checks and passes `NaN` to `static_cast<int>(std::lround(NaN))` (UB) for `CloudCover`/`Temperature`/`Wind` while formatting `"EDR nan"`/`"nan SM"`/`"nan mm/h"` for other layers.

### 2.3 X-Plane Cockpit Plugin, Network & Services

- [ ] **H12. Protocol parity drift: `voice` and `acknowledged` ignored by plugin** — [src/services/PluginLinkServer.cpp](../src/services/PluginLinkServer.cpp#L176-L185), [src/services/PluginLinkServer.cpp](../src/services/PluginLinkServer.cpp#L301-L303), [plugin/src/Protocol.cpp](../plugin/src/Protocol.cpp#L284-L439), [plugin/src/Protocol.cpp](../plugin/src/Protocol.cpp#L681-L729)
  - `PluginLinkServer` sends `"voice"` and `"acknowledged"`, but `Protocol.cpp` parses neither. On every reconnect, replayed acknowledged alerts pop open the cockpit window as if new, and `voiceAllowed == false` is ignored.
- [ ] **H13. Locale-sensitive `std::atof()` in plugin JSON & INI parsing corrupts coordinates/weights** — [plugin/src/Protocol.cpp](../plugin/src/Protocol.cpp#L129), [plugin/src/Protocol.cpp](../plugin/src/Protocol.cpp#L408-L438), [plugin/src/PluginMain.cpp](../plugin/src/PluginMain.cpp#L226)
  - Under European `LC_NUMERIC` (`,`), `std::atof("48.96944")` truncates to `48.0` (up to ~60 NM coordinate error, corrupt weights/CG/volume). Replace with C++20 `std::from_chars`.
- [ ] **H14. POSIX `SIGPIPE` process crash & silent send failure in `TcpClient`** — [plugin/src/TcpClient.cpp](../plugin/src/TcpClient.cpp#L122-L137)
  - `send(..., 0)` raises `SIGPIPE` on Linux/macOS (terminating X-Plane) when the peer closes; `sent < 0` is ignored, leaving disconnected sockets stuck until the 30 s timeout. Use `MSG_NOSIGNAL` / `SO_NOSIGPIPE` and disconnect on non-`EWOULDBLOCK` errors.
- [ ] **H15. Cross-platform plugin build, packaging & installer breakage on Linux/macOS** — [plugin/CMakeLists.txt](../plugin/CMakeLists.txt#L65-L81), [CMakeLists.txt](../CMakeLists.txt#L318-L325), [src/services/PluginInstaller.cpp](../src/services/PluginInstaller.cpp#L15-L78), [src/ui/SettingsDialog.cpp](../src/ui/SettingsDialog.cpp#L109-L150)
  - `PluginInstaller.cpp` hardcodes `win_x64/ApronDispatch.xpl` on all platforms; `CMakeLists.txt` `install()` omits `Resources/plugins/ApronDispatch` (breaking `scripts/build.sh --package`); macOS `plugin/CMakeLists.txt` does not link `-framework OpenGL`; multi-config generators misplace `.xpl` relative to configure-time `version.txt`.
- [ ] **H16. DNS-rebinding (`Host` header) check bypass & malformed header handling in `LocalHttpServer`** — [src/services/LocalHttpServer.cpp](../src/services/LocalHttpServer.cpp#L67-L81)
  - Missing `Host` headers or malformed `Host: evil.com:badport` parse to an empty host, bypassing `!isLocalHostName(host)`. Header lines without `:` are not rejected with `400`; duplicate `Host` headers and comma-separated `Connection: keep-alive, close` are mishandled.
- [ ] **H17. Web UI `/api/field` infinite 1 Hz fetch loop & `RangeError` crash** — [src/web/app.js](../src/web/app.js#L234-L235), [src/web/app.js](../src/web/app.js#L1162-L1198), [src/app/WeatherWebServer.cpp](../src/app/WeatherWebServer.cpp#L370-L399)
  - Forecast ID skew between 10 s cached `/api/state` and live `/api/field` leaves `fieldReady() == false` (stuck on `"Loading..."` with 1 Hz re-fetches forever). Missing/mismatched `stormBaseFt`/`stormCoverPct` sub-grids trigger an unchecked `DataView` `RangeError`.
- [ ] **H18. Synchronous modal `QMessageBox` inside socket/network signal handlers** — [src/ui/MainWindow.cpp](../src/ui/MainWindow.cpp#L183-L206), [src/services/PluginLinkServer.cpp](../src/services/PluginLinkServer.cpp#L326-L344)
  - `protocolMismatch`, `weatherFailed`, and `storageError` open blocking modal dialogs directly inside socket/network callbacks instead of using `Qt::QueuedConnection`, risking `PluginLinkServer` re-entrancy and stacked dialogs on reconnect.
- [ ] **H19. Blocking synchronous DNS lookup on GUI thread & IPv4/IPv6 mismatch in `XPlaneClient`** — [src/services/XPlaneClient.cpp](../src/services/XPlaneClient.cpp#L415-L419)
  - `QHostInfo::fromName(m_host)` freezes the UI thread for seconds on unreachable hostnames and can pick an IPv6 address while binding an `AnyIPv4` socket. Switch to `QHostInfo::lookupHost()` and match address family.
- [ ] **H20 (Unverified). Possible double percent-encoding of SimBrief usernames** — [src/services/SimBriefImport.cpp](../src/services/SimBriefImport.cpp#L179-L182)
  - `QUrlQuery` preserves existing `%XX` sequences in tolerant mode; add a unit test for `"john doe"`, `"a+b"`, and `"émile"` before changing.
- [ ] **H21. Unprotected stack pointer dereference & race in Windows crash handler** — [src/services/CrashReport.cpp](../src/services/CrashReport.cpp#L104-L124), [src/services/CrashReport.cpp](../src/services/CrashReport.cpp#L165-L167)
  - `*reinterpret_cast<DWORD64*>(g_context.Rsp)` without bounds/SEH protection can double-fault before closing the report; `g_why` is written before acquiring `g_started`; MSVC C++ exception code `0xE06D7363` is not exempted.
- [ ] **H22. Integer overflow, division-by-zero, and bitmap bugs in `GribDecoder`** — [src/services/GribDecoder.cpp](../src/services/GribDecoder.cpp#L106-L159), [src/services/GribDecoder.cpp](../src/services/GribDecoder.cpp#L217-L231), [src/services/GribDecoder.cpp](../src/services/GribDecoder.cpp#L293-L303)
  - Signed `qint64(w) * h` overflow hazard and missing `image->comps != nullptr` check on JPEG 2000 headers; `std::pow(10.0, ...)` overflow/underflow to `inf`/`0.0`; all-zero bitmaps (`count == 0`) rejected instead of returning all-NaN grids; Section 6 bitmap indicator `255` fails to reset prior sub-message bitmap.
- [ ] **H23. Edge-triggered `readyRead` stall on > 16 KB bursts in `PluginLinkServer`** — [src/services/PluginLinkServer.cpp](../src/services/PluginLinkServer.cpp#L307-L329)
  - Single `read(kMaxLineBytes + 1)` leaves queued lines unread until the next 10 s heartbeat. Drain in a bounded `while (bytesAvailable() > 0)` loop.

### 2.4 User Interface

- [ ] **H24. `MissionDialog` never recalculates live summary/alerts when ETD changes** — [src/ui/MissionDialog.cpp](../src/ui/MissionDialog.cpp#L220-L224), [src/ui/MissionDialog.cpp](../src/ui/MissionDialog.cpp#L590-L642)
  - `m_etd` (`QDateTimeEdit`) is not connected to `updateLiveSummary()`, leaving schedule overlap, maintenance-due-at-ETD, and crew currency alerts stale when ETD is edited.
- [ ] **H25. `MissionDialog::onLoadXPlaneParkingForMission()` defects** — [src/ui/MissionDialog.cpp](../src/ui/MissionDialog.cpp#L801-L843)
  - Fails on unsaved pending airports (LNM/SimBrief drafts), silently overwrites custom typed stand names via stale `currentData()`, and scans X-Plane's ~100–350 MB global `apt.dat` **twice** synchronously on the GUI thread (pushing two undo entries).
- [ ] **H26. `AirportDialog` parking stands UI lacks validation, overwrites without confirmation, and clips off-screen** — [src/ui/AirportDialog.cpp](../src/ui/AirportDialog.cpp#L30-L284), [src/ui/AirportDialog.cpp](../src/ui/AirportDialog.cpp#L201-L233), [src/ui/AirportDialog.cpp](../src/ui/AirportDialog.cpp#L379-L429)
  - No validation on coordinates (`|lat| > 90`, `|lon| > 180`), headings, or duplicate stand names; `"Import from X-Plane..."` discards custom stands without confirmation; non-scrollable layout pushes OK/Cancel off-screen on 768p or 125–150% DPI scaling; unrecognized `airportType` blanks out on save.
- [ ] **H27. Same-airport missions drop arrival stand on desktop & web maps, and hover hit-testing ignores z-order** — [src/ui/FlightTrackerTab.cpp](../src/ui/FlightTrackerTab.cpp#L637-L651), [src/app/WeatherWebServer.cpp](../src/app/WeatherWebServer.cpp#L491-L494), [src/ui/FlightWeatherMapWidget.cpp](../src/ui/FlightWeatherMapWidget.cpp#L448-L466)
  - `arr->id != dep->id` skips highlighting `arrivalParking` on local/round-trip flights (`MapParkingMarker` also needs separate `isDeparture`/`isArrival` flags); desktop hover hit-test scans flat list order instead of prioritizing selected stands drawn on top.

---

## 3. Medium-Severity Bugs

### 3.1 Domain & Flight Tracking
- [ ] **`WeatherWatch::compareWithBriefing()` compares briefed storm top against storm cloud *base* instead of aircraft altitude** ([WeatherWatch.cpp:571](../src/domain/WeatherWatch.cpp#L571)), so `topsReached` never fires when a briefed storm grows up into cruise altitude.
- [ ] **`WeatherWatch` falsely marks briefed hazards beyond 60 min lookahead as `"cleared"`** ([WeatherWatch.cpp:1175-1187](../src/domain/WeatherWatch.cpp#L1175-L1187)) — loop doesn't skip `bh.fromNm > aheadMaxNm`.
- [ ] **`WeatherWatch::icingAtArrival()` ignores time interpolation (`f0 || f1`)** ([WeatherWatch.cpp:420-434](../src/domain/WeatherWatch.cpp#L420-L434)), letting expired `f0` clouds trigger icing hours later.
- [ ] **Touch-and-go / hold-short milestone issues** ([FlightTracking.cpp:443-471](../src/domain/FlightTracking.cpp#L443-L471)): lifting off after touchdown doesn't clear `landingUtc`; resuming taxi after a hold-short stop doesn't clear `onBlockUtc`.
- [ ] **`sanitizeFlightTrack()` hardcodes `10.0 NM`** ([FlightTracking.cpp:152](../src/domain/FlightTracking.cpp#L152)) instead of `kDepartureTrackRadiusNm` (`5.0 NM`).
- [ ] **`thinTrack()` only runs a single pass** ([FlightTracking.cpp:119-128](../src/domain/FlightTracking.cpp#L119-L128)), violating its `<= maxPoints` contract when `track.size() > maxPoints / 0.75`.
- [ ] **`MetricsBuilder::build()` dereferences `*ac` in `flightProfile()` before `if (!ac)`** ([MissionMetrics.cpp:217-222, 331-346](../src/domain/MissionMetrics.cpp#L217-L222)).
- [ ] **`decisionPoints()` PSR (`safeReturnNm`) returns non-zero range with zero fuel and ignores wind asymmetry in climb/descent** ([RunwayPerformance.cpp:568-570](../src/domain/RunwayPerformance.cpp#L568-L570)).
- [ ] **`TakeoffChart` / `computeLanding()` misclassify tables with headwind columns but no tailwind column** ([RunwayPerformance.cpp:202-207, 368-374](../src/domain/RunwayPerformance.cpp#L202-L207)), producing false WAT limit errors instead of noting tailwind as uncounted.
- [ ] **`computeRouteProgress()` reports `Arrived` ("ON BLOCK") before takeoff if parked > 10 NM downroute** ([FlightTracking.cpp:379-380](../src/domain/FlightTracking.cpp#L379-L380)).

### 3.2 App Controller, Charts, Web & Printing
- [ ] **Plugin `missionEndRequested` ignores mission ID mismatch and saves `live-flight.json` *before* clearing `m_watchState`** ([DispatchController.cpp:104-119](../src/app/DispatchController.cpp#L104-L119)), persisting stale alerts across restart; `missionStartRequested` skips clearing watch alerts when restarting the same mission ([DispatchController.cpp:75-103](../src/app/DispatchController.cpp#L75-L103)).
- [ ] **Auto-end-of-mission 5 Hz retry loop on validation error, read-only contradiction, and immediate re-trigger after Undo** ([DispatchController.cpp:1773-1818](../src/app/DispatchController.cpp#L1773-L1818)).
- [ ] **Read-only mode & undo/redo inconsistencies**: `reverse()` drops undo history on failed `commit()` ([DispatchController.cpp:1413-1423](../src/app/DispatchController.cpp#L1413-L1423)); `deleteAirport`/`deleteAircraft` return `{}` on failure; mutators overwrite `"NOT SAVED"` status messages; `importAircraftFile()`/`importRunwayDatabase()` write to disk in read-only mode; read-only second instances still start plugin link, weather watch, and web server ([main.cpp:164-169](../src/main.cpp#L164-L169)).
- [ ] **Non-atomic multi-entity saves & `saveMission()` lifecycle invariant bypass** ([DispatchController.cpp:554-641, 950-960](../src/app/DispatchController.cpp#L554-L641)): pending airports persist before mission validation; `saveMission()` allows jumping straight to `Completed`/`Briefed`/`Released` without guards.
- [ ] **`syncModels()` emits signals before updating table models and double-syncs plugin** ([DispatchController.cpp:235-244](../src/app/DispatchController.cpp#L235-L244)).
- [ ] **Web UI (`src/web/app.js` & `WeatherWebServer.cpp`)**: overlapping `poll()` requests with no in-flight guard (`app.js:1202-1259`); access code exposed in URLs/history (`?code=...`) and stale `m_code` after `importBackup()`; heavy per-second `planJson()` + SHA-1 hashing of hundreds of parking spots on GUI thread (`WeatherWebServer.cpp:473-540`); antimeridian track break & tail truncation (`app.js:456-462`, `WeatherWebServer.cpp:592-595`); overlapping stand labels (`app.js:471-512`); probe bubble bottom-edge clipping (`app.js:793`); Notes saved under `null` pre-poll and `drawInk()` reallocating canvas on every `pointermove` (`app.js:1016-1076`); `serveProfile` `?scale=nan` returning 0-byte 200 PNG (`WeatherWebServer.cpp:348`).
- [ ] **SIGWX & vertical profile chart defects** ([WeatherChartPainter.cpp:416-426, 774-794, 861-915, 1159-1244](../src/app/WeatherChartPainter.cpp#L416-L426)): interior contour holes double-filled instead of cut out via `OddEvenFill`, checkerboard saddle figure-8 loops, orphan map callout numbers when legend overflows, and live aircraft omitted when `cruiseFt == 0`.

### 3.3 X-Plane Cockpit Plugin, Services & CLI Tools
- [ ] **Multi-line connect replay burst can trigger false disconnect loop in `TcpClient`** ([TcpClient.cpp:189-202](../plugin/src/TcpClient.cpp#L189-L202), [PluginLinkServer.cpp:88-96, 297-303](../src/services/PluginLinkServer.cpp#L88-L96)) — 32 KB `m_rxBuf` cap evaluated before splitting `\n`; `encodeMissions()` length estimate ignores JSON escaping expansion.
- [ ] **`FD_SET` stack buffer overflow on POSIX when fd ≥ 1024 & unhandled `EINTR`** ([TcpClient.cpp:159-166, 190, 209](../plugin/src/TcpClient.cpp#L159-L166)). Use `poll()` on POSIX.
- [ ] **Hand-rolled plugin JSON parser defects** ([Protocol.cpp:19-70, 213-272](../plugin/src/Protocol.cpp#L19-L70)): unbounded recursion in `skipJsonValue()`; `jsonEscape()` drops non-ASCII UTF-8 bytes; malformed `\uXXXX` skips closing quote.
- [ ] **Hidden (`heldBelowAgl`) alerts break `<`/`>` pager and can be silently acknowledged unseen** ([PluginMain.cpp:642-655, 1250-1279, 1514-1523](../plugin/src/PluginMain.cpp#L642-L655)).
- [ ] **Wall-clock vs sim-clock mismatch for spoken alert ETAs** ([PluginMain.cpp:1589](../plugin/src/PluginMain.cpp#L1589), [Protocol.cpp:482-485, 748](../plugin/src/Protocol.cpp#L482-L485)).
- [ ] **`placeAtParkingSpotNow()` airborne 6 m drop & underground sea-level placement on `xplm_ProbeMissed`** ([PluginMain.cpp:420-467](../plugin/src/PluginMain.cpp#L420-L467)).
- [ ] **Stale payload/fuel feedback readback & station count mismatch (9 vs 16)** ([PluginMain.cpp:350-351, 536-586](../plugin/src/PluginMain.cpp#L536-L586)).
- [ ] **OpenGL color/line state not pushed/popped, VR-to-2D window position never restored & VR boxel coords overwrite desktop `settings.ini`, CRLF `\r` not stripped on Linux/macOS** ([PluginMain.cpp:219-287, 411-418, 1236-1244](../plugin/src/PluginMain.cpp#L219-L287)).
- [ ] **`XPlaneClient` `std::clamp(NaN)` UB on radar records `1..N-1`, negative `pendingDatagramSize()`, and `(lat, 0)` first-packet spike** ([XPlaneClient.cpp:286-289, 490-532](../src/services/XPlaneClient.cpp#L286-L289)).
- [ ] **`JsonDataStore` missing rollback on failed `commit()`, ignored recovery write errors, 1-second quarantine collision, `DataFileFormat` dropping route forecast when station METARs empty, and `TrackFile` accepting truncated JSON arrays as `(0, 0)`** ([JsonDataStore.cpp:75-81, 179-195, 221-373](../src/services/JsonDataStore.cpp#L179-L195), [DataFileFormat.cpp:369](../src/services/DataFileFormat.cpp#L369), [TrackFile.cpp:37-49](../src/services/TrackFile.cpp#L37-L49)).
- [ ] **Weather & airport service parsing/caching edge cases**: `XPlaneWeatherReader` pairing stale cached bytes with newer `reportsUtc` on open failure, `360 % 360 -> 0°` wind direction, `Q0` formatting; `XPlaneForecastReader` cache key ignoring `wind`/`turb`/`temp`/`cbtp` mtimes and unchecked multi-grid geometry; `XPlaneAirportParser` splitting >4 KB lines, missing leading whitespace/BOM/tabs, and ignoring `scenery_packs.ini` priority & `SCENERY_PACK_DISABLED` ([XPlaneWeatherReader.cpp:97-116, 506-513](../src/services/XPlaneWeatherReader.cpp#L506-L513), [XPlaneForecastReader.cpp:192-196, 258](../src/services/XPlaneForecastReader.cpp#L192-L196), [XPlaneAirportParser.cpp:73-81, 163-171](../src/services/XPlaneAirportParser.cpp#L73-L81)).
- [ ] **HTTP client robustness**: unbounded pagination loop on repeating `next_cursor` and stale-reply check in [AirportsApiClient.cpp:180-225](../src/services/AirportsApiClient.cpp#L180-L225); `WeatherApiClient::cancel()` not calling `reply->abort()` ([WeatherService.cpp:214](../src/services/WeatherService.cpp#L214)).
- [ ] **`tools/weather_watch_replay.cpp` bugs** ([tools/weather_watch_replay.cpp:7-15, 41-42, 124-134, 166-209](../tools/weather_watch_replay.cpp#L41-L209)): `--cruise` unconditionally overwritten by `--lnmpln`; `setTimeZone(utc)` reinterprets instead of `toUTC()` (and missing `#include <QTimeZone>`); future weather row `[0]` leaked before its timestamp; `simLocalSec`, `arrivalIcao`, and `airportReports` never populated.

### 3.4 User Interface & Build/Packaging Scripts
- [ ] **`FlightWeatherMapWidget`**: antimeridian graticule disappears (`:686-695`), top-left HUD overflows onto wind box (`:1299-1344`), `windNorth` validity/dimensions unchecked (`:781-805`) ([FlightWeatherMapWidget.cpp](../src/ui/FlightWeatherMapWidget.cpp#L686-L805)).
- [ ] **`PerformanceTablesDialog`**: `fillLandingTable()` picks pressure altitude across all flaps instead of selected flaps (`:667-671`), `fillLevelTable()` ignores aircraft fuel overrides and breaks when `mtowLbs == 0` (`:588-590`), changing altitude recalculates twice (`:305-313`) ([PerformanceTablesDialog.cpp](../src/ui/PerformanceTablesDialog.cpp#L584-L685)).
- [ ] **`FlightTrackerTab`**: deleting last mission leaves stale `trackedMissionId` (`:522-525`); external mission switch calls `fitToRoute()` before `setMissionRoute()` (`:596-636`) ([FlightTrackerTab.cpp](../src/ui/FlightTrackerTab.cpp#L522-L636)).
- [ ] **`WeatherChartsDialog`**: resets user's selected wind level whenever *any* mission emits `weatherUpdated` (`:266, 323-329`), ignores `drawChartPack()` return on print, and overrides user print margins (`:378, 400`) ([WeatherChartsDialog.cpp](../src/ui/WeatherChartsDialog.cpp#L266-L400)).
- [ ] **`MaintenanceTab`**: enables *Mark Selected Item Done Now* with no row selected ([MaintenanceTab.cpp:65-79, 169](../src/ui/MaintenanceTab.cpp#L65-L79)).
- [ ] **`MainWindowActions::showAircraftFileProblems()`**: unclosable behind modal dialogs if created earlier ([MainWindowActions.cpp:412-422](../src/ui/MainWindowActions.cpp#L412-L422)).
- [ ] **Build, packaging & helper script bugs**:
  - [scripts/build.ps1](../scripts/build.ps1#L67-L186): null-index throw on empty `CMakeCache.txt` (`:67`); `QT_QPA_PLATFORM=offscreen` leaks into caller's shell on test failure (no `try/finally`, `:77-81`); silently skips missing plugin during `-Package` (`:165-170`); smoke test checks `< 7` tabs instead of 8 (`:186`).
  - [scripts/publish-wiki.sh](../scripts/publish-wiki.sh#L12-L34): SSH `origin` URLs rewrite wiki links to broken `git@github.com:...` URLs; `git config` omits `--local`.
  - [scripts/record-weather.py](../scripts/record-weather.py#L96-L363): Windows-only `find_xplane()`, `mkdir()` without `exist_ok=True`, missing `socket.timeout` for Python < 3.10, `finally:` skips `recording.close()` if final flush raises `OSError`.
  - [.github/workflows/release.yml](../.github/workflows/release.yml#L37-L65): interpolates `${{ github.ref_name }}` directly into PowerShell `'...'` strings instead of via `env:`.

---

## 4. Low-Severity Bugs & Polish

- **Domain:** `stateOnTrack()` leaves heading at `0.0°` at track start ([FlightTracking.cpp:180-185](../src/domain/FlightTracking.cpp#L180-L185)); `TextBriefing` suppresses `RUNWAY` line when any other factor is in `notCounted`, prints `FL80` instead of `formatLevel()`, prints `WT: 0 KG` when 84 kg default is used ([TextBriefing.cpp:178, 212, 336-385](../src/domain/TextBriefing.cpp#L336-L385)); `effectiveWeightSpec()` overwrites table CG fields with empty `ac.wb` ([WeightBalance.cpp:15-21](../src/domain/WeightBalance.cpp#L15-L21)); `surfaceFromMetar()` classifies `IC` as wet instead of frozen ([RunwayPlanning.cpp:100-101](../src/domain/RunwayPlanning.cpp#L100-L101)); `PostFlight::minutesBetween()` returns `0` for `-59..-1` s ([PostFlight.cpp:17-18](../src/domain/PostFlight.cpp#L17-L18)); `PerformanceTables::minWeightLbs()` returns `INT_MAX` on empty tables ([PerformanceTables.cpp:111-120](../src/domain/PerformanceTables.cpp#L111-L120)); `dispatchFingerprint()` omits parking stands and `nextLegOf()` doesn't carry `arrivalParking → departureParking` ([AviationCalc.cpp:277-303](../src/domain/AviationCalc.cpp#L277-L303), [Scheduling.cpp:145-160](../src/domain/Scheduling.cpp#L145-L160)); `simWeatherTimeUtc()` misses `NaN` and UTC+13/+14 zones ([FlightTracking.cpp:80-85](../src/domain/FlightTracking.cpp#L80-L85)); dead `computeRouteProgress()` call in [WeatherWatch.cpp:705](../src/domain/WeatherWatch.cpp#L705).
- **App / Print / Web:** `importBackup()` doesn't clear `m_deletedMissions`, track/milestones/watch state, or update `m_watchRunner`'s X-Plane folder ([DispatchController.cpp:1366-1373](../src/app/DispatchController.cpp#L1366-L1373)); `m_startedMissionId` not persisted in `live-flight.json` across restarts ([DispatchController.cpp:1533-1557](../src/app/DispatchController.cpp#L1533-L1557)); undoing mission creation can orphan `tracks/<id>.json` ([DispatchController.cpp:1380](../src/app/DispatchController.cpp#L1380)); `BriefingDocument` overrides print margins, formats negative stand headings without `0..359` normalization, and skips route weather when station METARs are empty ([BriefingDocument.cpp:261, 435-462, 986](../src/printing/BriefingDocument.cpp#L261)); `RunwayDiagram` doesn't guard `radius <= 0` or elide long wind strings; `PassengerTableModel::setData()` omits `manifestChanged()` on Role/Document/Notes; `app.js:582` `degrees()` returns negative for negative angles.
- **Plugin / Services:** `XPluginStop` leaks the Plugins menu slot via missing `XPLMRemoveMenuItem` ([PluginMain.cpp:1818-1821](../plugin/src/PluginMain.cpp#L1818-L1821)); `CockpitVoice` and `TcpClient` lack deleted copy/move constructors (Rule of Five); `CockpitVoice::wideToAscii` strips non-ASCII from voice token IDs and `shutdown()` calls `Speak` synchronously; `XPluginDisable()` leaves floating window visible with stale state; `aircraft_config` never clears `startedMissionId`/`completedMissionId` when server sends `false`; `simUtcEpochFromDatarefs()` selects `refYear - 1` when `referenceEpochSec <= 0`; hardcoded X-Plane version `"12"` instead of `XPLMGetVersions()`; `PluginLinkServer::writeLine()` has no outbound buffer cap; `CrashReport::takeCrashReport()` seek can split a UTF-8 char/line; `SimBriefClient::fetch()` sends requests on empty pilot ID without cancelling prior requests.
- **UI / Build:** Fixed pixel CSS (`font-size: 10px/11px/14px`) overrides *View → Text Size*; `AirportLookupDialog` continent filter ignored when Country is *All Countries*; *Airports* menu omits *Import X-Plane Parking Stands*; unrecognized combo values reset on save in `MissionDialog`/`AircraftDialog`; invalid CG envelope rows silently dropped; `WebViewDialog` only saves port on Start; `ReplayDialog` lacks Close button when `< 2` points and divides by `<= 0` if shrunk below 74 px; `RecordTable::selectedId()` uses `currentIndex()` instead of selected rows; `BriefingTab::triggerExportPdf()` omits `m_refresh->flush()`; `FlightWeatherMapWidget::drawFieldWindBarbs()` ignores `m_showWindBarbs`; `build.sh` lacks `--version-suffix` and guards `$2` poorly; `test-setup.ps1` doesn't assert plugin install or leftover empty dirs; `bug_report.yml` lacks OS and plugin version fields.

---

## 5. Architecture & Code Quality Assessment

### Strengths
- **Clean 4-layer CMake enforcement:** `apron_domain` (QtCore only) → `apron_services` (QtNetwork + OpenJPEG, zero UI) → `apron_app` → `apron_printing` / `apron_ui`, plus strictly zero-Qt `ApronDispatchPlugin`.
- **Strong security & safety habits:** Zero `innerHTML`/`eval` sinks in `src/web/app.js` paired with strict CSP (`default-src 'none'; script-src 'self'`), cursor-built `QTextDocument` printing (zero HTML injection), atomic `QSaveFile` + `QLockFile` + rolling backups + corrupt-file quarantine, single-definition `Writer`/`Reader` visitor in `DataFileFormat.cpp`, and X-Plane main-thread-only XPLM usage via non-blocking 5 Hz `TcpClient`.
- **Aviation domain rigor:** Conservative no-extrapolation performance charts, explicit `notCounted` advisories, SHA-1 dispatch sign-off fingerprinting with automatic withdrawal, and real Windows crash reporting tested end-to-end (`tst_crash`).

### Priority Architectural Improvements
1. **Decompose the three oversized hubs:**
   - **[DispatchController.cpp](../src/app/DispatchController.cpp) (~2,100 lines):** Split into `LiveFlightTracker` (track, milestones, `live-flight.json`, auto-completion), `WeatherWatchCoordinator` (runner, generation tokens, plugin sync), `ExternalImportService` (LNM/SimBrief/runways/parking/aircraft-file watcher), and a lean `DispatchController` for domain commands, undo/redo, and metrics.
   - **[PluginMain.cpp](../plugin/src/PluginMain.cpp) (~1,847 lines):** Split into `DatarefBridge` (sim read/write/teleport/load), `PluginSettings` (INI I/O), `UiRenderer` / views, and thin XPLM entry points.
   - **[WeatherWatch.cpp](../src/domain/WeatherWatch.cpp) (~1,369 lines; ~730-line `evaluateWeatherWatch`):** Split into route-ETA projection, advection, per-hazard detectors, briefing comparator, and alert lifecycle state machine.
2. **Eliminate protocol & domain duplication:**
   - Share a single zero-Qt protocol schema/codec between `PluginLinkServer` and `plugin/src/Protocol` with round-trip contract tests (including `voice`, `acknowledged`, non-ASCII, and European `LC_NUMERIC` locales).
   - Unify duplicated domain helpers: spherical route projection (`FlightTracking` vs `WeatherWatch`), ISA atmosphere constants (`Geo` vs `WeatherLayers` vs `RunwayPerformance`), flight-level formatting (3 implementations), `2.20462` conversion constants, and `geo::hasValidCoordinates(lat, lon)`.
   - Unify vertical profile rendering (`RouteProfilePainter` vs `WeatherChartPainter`) and consider a shared structured `BriefingReport` view-model across `BriefingDocument`, `TextBriefing`, and `KneeboardData`.
3. **Move heavy I/O off the GUI thread & improve cache/transaction discipline:**
   - Run X-Plane `apt.dat` parking scans asynchronously (or build an ICAO→offset index cached by mtime) and switch `XPlaneClient` DNS lookup to `QHostInfo::lookupHost()`.
   - Cache `planJson` + `planVersion` in `WeatherWebServer` on `dataChanged` instead of re-serializing and SHA-1 hashing hundreds of parking stands on every 1 s `/api/state` poll; move web auth from `?code=` query strings to an `HttpOnly; SameSite=Strict` session cookie.
   - Replace blanket `beginResetModel()`/`endResetModel()` resets in `syncModels()` with targeted per-entity updates; make `JsonDataStore` mutators and multi-entity saves transactional so failed/read-only writes never corrupt in-memory state or undo history.
   - Split `Models.h` (443 lines) by subdomain and inject `nowUtc` into `buildPlainTextBriefing()` for deterministic testing.
   - Make `AirportDialog` scrollable (`QScrollArea` or tabs) so parking stands don't clip on 768p / scaled displays.

---

## 6. Test Suite & CI Coverage Gaps

### Missing Coverage (especially `v0.2.0` features)
- [ ] **`PluginInstaller` (0% coverage):** No tests for `installedXPlanePluginVersion`, `findBundledXPlanePluginDir`, `bundledXPlanePluginVersion`, or `installXPlanePlugin` (fresh install, update, locked `.xpl`, missing folder).
- [ ] **Parking stands persistence, controller & UI (0% coverage):** No JSON round-trip test for `Airport::parkingSpots` / `Mission::departureParking` / `arrivalParking` in `tst_services.cpp`; no controller test for `importXPlaneParkingSpots()`; no UI tests for `AirportDialog` parking table, `MissionDialog` parking combos, or `FlightWeatherMapWidget::drawParkingSpots`.
- [ ] **`XPlaneAirportParser` edge cases:** Only one basic 2-spot happy-path test (duplicated identically in `tst_services.cpp:1094` and `tst_weather_watch.cpp:827`). Missing tests for `loadXPlaneParkingSpots()` Custom vs Global precedence, seaplane/heliport headers (`16`/`17`), duplicate disambiguation, heading normalization, invalid coords, `1301` rows, and >4 KB lines.
- [ ] **`PluginLinkServer` error & framing paths:** No tests for `protocolMismatch`, `pluginDisconnected`, second-client replacement, chunked line fragmentation, >16 KB line rejection, heartbeat timeout, `sendClear()`, `stop()`, or port-in-use failure.
- [ ] **`WeatherChartPainter` & `RouteProfilePainter`:** Missing tests for `describeRouteChart()`, narrow/zero-width rect safety, null `wind`/`temp` grids, and antimeridian rendering.
- [ ] **Fuzz targets (`tests/tst_fuzz.cpp`):** Add fuzz inputs for `parseAptDatParkingSpots()`, `apron_plugin::applyServerMessage()`, and `PluginLinkServer` framing.

### Flaky & Redundant Tests / CI Improvements
- [ ] **Flaky buffered reads** in [tst_weather_watch.cpp:549-551, 635-637, 710-712](../tests/tst_weather_watch.cpp#L549-L551) (`QTest::qWait(50)` + single `readAll()`).
- [ ] **Minute-boundary flake** in [tst_ui.cpp:270-293](../tests/tst_ui.cpp#L270-L293) (`briefingShowsWeatherFetchTime` asserts exact `"12 MIN AGO"` against live wall clock).
- [ ] **Duplicate test:** Remove duplicate `parseAptDatParkingSpots` copy between `tst_services.cpp:1094` and `tst_weather_watch.cpp:827`.
- [ ] **CI:** Add `UBSAN_OPTIONS=print_stacktrace=1` in `ci.yml`'s `memory` job, exercise `scripts/build.sh --package` on Linux CI so `cmake --install` omissions are caught, and consider macOS CI coverage.

---

## 7. Documentation Audit

### 7.1 Broken or Factually Wrong Documentation
- [ ] **[README.md:28, 44](../README.md#L28-L45):** Still uses removed feature name **"Weather along the route"** (replaced by **Weather charts**) and omits Route, SIGWX, Wind & Temperature charts, and PDF export despite showing `dialog-weather-charts.png`.
- [ ] **[docs/release-notes/v0.2.0-beta.1.md:7](../docs/release-notes/v0.2.0-beta.1.md#L7):** Says *"Open from Mission Briefing or **Route Weather**"* — *Route Weather* was removed; it's **Weather Charts...** on Mission Briefing and the right-click/*More* menu.
- [ ] **[docs/release-notes/v0.2.0-beta.1.md:28](../docs/release-notes/v0.2.0-beta.1.md#L28):** Lists plugin buttons as *Move to Stand*, *Set Time*, *Enable Real Weather* — actual labels in `PluginMain.cpp` are `MOVE TO STAND` (or `MOVE TO <ICAO>`), `SET <HH:MMZ>`, and `ENABLE LIVE WX`. Also clarify bundled plugin is Windows (`win_x64`) only.
- [ ] **[docs/wiki/Architecture.md:74](../docs/wiki/Architecture.md#L74):** Lists `SignificantWeather` under `src/app`, when it actually lives in `src/domain` (`apron_domain`).
- [ ] **[docs/wiki/Live-Flight-Map.md:3](../docs/wiki/Live-Flight-Map.md#L3):** Says *"No X-Plane plugin is needed"* without explaining the optional `v0.6.0` cockpit plugin.
- [ ] **[docs/wiki/Missions-and-Lifecycle.md:62-84](../docs/wiki/Missions-and-Lifecycle.md#L62-L84)** & **[docs/wiki/Post-Flight-and-Logbook.md:5](../docs/wiki/Post-Flight-and-Logbook.md#L5):** Say *Completed* is only reached manually (omitting auto-completion), omit runway surfaces from the sign-off fingerprint list, and list an outdated briefing section order (omitting Landing performance and Operational & Airfield Remarks, and putting Alerts last instead of first).
- [ ] **[docs/wiki/Getting-Started.md:60-62](../docs/wiki/Getting-Started.md#L60-L62):** Menu summary omits *Mission → Import from SimBrief...* and *Airline → Add Aircraft File / Open Aircraft Files Folder*.

### 7.2 Missing Documentation for `v0.2.0` Features
- [ ] **X-Plane 12 Cockpit Plugin (`v0.6.0`) & Weather Watch:** Needs a dedicated wiki page linked from `_Sidebar.md`, `Home.md`, `Live-Flight-Map.md`, `Weather.md`, and `README.md`, covering:
  - Installation/updates from *File → Settings → Cockpit Plugin* (`win_x64/ApronDispatch.xpl` + `version.txt`, close X-Plane before updating).
  - TCP `127.0.0.1:8771` link, protocol v1 check, and all 4 plugin views (*Missions*, *Mission Setup* pre-flight gates + load/reposition buttons, *Active Mission* timeline + alerts, *Audio & Voice* volume/chime/SAPI5 voice selector + `settings.ini`).
  - X-Plane *Plugins → Apron Dispatch* menu items, assignable commands (`apron_dispatch/toggle_window`, `apron_dispatch/acknowledge`), and below-1,000 ft AGL quiet rule.
  - Weather Watch engine (60 s + file watcher, 6 hazard types, 60 min lookahead, `Candidate → Active → Acknowledged → Cleared` lifecycle, desktop Weather Watch bar).
- [ ] **Airport parking stands:** Document in `README.md`, [Runways.md](../docs/wiki/Runways.md) (*Import XP Parking*, `apt.dat` 1300 parsing, Custom vs Global Scenery), [Missions-and-Lifecycle.md](../docs/wiki/Missions-and-Lifecycle.md) (*Departure/Arrival Stand*, *Load XP Stands*, briefing sheet), and [Live-Flight-Map.md](../docs/wiki/Live-Flight-Map.md) (*Show on Map → Parking Stands*, iPad markers & plan card).
- [ ] **Automatic end-of-mission detection & flight track cleanup:** Document in [Live-Flight-Map.md](../docs/wiki/Live-Flight-Map.md), [Missions-and-Lifecycle.md](../docs/wiki/Missions-and-Lifecycle.md), and [Post-Flight-and-Logbook.md](../docs/wiki/Post-Flight-and-Logbook.md).
- [ ] **Settings, data files & alerts:** Add *Landing Planning Factor* and *Cockpit Plugin* to [Getting-Started.md](../docs/wiki/Getting-Started.md#L39-L47); add `WeatherWatchState` in `live-flight.json` and plugin `settings.ini` to [Data-and-Backups.md](../docs/wiki/Data-and-Backups.md#L17); add/cross-reference the 6 in-flight Weather Watch alerts in [Alerts-Reference.md](../docs/wiki/Alerts-Reference.md); update *Screens at a glance* in [Home.md](../docs/wiki/Home.md#L34-L43).
- [ ] **README layout & data sources:** Add `plugin/`, `tools/`, `src/web/`, `licenses/`, **Natural Earth**, **X-Plane `apt.dat`**, and **X-Plane SDK** to [README.md](../README.md#L84-L107).
- [ ] **Developer docs:**
  - [Architecture.md](../docs/wiki/Architecture.md): Add `ApronDispatchPlugin`, `weather_watch_replay`, `WeatherWatch`, `SignificantWeather` (in Domain), `WeatherWatchRunner`, `ChangeHistory.h`, `PluginLinkServer`, `PluginInstaller`, `XPlaneAirportParser`, `XPlaneForecastReader::loadPair()`, and `WeatherChartsDialog`.
  - [Building.md](../docs/wiki/Building.md): Add `tst_weather_watch`, `-DAPRON_BUILD_PLUGIN`, `-DAPRON_BUILD_TOOLS`, Windows plugin bundling in `build.ps1`, `tools/weather_watch_replay.cpp`, and `scripts/record-weather.py` / `.cmd`.

### 7.3 Outdated, Orphaned & Missing Screenshots
- [ ] **5 visibly outdated `v0.1.0` screenshots to regenerate:**
  1. `docs/images/03-mission-briefing.png` — missing *Weather Charts...* button; still shows pre-beta.3 F/O currency bug.
  2. `docs/images/04-live-flight-wx-map.png` — missing Weather Watch bar (`WATCH:`/`PLUGIN:`) and Felt/Forecast turbulence row.
  3. `docs/images/05-airports-directory.png` — missing *Import XP Parking* button.
  4. `docs/images/dialog-mission.png` — missing Departure/Arrival Stand row and Takeoff/Landing Flaps + Anti-Ice row.
  5. `docs/images/dialog-airport.png` — missing Parking Spots table and *Import from X-Plane...* button.
- [ ] **Orphaned image:** `docs/images/06-fleet-registry.png` is unused by any doc (either link it in `Weight-and-Balance.md`/`Fuel-and-Performance.md` or remove it).
- [ ] **Missing screenshots:** Add screenshots for the **X-Plane 12 cockpit plugin (`v0.6.0`)** and **File → Settings...** (`SettingsDialog`).

### 7.4 Repository & Documentation Hygiene
- [ ] **Clean up `docs/proto-specs/`:** Two raw Google Docs exports with spaces, truncated titles (`plugin des`), Unicode en-dashes, personal attribution notes, and stale claims (*"Nothing in it has been built yet"*) contradicted by `v0.2.0-beta.1`. Remove the obsolete Weather Watch proto-spec once wiki docs are written; remove or move the Custom Weather Scenario draft to a clean path (e.g., `docs/rfcs/custom-weather-scenarios.md`) or GitHub Issues / `Ideas.md`.
- [ ] **Wiki sync:** Run `scripts/publish-wiki.sh` (after fixing its SSH URL rewrite bug) once `docs/wiki/` and `docs/images/` are updated.

---

## 8. Recommended Remediation Roadmap

1. **Batch 1 — Immediate `v0.2.0-beta.2` Stability & CI Fix:**
   - Fix `C1` (ASan UAF in `tst_controller.cpp:821`) to restore green `main` CI.
   - Fix `C2` (`CockpitChime` FMOD UAF), `C3` (`WeatherWatch` `destEtaMin` 60-min cap), `C4` (`RouteProfilePainter` infinite loop), and the core tracking/alert/plugin high-severity bugs (`H1`–`H18`, `H20`, `H23`–`H27`).
2. **Batch 2 — Services, Cross-Platform & Test Hardening:**
   - Fix `H19`, `H21`, `H22`, key medium bugs (store rollback, `XPlaneClient` NaN clamp, `XPlaneAirportParser` `scenery_packs.ini`, `build.ps1` `try/finally` & tab count, `weather_watch_replay.cpp`), and add missing tests/fuzzers for `PluginInstaller`, parking stands, `PluginLinkServer`, and `XPlaneAirportParser`.
3. **Batch 3 — Documentation & Visual Refresh:**
   - Fix broken/inaccurate links and wording in `README.md`, `v0.2.0-beta.1.md`, and `Architecture.md`; write the new X-Plane Plugin & Weather Watch wiki page; update all affected wiki pages; refresh the 5 outdated screenshots; clean up `docs/proto-specs/`; republish GitHub Wiki.
4. **Batch 4 — Structural Refactoring (for `0.3.0`):**
   - Decompose `DispatchController.cpp`, `PluginMain.cpp`, and `WeatherWatch.cpp`; extract a shared zero-Qt plugin protocol codec; move `apt.dat` & DNS off the GUI thread; adopt cookie-based web auth and cached `planJson`.
