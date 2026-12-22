# Fix Guide & Counter-Analysis — `v0.2.0-beta.1` Code Review

- **Date:** 2026-12-18
- **Checked against:** `feb0ccb` (`main`)
- **Companion to:** [code-review-v0.2.0-beta.1.md](code-review-v0.2.0-beta.1.md) (referred to below as *the review*; finding IDs such as `C1` and `H7` are the review's)

This document does two things:

1. **Counter-analysis.** It sums up an independent check of the review's claims against the code: what holds, what doesn't, and what needs correcting.
2. **Fix guidance.** It gives an ordered, concrete plan for fixing the confirmed problems, with the test that proves each fix.

---

## Part 1 — Counter-Analysis Synthesis

### 1.1 Method
About 25 claims were checked directly in the source. All four Critical findings were checked, along with the highest-impact High findings and every documentation claim that could be checked with `grep`/`ls`. The remaining Medium and Low findings were **not** checked one by one. Treat them as leads, not facts, until each is reproduced or read.

### 1.2 Verdict
The review is **substantially accurate and worth acting on**. Every Critical finding is real. No High finding that was checked turned out invented, but two items are probably false positives, and some line counts and line references are out of date.

### 1.3 Confirmed findings

| ID | Claim | Evidence |
|---|---|---|
| C1 | Use-after-free in test | `tests/tst_controller.cpp:781` takes `dep`; `restart()` at `:810` destroys `m_ctl`; `:821` reads `dep->latitude`. `depLat` already exists at `:783`. |
| C2 | FMOD reads a buffer that is being rewritten | `plugin/src/Chime.cpp:56-71`: `m_playPcm` is resized/overwritten on every `play()` and passed to `XPLMPlayPCMOnBus(..., nullptr, nullptr)`. `XPluginStop` (`PluginMain.cpp:1826-1829`) deletes the context without stopping channels. |
| C3 | `destEtaMin` capped at about 60 min | `WeatherWatch.cpp:812` breaks the sampling loop past `lookaheadMin`; `:1079` takes `ahead.last().minutesAhead`; `:1081` and `:1153` use that value. |
| C4 | GUI hang in `RouteProfilePainter` | `frameOf()` uses `area.adjusted(56, 12, -12, -44)`, so plot width = `area.width() - 68`. At ≤ 0, `while (f.plot.width() * step / f.totalNm < 70) step *= 2;` (`:169`) never ends. The review's "≤ 68" threshold is correct. |
| H1 | Mid-air start blocks tracking | `DispatchController.cpp:1720-1724`: no `state.onGround` term. |
| H2 | Track not cleared on mission switch | `setTrackedMissionId()` (`:1455-1470`) resets milestones and watch state but not `m_flightTrack`. |
| H3 | Stand at `(0,0)` blocks auto-end | `FlightTracking.cpp:558-566`: the airport gets a finite/non-zero check, the stand does not. |
| H4 | Jumps ≤ 25 NM never treated as teleports | `FlightTracking.cpp:131`: `if (movedNm <= 25.0) return false;` |
| H6 | Stale pending job | `WeatherWatchRunner::submitJob()` keeps a full job snapshot in `m_pendingJob` and dispatches it after the earlier result has already updated state; `onWorkerFinished()` emits even when `!m_running`. |
| H7 | Evaluation storm | `WeatherWatch.cpp:674-686`: early returns happen **before** `st.lastCheckedUtc = in.nowUtc` (`:695`), and `DispatchController.cpp:1826-1830` fires `simJumped` on every telemetry tick once the gap is ≥ `simAcceleratedCheckSec`. *Nuance:* while **paused**, sim time is frozen, so the gap rarely grows; the real triggers are **parked on the ground** and **Real Weather off**, where sim time keeps running. |
| H8 | Icing during descent never confirms | `WeatherWatch.cpp:1062-1063` assigns `baseFt`/`topFt` without `min`/`max`. |
| H12 | Protocol drift | `PluginLinkServer.cpp:177,185` send `voice` and `acknowledged`; `plugin/src/Protocol.cpp` never reads either key. |
| H13 | Locale-sensitive parsing | `std::atof` at `Protocol.cpp:129,408-421…` and `PluginMain.cpp:226`. |
| H5 | Plugin tells the pilot the flight is logged too early | `PluginMain.cpp:1263` text; local `tl.completed = true` at `Protocol.cpp:982`. |
| Docs | Release notes, Architecture, images | `v0.2.0-beta.1.md:7` ("Route Weather") and `:28` (wrong button labels; real ones are `MOVE TO STAND` / `MOVE TO <ICAO>`, `SET <HH:MMZ>`, `ENABLE LIVE WX`); `Architecture.md:74` places `SignificantWeather` in `src/app` (it is in `src/domain`); `06-fleet-registry.png` isn't used in any doc; `README.md:28,44` still say "Weather along the route". |

### 1.4 Disputed findings (do not fix as written)

**D1. README "broken link" (review §7.1, first item) — likely false positive.**
`[Releases](../../releases)` in the repo-root `README.md` is a common GitHub idiom. GitHub resolves it against `/<owner>/<repo>/blob/main/`, so the link lands on `/<owner>/<repo>/releases`. The review has it backwards: this same link would break inside `docs/wiki/`, not in the root README.
→ **Action:** open the README on github.com and click the link. If it works, delete the item from the review. If you want the link to work everywhere (local viewers, the wiki copy), use the absolute URL `https://github.com/<owner>/<repo>/releases`.

**D2. H20, SimBrief double percent-encoding — unproven, probably not a bug.**
`QUrlQuery` keeps existing `%XX` sequences in tolerant mode, so pre-encoding with `QUrl::toPercentEncoding` usually goes through unchanged. Pre-encoding is in fact the usual workaround for `QUrlQuery` leaving `+` unescaped.
→ **Action:** do not change the code yet. First add a unit test that builds the request URL for the usernames `"john doe"`, `"a+b"` and `"émile"`, and assert that the encoded query is `username=john%20doe`, `username=a%2Bb` and `username=%C3%A9mile`. Fix only if that test fails, and downgrade H20 to *unverified* in the review meanwhile.

### 1.5 Factual errors in the review document itself

| Where | Review says | Actual |
|---|---|---|
| §5, `.ini` §4 | `DispatchController.cpp` ~1,911 lines | 2,100 |
| §5, `.ini` §4 | `PluginMain.cpp` ~1,664 lines | 1,847 |
| §5, `.ini` §4 | `WeatherWatch.cpp` ~1,247 lines | 1,369 |
| H5 | `Protocol.cpp#L1047-L1055` | The local completion is set at `Protocol.cpp:982`. Lines 1047-1055 are the arrival-readiness check that leads there; cite both. |
| §7.4 | Quotes a person's name from the proto-specs | Remove the name from the review as well; it is the very problem being flagged. |

### 1.6 Hygiene of the review files
- **`Full Codebase & Documentation Review — A.ini`** (repo root, untracked) is plain text, not INI. It is a lossy copy of the Markdown review, and its filename contains spaces and an em-dash. **Delete it**; the Markdown file is the canonical version.
- **Publication risk.** The GitHub repository is public. The review describes a local-server DNS-rebinding bypass (H16) and ways to crash the X-Plane process (C2, H14). Either fix those before committing the review, or keep the review out of the repo (for example in a private issue or a draft security advisory).
- **Unverified Medium/Low items.** About 60 Medium/Low items are stated as fact without reproduction. Before working on any of them, confirm it the same way as above: read the code, or write a failing test.

---

## Part 2 — Fix Guidance

Each batch should end with a green `Memory checks` (ASan/UBSan) CI job. Each fix has three parts: **What to change**, **Test** (which should fail before the fix and pass after it), and **Watch out**.

### Batch 0 — Restore green CI (do first, one small commit)

#### C1 — `tst_controller` use-after-free
- **Change:** `tests/tst_controller.cpp:821` → `QTRY_VERIFY(m_ctl->flightTrack().last().latitude > depLat + 0.25);`
- **Also:** search the test files for other pointers taken from `findAirport/findMission/findAircraft` that are used after `restart()`, `importBackup()` or `undo()`. The same pattern will recur.
- **Test:** the existing test under ASan.

### Batch 1 — Crashes and hangs

#### C4 — `RouteProfilePainter` infinite loop
- **Change:**
  1. In `paintRouteProfile()`, right after `frameOf()`: `if (f.plot.width() < 1.0 || f.plot.height() < 1.0) { p.restore(); return; }`
  2. Make the scale loop safe on its own: `int step = 25; while (step < 1'000'000 && f.plot.width() * step / f.totalNm < 70) step *= 2;`
  3. In `describeRouteProfile()`, use the same guard (return `{}`), and clamp the index: `i = std::clamp<qsizetype>(i, 0, s.points.size() - 1)`.
  4. Make `RouteCrossSection::isValid()` also check that each weather vector is either empty or has `altitudesFt.size() * points.size()` entries (the same rule `valueAt()` already uses).
- **Test:** paint into `QRectF(0,0,60,200)`, `QRectF(0,0,0,0)` and `QRectF(0,0,300,40)` on a `QImage` with a valid cross-section. The test must return (use a `QTest` timeout) and pass under ASan.

#### C2 — `CockpitChime` audio buffer lifetime
- **Change:**
  1. Remove `m_playPcm`. Pass `m_cautionPcm.data()` / `m_warningPcm.data()`; these never change after construction.
  2. Set the gain with `XPLMSetAudioVolume(ch, vol)` instead of scaling samples.
  3. Track live channels: register an `XPLMPCMComplete_f` callback (refcon = `this`) that removes the channel from a small `std::vector<FMOD_CHANNEL*>`. Before playing a new chime, `XPLMStopAudio()` any live one, so chimes never overlap.
  4. Add `CockpitChime::stopAll()`, and call it from `XPluginDisable()` and before `delete g_ctx` in `XPluginStop`.
- **Watch out:** the completion callback can run on the audio thread. Guard the channel list with a `std::mutex`, or use an atomic flag, and never call XPLM UI functions from it.
- **Test:** manual in X-Plane: double-click *TEST CHIME*, fire caution then warning straight away, then reload plugins (*Developer → Reload plugins*) while a chime plays. On Windows, run once with Page Heap enabled (`gflags /p /enable X-Plane.exe`).

#### H14 — `SIGPIPE` (Linux/macOS plugin builds)
- **Change:** use `send(..., MSG_NOSIGNAL)` on Linux and `setsockopt(SO_NOSIGPIPE)` on macOS. On `sent < 0` with an error other than `EWOULDBLOCK`/`EAGAIN`/`WSAEWOULDBLOCK`, call `disconnect()` so the reconnect logic runs.
- **Priority note:** only matters if you ship non-Windows plugin builds. Today the bundled plugin is `win_x64` only (see H15), so this can move to Batch 3 if Linux/macOS is not planned for beta.2.

### Batch 2 — Wrong flight data and wrong alerts

#### C3 — `destEtaMin` capped at 60 min
- **Change:** keep the 60-minute horizon for `ahead` hazard sampling, but compute the destination ETA from the whole route:
  - In the sampling loop (`WeatherWatch.cpp:~796-813`), **do not `break`**. Keep adding to `elapsedMin` up to the destination, and only push into `ahead` while `elapsedMin <= cfg.lookaheadMin || isDest`. Save the final value as `destElapsedMin`.
  - Line 1079: `const double destEtaMin = destElapsedMin > 0 ? destElapsedMin : (remainingNm / std::max(80.0, avgCruiseGs)) * 60.0;`
  - If going all the way to the destination costs too much CPU on long routes, compute `destEtaMin` from `remainingNm / gs` instead. It is less accurate with climb/descent speeds, but still correct in scale.
- **Test (`tst_weather_watch`):** a 4-hour route with `fuelTotalLbs = 3500`, `cruiseFuelFlowLph = 2000` and `reserveFuelLbs = 1500` must raise the landing-fuel alert straight after takeoff. A destination with IFR weather on the same route must **not** raise an airport alert until about 60 min out.
- **Watch out:** once fixed, the `nearbyHazards` fallback paths (`:1119`, `:1145`) become reachable for the first time. Read them before shipping.

#### H7 — Evaluation storm while parked or with Real Weather off
- **Change (both parts):**
  1. In `evaluateWeatherWatch()`, set `st.lastCheckedUtc = in.nowUtc;` **before** the `OffPaused`/`OffNotRealWeather`/`OffOnGround` early returns. Alternatively, add a separate `lastEvaluatedUtc` and use that for `simJumped`.
  2. In `Worker::evaluate()` (`WeatherWatchRunner.cpp:26-54`), check the cheap gates (paused, not real weather, parked) **before** reading GRIB/METAR from disk.
- **Test:** feed 30 telemetry ticks at 5 Hz with `parkingBrakeSet && !engineRunning`, moving sim time forward by 10 min, and assert that the runner dispatched at most one job (expose a counter, or count `evaluationFinished`).

#### H6 — Stale pending job and missing generation check
- **Change:**
  1. Replace `std::optional<WeatherWatchJob> m_pendingJob` with `bool m_rerunPending`. In `onWorkerFinished()`, if it is set, ask the controller for a **fresh** snapshot (a signal such as `rerunRequested()`) instead of dispatching an old one.
  2. Add `quint64 m_generation` to the controller. Increase it in `clearWatchForMissionEnd()`, `setTrackedMissionId()` and reset; copy it into each job; drop results whose generation doesn't match.
  3. Start `onWorkerFinished()` with `if (!m_running) { m_busy = false; return; }`.
- **Test:** submit job A, then job B while A is still running. Make A's result clear an alert and B's snapshot still contain it; the alert must stay cleared.

#### H1 + H2 — Tracking blocked or merged
- **H1 change:** `const bool atWrongAirportBeforeStart = state.onGround && depHasCoords && …`
- **H2 change:** in `setTrackedMissionId()`, add `m_flightTrack.clear();` (and whatever track file or cache belongs to it) next to the milestone reset.
- **Test:** (a) connect while airborne 50 NM from departure; points and milestones must be recorded. (b) Track mission A, switch to B; B's track must start empty.

#### H3 + H4 — Wrong automatic mission end
- **H3 change:** extract the airport check at `FlightTracking.cpp:550-552` into `geo::hasValidCoordinates(lat, lon)`, and apply it to the stand. An invalid stand should count as "not required" (`arrivalParkingRequired = false`), not as "required and never reached".
- **H4 change:** replace the flat 25 NM rule with an implied-speed rule: a jump is a teleport if `movedNm > 2.0 && impliedKts > 1200`, or `movedNm > 25.0 && dtSec < 30`. Also treat an airborne → on-ground change together with a position jump > 2 NM in one sample as a teleport, not a touchdown.
- **Test:** a 15 NM jump in 1 s from cruise to a ramp must not set `landingUtc` and must not auto-complete. A stand saved at `(0,0)` must still allow auto-end at the airport.

#### H8 — Icing during descent
- **Change:** `h.baseFt = std::min(a_alt, b_alt); h.topFt = std::max(a_alt, b_alt);`
- **Test:** descend through a 6,000 ft icing layer over two checks; the alert must confirm.

### Batch 3 — Plugin ↔ app protocol

#### H12 + H13 — Protocol drift and locale
- **Change:**
  1. In `plugin/src/Protocol.cpp`, read `voice` → `alert.voiceAllowed` and `acknowledged` → `alert.acknowledged`. Alerts that arrive already acknowledged must not open the window or chime.
  2. Replace every `std::atof` with a helper `parseDouble(std::string_view, double fallback)` built on `std::from_chars`. MSVC supports `from_chars` for floating point; check the minimum Apple Clang version if macOS matters.
  3. Longer term (review §5.2): one zero-Qt codec header shared by both sides.
- **Test:** a round-trip test that runs `PluginLinkServer`'s encoder and the plugin's `applyServerMessage()` with `std::setlocale(LC_NUMERIC, "de_DE.UTF-8")` (skip it if the locale is missing) and checks `departureLat == 48.96944`.

#### H5 — Plugin reports the flight as logged too early
- **Change:** the plugin may *detect* arrival, but it should show "Arrived — waiting for Apron Dispatch to log the flight…" until it gets `mission_completed`. Split the plugin's *END MISSION* message into `abort_mission` (discard) and `complete_mission` (ask the app to log it), and have the app refuse `abort_mission` for a flight that has a landing and isn't logged yet, unless confirmed.
- **Also:** do not repeat the chime/voice when `mission_completed` arrives for a mission the plugin already announced.

### Batch 4 — Documentation (can run in parallel with Batches 1-3)

Order by user impact:
1. **Release notes `v0.2.0-beta.1.md`:** line 7 → "Open from **Weather Charts…** in Mission Briefing (or the right-click / *More* menu)". Line 28 → the real labels (`MOVE TO STAND`, `SET <HH:MMZ>`, `ENABLE LIVE WX`), and state that the bundled plugin is Windows-only.
2. **README:** replace "Weather along the route" with "Weather charts" (SIGWX, wind/temperature, route profile, PDF) at lines 28 and 44. Leave the Releases link alone (see D1).
3. **New wiki page `Cockpit-Plugin-and-Weather-Watch.md`,** linked from `_Sidebar.md`, `Home.md`, `Live-Flight-Map.md`, `Weather.md` and the README. Outline it as in the review §7.2, and write it from the code (`PluginMain.cpp` labels, `WeatherWatch.cpp` hazard list), not from the proto-spec draft.
4. **Parking stands and automatic mission end:** add a paragraph each to `Runways.md`, `Missions-and-Lifecycle.md`, `Live-Flight-Map.md` and `Post-Flight-and-Logbook.md`. Also fix "Completed only manually" in `Missions-and-Lifecycle.md`.
5. **Architecture.md:** move `SignificantWeather` to Domain, and add the new classes listed in the review §7.2.
6. **Screenshots:** take them **after** the Batch 1-3 UI fixes, so you capture them once. Regenerate the 5 listed; add plugin and Settings shots; link or delete `06-fleet-registry.png`.
7. **`docs/proto-specs/`:** once the wiki page exists, delete the Weather Watch draft. Move the Custom Weather draft to an issue or `docs/rfcs/custom-weather-scenarios.md`, without the personal notes.
8. **Fix the review itself** using §1.4-1.5 above, and delete the `.ini` copy.

### Batch 5 — Deferred to `0.3.0`
- H15-H19, H21-H27 and the Medium/Low lists, **each after it has been confirmed** (§1.6).
- The structural work in review §5 (splitting `DispatchController`, `PluginMain` and `WeatherWatch`; a shared protocol codec; parsing `apt.dat` off the GUI thread). Do this only after Batches 1-3 have added the regression tests that make the refactor safe.
- Security item H16 (local HTTP `Host` check): fix before the review is made public, otherwise in 0.3.0. Reject requests with a missing or unparseable `Host` (`400`), and only accept `localhost`, `127.0.0.1`, `[::1]` or the machine's LAN address when the iPad view is on.

---

## Part 3 — Suggested beta.2 scope

| Must | Should | Later |
|---|---|---|
| C1, C2, C3, C4, H1, H2, H6, H7 | H3, H4, H5, H8, H12, H13, release-note & README fixes, plugin wiki page | everything else, after confirmation |

This is about 15 changes instead of the review's ~25-item Batch 1, and it covers every crash, hang and wrong-flight-data bug that was confirmed.
