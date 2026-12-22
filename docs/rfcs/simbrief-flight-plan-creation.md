# SimBrief Flight Plan Creation (RFC)

A pilot plans a mission in Apron Dispatch, presses **Plan in SimBrief**, and SimBrief opens with the mission already filled in: airports, alternate, aircraft, registration, departure time, route, cruise level, payload. The pilot generates the flight plan there, and Apron Dispatch takes the result back into the same mission. Nothing in it has been built yet.

## Scope and decisions

**Decided:**

- The work happens on the branch `feature/integrate-simbrief`, made from `main`.
- The import that exists today (**Mission → Import from SimBrief...**) stays as it is.

**Proposed, open to change:** everything else, in particular which way of opening SimBrief is used (see *Ways to create a plan*) and which fields are sent.

**Not part of this work:** filing with VATSIM or IVAO, sending the plan to the aircraft's FMS, downloading SimBrief's PDF, charts or maps, and SimBrief accounts kept inside the app.

## What exists today

`src/services/SimBriefImport.*` reads the latest flight plan of a pilot from SimBrief's fetch service (`xml.fetcher.php?userid=…` or `username=…`, `json=1`). It takes the airports, the alternate, the runways, the route and navlog, the cruise level, the departure time, the flight number, the registration and type, and the trip, block, zero-fuel and takeoff figures. `DispatchController::buildDraftMissionFromSimBrief` turns that into a **new** mission. The pilot ID comes from the crew list (`CrewMember::simbriefId`) or the default captain.

What is missing:

1. **Going the other way.** A mission planned in Apron Dispatch can't be sent to SimBrief. The pilot types everything again on simbrief.com.
2. **Updating an existing mission.** An import always starts a new mission. There is no way to take a SimBrief plan into the mission it was made for.
3. **The right plan.** The import takes the pilot's *latest* plan, whatever it is. Nothing checks that it belongs to the mission.

## Ways to create a plan

SimBrief offers two routes. What follows comes from the SimBrief pages on developers.navigraph.com (*Using the API*, *How it Works*, *Fetching OFP Data*), read on 21 Dec 2026.

### A. Prefilled SimBrief page in the browser (proposed)

Apron Dispatch opens the pilot's browser on SimBrief's dispatch page, with the mission's values in the address. The pilot checks the options, presses **Generate**, and comes back. Apron Dispatch then fetches the plan with the fetch service it already uses.

- No API key, no web server, no password in the app. The pilot signs in to SimBrief in their own browser.
- **Not documented** in the pages above, but it works (tried on 22 Dec 2026, see *Test of the dispatch page*). The address is `https://dispatch.simbrief.com/options/custom?orig=…&dest=…&type=…`, with the parameter names of the documented API (below).
- If SimBrief changes the page, only the address changes; the fetch back keeps working.

### B. The documented API (with a key)

SimBrief's API is made for **web sites**. A page holds a form (`sbapiform`) and SimBrief's script `simbrief.apiv1.js`. The server side runs SimBrief's `simbrief.apiv1.php` with an API key. SimBrief opens a small popup window, asks the pilot to sign in if needed, generates the plan and returns to the site.

- The key is given by SimBrief on request ("contact us", with a description of the site and its use).
- It is meant to stay on a server. Apron Dispatch is a desktop program, and its source is open: a key shipped in it would be public. *To check with SimBrief* before choosing this route.
- It would need a page served by Apron Dispatch's local web server (it has one for the tablet view) or a hosted page.
- Its one real advantage is `static_id`: a name the app gives the plan, so the plan can be fetched exactly, later, even after the pilot made other plans (`xml.fetcher.php?userid=…&static_id=…`).

**Proposal:** build **A**. Try whether the dispatch page accepts `static_id` too; if it does, A gets B's advantage without a key. Ask SimBrief for a key only if A turns out not to work.

## Test of the dispatch page

Tried on 22 Dec 2026 in the pilot's own Chrome, signed in to SimBrief, without pressing **Generate**. The built-in browser of the Claude app could not keep the Navigraph sign-in, so the page stayed on *Signed Out* there: the pilot's normal browser is the one to open.

Address:

```
https://dispatch.simbrief.com/options/custom?orig=LFML&dest=LFPO&altn=LFPG&type=A320&reg=FTEST&airline=AFR&fltnum=123&date=22DEC26&deph=12&depm=30&route=DCT&fl=FL350&pax=120&cargo=2.5&origrwy=31R&destrwy=06&units=KGS&static_id=APRONTEST1
```

| Parameter | Result |
| --- | --- |
| `airline`, `fltnum` | Kept: AFR 123 |
| `orig`, `dest`, `altn` | Kept: LFML, LFPO, LFPG |
| `date`, `deph`, `depm` | Kept: 22 Dec 2026, 12:30 |
| `type` | Kept: A320, with SimBrief's default profiles for it (climb, cost index, descent) |
| `origrwy`, `destrwy` | Kept: 31R, 06 |
| `fl` | Kept: FL350 |
| `pax` | Kept: 120 |
| `cargo` | Kept as 2500: the value is sent in **thousands** of the unit (2.5 → 2,500) |
| — | SimBrief worked out a scheduled block time itself (1:35); payload and zero-fuel weight stay on *auto* |
| `route` left out | SimBrief puts in its own recommended route (second test, without `route=DCT`) |
| `manualzfw` | Kept: 60 gives a zero-fuel weight of 60,000 kg (thousands of the unit, like cargo) |
| `units` | Kept: KGS, as the 60,000 kg shows |
| `manualzfw` with `cargo` | SimBrief warns before generating: with a custom ZFW it ignores the freight sent and changes it until the ZFW is reached. So both are never sent together (see *Fields sent*) |
| — | Payload stays on *auto*: SimBrief works it out from passengers, bags and cargo |
| `reg` | Not checked yet |
| `static_id` | Not checked yet: needs a generated plan, then `xml.fetcher.php?username=…&static_id=APRONTEST1` |

So route **A** works for every field that matters. The rest is checked while step 2 is built, and `static_id` once a test plan may be generated.

## Fields sent

From the mission to SimBrief's parameters (names as in the documented API, to be confirmed for A):

| SimBrief | From | Notes |
| --- | --- | --- |
| `orig`, `dest` | Departure and arrival airport ICAO | Required |
| `altn` | Alternate airport | When set |
| `type` | Aircraft ICAO type, or its SimBrief airframe ID | Required. A new optional field on the aircraft keeps the airframe ID (e.g. `123456_1582090020`), so SimBrief uses the pilot's own airframe with its weights |
| `reg` | Aircraft registration | |
| `fltnum` | Mission code, or the flight number of the airline | `airline` only when an airline ICAO code is added to the airline settings |
| `date`, `deph`, `depm` | Departure date and time (UTC) | |
| `route` | `proposedRoute.routeString` without the airports | Left out when the mission has no route: SimBrief then puts in its own recommended route (tested). Never `DCT` by default |
| `fl` | Planned cruise level | |
| `origrwy`, `destrwy` | Planned runways | Not sent when the runway is Auto or not a runway number |
| `pax`, `cargo` | Passenger count, cargo | Cargo in thousands of the unit sent with `units` (2.5 = 2,500). Cargo is left out when `manualzfw` is sent: SimBrief would ignore it and warn |
| `manualzfw` | Zero-fuel weight of the app's weight and balance | In thousands of the unit. Only when the mission has a full weight and balance, else left out (SimBrief's *auto*). It replaces the ZFW SimBrief would get from its own airframe, so the plan starts from the same weight as the briefing |
| `acdata` `paxwgt`, `bagwgt` | The app's weight per passenger and per bag | So SimBrief's payload (passengers, bags and cargo) comes out as the app's. Not tried yet |
| `cpt` | Captain's name | |
| `units` | `LBS` or `KGS`, as the app's settings | |
| `static_id` | The mission's id | Only if SimBrief accepts it (see above) |

Nothing else about the pilot is sent: no licence, no passengers' names, no notes. Values go only in the address that the pilot's browser opens, and only when they press the button.

## Taking the plan back

After **Plan in SimBrief**, the mission shows **Get the SimBrief plan**. It fetches the plan (by `static_id` when possible, else the latest), then:

1. **Checks it belongs to the mission:** same departure and arrival. A different pair is refused with a message naming both. A different date or aircraft gives a warning, not a refusal.
2. **Updates the mission**, not a new one: route and navlog, runways, cruise level, alternate, departure time. The SimBrief figures (ETE, trip, block, ZFW, TOW) go into the mission's notes, as the import does today. The app still makes its own fuel plan, and the briefing shows both.
3. **Can be undone**, like every other change to a mission.

A mission already **Briefed** or later loses its signature when the route changes, as with any other edit after sign-off.

## Where it goes in the code

| Part | Change |
| --- | --- |
| `domain` | `simBriefDispatchUrl(const Mission&, const Aircraft*, airports, settings)`: builds the address. No Qt network; easy to test |
| `domain/Models.h` | `Aircraft::simbriefAirframeId`, saved in `DataFileFormat` |
| `services/SimBriefImport` | `fetch` accepts a `static_id` |
| `app/DispatchController` | `planInSimBrief(missionId)`, `fetchSimBriefPlanForMission(missionId)`, `applySimBriefPlan(missionId, plan)` with the checks above and undo |
| `ui` | Button in the mission's briefing tab (under **More**) and in the mission menu. Airframe ID field in the aircraft dialog. Opens the address with `QDesktopServices::openUrl` |
| `tests` | Address built from a full mission and from a bare one, runway Auto left out, units; plan taken back into a mission, wrong airports refused; the sample in `tests/SimBriefSample.h` reused |
| `docs/wiki` | *Missions and Lifecycle*: new section next to *Starting from a SimBrief plan* |

## Steps

1. ~~**Try A by hand.**~~ Done: the dispatch page takes the fields (see *Test of the dispatch page*). Still to check: `reg`, a real route string from a mission, and `static_id` with one generated test plan.
2. ~~Build the address in `domain`, with tests.~~ Done: `domain/SimBriefLink`, tests in `tst_domain`. `fltnum`, `airline` and `acdata` are not sent yet: a mission code is not a flight number.
3. ~~Add the button and open the browser.~~ Done: briefing tab, **More → Plan in SimBrief...**.
4. ~~Take the plan back into the mission, with the checks, undo and tests.~~ Done: **More → Get the SimBrief Plan**, `applySimBriefPlanToMission`. It takes the latest plan; fetching by `static_id` waits for the test of `static_id`.
5. Add the airframe ID to aircraft.
6. Wiki and changelog.

## Open questions

- Does the dispatch page keep the other fields and `static_id`? Airports, flight, time, type, runways, level, passengers and cargo are kept.
- May an open-source desktop program use the API key route at all? Only matters if A fails.
- Should **Get the SimBrief plan** run by itself when the app regains focus after **Plan in SimBrief**, or only when pressed?
- Should SimBrief's fuel replace the app's own fuel plan when the pilot asks, or stay a comparison only?
