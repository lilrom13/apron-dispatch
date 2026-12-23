# Apron Dispatch documentation

Apron Dispatch is the desktop dispatch office of your own virtual airline. You plan a mission, the app checks it against runways, weather, weight and balance, fuel and maintenance, and you sign a dispatch release that prints like a real one. After the flight you record what actually happened; that feeds the pilot logbook and the airframe hours.

> **For flight simulation only.** Not certified, not for real-world operations.

![Operations board](../images/01-operations-board.png)

## User guide

1. [Getting started](Getting-Started.md): install, first launch, settings, the main window.
2. [Airline and crew](Airline-and-Crew.md): naming your airline, the crew list.
3. [Missions and lifecycle](Missions-and-Lifecycle.md): planning a mission, Little Navmap plans, statuses and the dispatch release.
4. [Weather](Weather.md): METAR and TAF, flight categories, what the weather changes.
5. [Live flight and weather map](Live-Flight-Map.md): following the flight in X-Plane, radar and forecast.
6. [Cockpit plugin & Weather Watch](Cockpit-Plugin-and-Weather-Watch.md): X-Plane 12 cockpit desk, pre-flight loading and live enroute weather alerts.
7. [Runways](Runways.md): the runway database, X-Plane parking stands, choosing the runway, wind components and limits.
8. [Weight and balance](Weight-and-Balance.md): aircraft weights, load stations, CG envelope, the four weight checks.
9. [Fuel and performance](Fuel-and-Performance.md): the fuel plan and the takeoff calculation.
10. [Aircraft files](Aircraft-Files.md): performance tables for your aircraft, and how to make them.
11. [Post-flight and logbook](Post-Flight-and-Logbook.md): recording actuals (manual or automatic) and the pilot logbook.
12. [Maintenance](Maintenance.md): airframe hours and cycles, inspection intervals and alerts.
13. [Data and backups](Data-and-Backups.md): where your data lives, backups, restore and recovery.
14. [Alerts reference](Alerts-Reference.md): every alert the dispatch checks can raise.

## Developer guide

- [Building](Building.md): toolchain, build scripts, tests, packaging, CI and releases.
- [Branches and releases](Branches-and-Releases.md): where features and corrections go, and how testers get a new beta.
- [Architecture](Architecture.md): layers, main classes and the rules the code follows.
- [Ideas](Ideas.md): everything we might do one day. Add yours.

## Screens at a glance

| Tab | Purpose |
|---|---|
| Operations Board | All missions as a list or as a week of the fleet, counters (alerts, maintenance due) and a summary of the selected mission, with what it [needs next](Missions-and-Lifecycle.md#the-next-step). |
| Missions | All missions with filters. Open, edit, duplicate, repeat or delete one with the buttons or a right-click. |
| Mission Briefing | The dispatch sheet, weather fetch, weather charts, status changes, post-flight entry, print and PDF. |
| Live Flight & WX Map | The flight in X-Plane on a map, with radar, forecast, METARs, parking stands, and the Weather Watch / plugin bar. |
| Airports Directory | Your airports, runways and X-Plane parking stands; online lookup and runway/parking import. |
| Fleet Registry | Aircraft, performance profiles, weight and balance, limits, maintenance programme. |
| Pilot Logbook | Completed flights per pilot with totals; CSV export. |
| Maintenance | Airframe totals and the state of every inspection. |
