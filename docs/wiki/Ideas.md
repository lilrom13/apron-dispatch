# Ideas

Everything we might do one day, in one place. **This is not a roadmap:** there is no order, no date and no promise.

**To add an idea**, write one line in the section that fits: what it is, and what it is good for. Put it in the *Inbox* when you are not sure where it goes. When an idea is built, delete its line here and mention it in the [changelog](../../CHANGELOG.md).

## Inbox

New ideas, not sorted yet.

- *(empty)*

## Waiting for a decision

- **License**: choose one before the repository becomes public.

## Aircraft and performance

- **Aircraft file editor** inside the program, so nobody has to edit JSON by hand, and tables pasted from a spreadsheet.
- **A place to share aircraft files** made by the community.

## Dispatch

- **NOTAMs** for departure, arrival and alternate; closed runways leave the planning automatically.
- **Route map on the briefing.**
- **Multi-leg trips**: legs that stay linked and move together, with trip totals.
- **Duty and rest limits** for the crew, from the logbook.
- **Airline colours** on the briefing and in the window.
- **Virtual airline economics**: charter price, fuel, fees, crew cost, profit per mission and per aircraft.
- **Fuel price and tankering** advice.

## Live flight and map

- **Microsoft Flight Simulator** (SimConnect), next to X-Plane.
- **Forecast time slider**, where X-Plane has files for later hours.

## iPad view

- **Checklists** for the aircraft type, ticked off on the tablet.

## Usability

- French translation, with the language in the settings.
- A modern light and dark theme next to the classic look.
- Check for a new version at startup.
- Kilograms or pounds, litres or gallons, chosen in the settings.
- Faster mission entry from the keyboard.

## Technical

- **Crash reports** with a stack trace, next to the log file.
- **SQLite storage** for several users on a shared drive and for years of logbook.
- **Background work**: read the 4 MB runway file and recalculate large mission boards off the screen thread.
- **Change history**: who changed what and when on each mission.
- **Installer** with a Start menu shortcut and `.lnmpln` file association; code signing against the SmartScreen warning; macOS and Linux packages.
- **More tests**: UI tests of the status menu and post-flight flow.
- **CI**: coverage on Linux, an MSVC build, `clang-tidy` and `clang-format`, several Qt versions.
- **UCRT64**: MSYS2 has deprecated the MINGW64 toolchain that the Windows build uses.
