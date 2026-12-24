# Cockpit Plugin & Weather Watch

Apron Dispatch includes an optional native **X-Plane 12 cockpit plugin (`v0.6.14`)** and a live **Weather Watch** engine. Basic flight tracking and map radar work over UDP without the plugin; installing the plugin adds an in-cockpit mission desk, pre-flight setup and loading, an in-flight timeline, and audible Weather Watch alerts.

The buttons and the voice of the plugin are in English. With the program in [French](Getting-Started.md#language), the alerts and the mission data in its window are French.

## Installing or updating the plugin

> On Linux, leave the folder `Resources` of the download next to the `.AppImage`: the plugin is in it. On macOS the plugin can be built from source (`plugin/`).

![Settings with the cockpit plugin](../images/dialog-settings.png)

1. Close X-Plane 12 (on Windows it locks `.xpl` files while running).
2. In Apron Dispatch, open **File → Settings...** and make sure your X-Plane 12 folder is detected or selected.
3. Under **Cockpit Plugin**, click **Install X-Plane Plugin...** (or **Update Plugin...** / **Reinstall Plugin...**).
4. Apron Dispatch copies `version.txt` to `<X-Plane 12>\Resources\plugins\ApronDispatch\` and `ApronDispatch.xpl` to its `win_x64\` folder (`lin_x64/` on Linux).

*Update Plugin...* appears only when the plugin's version number differs from the installed one. A new Apron Dispatch release with the same plugin version does not ask you to install the plugin again; see [Building](Building.md#the-x-plane-plugins-version). A plugin dev build adds a hash of the binary to its version (for example `0.6.2-dev+d3e4fb61`), so every rebuild shows as an update; see [Building](Building.md#x-plane-plugin-dev-build).

When both programs are running, the plugin connects automatically to Apron Dispatch over localhost TCP (`127.0.0.1:8771`, retrying every 5 seconds). The **PLUGIN:** badge on the **Live Flight & WX Map** tab shows the connection state.

## Cockpit plugin views

Open the floating window from X-Plane's **Plugins → Apron Dispatch → Show window** menu (or bind the `apron_dispatch/toggle_window` command). The window never grabs keyboard focus so cockpit shortcuts keep working.

1. **Missions:** lists the missions that can still be flown (up to 60), the nearest departure first. Selecting one updates the tracked mission on the desktop tab.
2. **Mission Setup (pre-flight gate):** checks every departure condition before unlocking **START MISSION**:
   - **On ground & departure airport** (within 5 NM) and **briefed parking stand** (within 50 m, when assigned) — if you are elsewhere, the line says **Restart at stand**: start the flight at that stand from X-Plane's **Flight Configuration**, where the stands have the same names, or with [Set Up in X-Plane](Missions-and-Lifecycle.md#setting-up-the-flight-in-x-plane) from Apron Dispatch. X-Plane then clears the stand and puts you on it. The plugin does not move the aircraft itself: doing so crashed or froze X-Plane, or put the aircraft into another one parked at the stand.
   - **Simulator UTC time** (within ±1 hour of ETD) — use **SET `<HH:MMZ>`** to set X-Plane 15 minutes before ETD.
   - **X-Plane Live Real Weather** — use **ENABLE LIVE WX** to switch X-Plane to real weather.
   - **Payload, fuel and CG** — use **APPLY LOAD** (or **RE-APPLY**) to load the mission's briefing weights and CG offset into the aircraft. X-Plane's empty weight has no crew, so the plugin adds it in the front seats: the aircraft's BOW less X-Plane's empty weight. When the two do not fit (BOW below the empty weight, or a crew above 15% of the BOW), it loads no crew and says so: check the BOW in the Fleet Registry, or the aircraft loaded in X-Plane.
   - **Flight plan** — **LOAD FLIGHT PLAN** puts the route of the mission into the aircraft's FMS or GPS, on both sides, with its departure and arrival procedures when X-Plane knows them. The line then says how many points are in the FMS. To file the plan with X-Plane's own ATC, click *Get from FMS* in its flight plan form and type the alternate and the altitude there: X-Plane does not take these two from the FMS, so the window shows them below the line. It is not needed for the start. The button is there until the takeoff, also after **START MISSION**, and replaces the plan that is in the FMS. It needs X-Plane 12.1 or newer. In an older one, or in an aircraft with an FMC of its own that does not take the plan, load it there yourself: it is also in `Output/FMS plans`, see [The route in X-Plane](Missions-and-Lifecycle.md#the-route-in-x-plane).

   ![The route of the mission is in the FMS](../images/cockpit-load-flight-plan.png)
3. **Active Mission:** shows a 7-stage flight timeline (`START → T/O → CRZ → DES → LDG → PARK → END`), elapsed mission timer (`T+HH:MM:SS`), live Weather Watch alerts (**ACKNOWLEDGE**, `<`/`>` pager), and arrival completion status. In the air, with a route attached, it also shows the next point with its distance and time against the plan, and the fuel against the plan and at landing. Below that comes the arrival: how far it is to the top of descent, the descent rate, and the approach speeds, the runway distance and the wind for the landing.
   - When you park at the destination, at the planned arrival stand or any other one (it can be taken, or ATC may give you another), with engines shut down and the parking brake set, the plugin shows *"Arrived -- waiting for Apron Dispatch to log the flight..."* until Apron Dispatch confirms completion, or lets you click **COMPLETE MISSION**.
   - When you park at another airport, **END HERE** logs the flight there as a [diversion](Post-Flight-and-Logbook.md#landing-somewhere-else). At the planned alternate it is logged by itself.
   - **Plugins → Apron Dispatch → Abort active mission** aborts an unlanded flight; if a landing has already been recorded, Apron Dispatch protects the track until post-flight is saved.
4. **Audio & Voice:** configures alert volume (0–100%, default 80%), **CHIME SOUND** (single chime for caution, double chime for warning), **VOICE READOUT** (off by default), voice selector (Windows SAPI 5 voices or *X-Plane default*), **TEST CHIME**, and **TEST VOICE**. Settings are stored in `<X-Plane 12>\Resources\plugins\ApronDispatch\settings.ini`.

### X-Plane menu & commands

- Menu (**Plugins → Apron Dispatch**): *Show window*, *Audio & voice...*, *Acknowledge alert*, *Abort active mission*, *Sound*, *Speech*, *Test alert*.
- Assignable commands: `apron_dispatch/toggle_window`, `apron_dispatch/acknowledge`.
- Weather alerts are shown on every page, also when the mission was not started in the cockpit.
- X-Plane's replay is not a flight: the timeline, the recording and the Weather Watch wait until it ends.
- **Sterile cockpit rule:** below 1,000 ft AGL, caution alerts are held until climb-out and voice readouts are suppressed.

### When X-Plane crashes

The plugin writes its version, the buttons you press and what came of them to `Log.txt` in the X-Plane 12 folder, in lines that start with `[Apron Dispatch]`. Each line is saved at once, so the last one shows what the plugin did before a crash. Copy the file before you start X-Plane again, because the start overwrites it, and attach it when you report the problem.

## Weather Watch

While a mission is active and X-Plane is flying in Real Weather, Weather Watch runs in a background thread every 60 seconds and whenever X-Plane updates files in `Output/real weather` (retrying in 15 seconds if a file is still being written).

### What it watches

| Hazard | Caution | Warning | Lookahead |
|---|---|---|---|
| **Storms (CB)** | ≥ 10% cover reaching flight path | ≥ 30% cover reaching flight path | 60 min ahead (10 NM on-path, 20 NM nearby) |
| **Turbulence** | Moderate (EDR ≥ 0.20) | Severe (EDR ≥ 0.45) | 60 min ahead |
| **Icing** | ≥ 50% cloud between 0 and −20 °C over ≥ 20 NM | — | 60 min ahead |
| **Destination / alternate ceiling & visibility** | Ceiling < 1,000 ft or vis < 3 SM | Ceiling < 500 ft or vis < 1 SM | Within 60 min of destination (shown passively earlier) |
| **Destination crosswind (with gusts)** | ≥ 80% of aircraft limit | > 100% of aircraft limit | Within 60 min of destination |
| **Landing fuel** | Estimated landing fuel below reserve + contingency. The rest of the flight counts with its planned burn, and with more when the wind makes it longer | Below reserve | Whole remaining route |

### Alert lifecycle & desktop bar

- Alerts move through `Candidate → Active → Acknowledged → Cleared`. Two consecutive checks confirm or clear an alert (urgent warnings within 10 minutes fire immediately).
- Hazards that were already on the signed briefing and have not significantly worsened stay silent. One that is gone is reported as cleared, but only within the part of the route that is searched.
- A hazard that grows is announced again, also when it grows slowly: it is compared with what you were last told.
- Spoken times follow the clock of X-Plane's weather, also when it differs from the PC's.
- The **Weather Watch bar** on the **Live Flight & WX Map** tab displays the `WATCH:` status, `PLUGIN:` status, active/nearby hazard summary, and an **Acknowledge** button. Open alerts are persisted in `live-flight.json` so restarts do not repeat acknowledged alerts.
