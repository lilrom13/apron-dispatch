# Runways

![Airports](../images/05-airports-directory.png)

## The runway database

The online airport lookup returns no runways, so Apron Dispatch uses the public-domain [OurAirports](https://ourairports.com/data/) runway list.

**This is automatic.** When an airport has no runways, Apron Dispatch downloads the list (about 4 MB) in the background and fills them in. It checks at startup, when you add, save or import an airport, when a Little Navmap plan brings a new one, and after restoring a backup. The status bar shows the progress. Airports that already have runways are never changed automatically, so your edits are safe. Without internet it tries again later. An airport the list does not know (a private strip) stays empty; the list is downloaded again for it at most every 30 days.

To refresh every airport, use the **Airports** menu (or **Runways** on the Airports Directory tab). This replaces runways you edited by hand:

- **Download Runways for Every Airport...**: downloads `runways.csv` (about 4 MB) and keeps a copy next to your data file (`ourairports-runways.csv`) for later.
- **Load Runways from File...**: uses a file you downloaded yourself.

Closed runways are kept but never used.

The **Runway** column of the directory shows the longest runway and the number of runways (`9843 (2)`). A value with an asterisk (`6500 *`) is a manually typed length because the airport has no runway data.

## Editing runways

**Edit...** on an airport shows its runways: both ends, length, width, surface, headings and closed flag. Add a runway by hand for a private strip that OurAirports does not have.

The same window has the **time zone** of the airport for the local times. Left empty, it comes from the country. In a country with several time zones the one that fits the longitude is taken, and the times say *ABOUT*: near a border, type the right one, for example `America/Chicago`.

![Airport dialog](../images/dialog-airport.png)

## Opening hours

Many airports close at night, and small ones at noon or at weekends. Type the hours in **Open** of the same window, in local time:

| You type | Meaning |
|---|---|
| `06:00-23:00` | the same every day; closed at night |
| `Mon-Fri 07:00-20:00, Sat 09:00-12:00 14:00-18:00` | closed on Sunday |
| `20:00-02:00` | over midnight |
| `SR-SS` | from sunrise to sunset |
| `H24` | always |

A mission that departs, arrives or would reach its alternate at another time gets the alert **AIRPORT NOT OPEN AT THAT TIME**, with the time it opens and, for the arrival, the earliest departure that fits. An arrival or departure less than half an hour before closing time gets a note. The hours are also in the briefing. Without hours nothing is checked: Apron Dispatch has no source for them.

## Airport parking stands

Apron Dispatch reads the ramp and gate parking stands (`1300` rows) from your X-Plane 12 scenery (`Custom Scenery/*/Earth nav data/apt.dat`, then `Global Scenery/Global Airports/Earth nav data/apt.dat`). An airport without stands gets them by itself, in the background: when you add it, when it comes with a flight plan or a lookup, and when the program starts. The status bar shows how many were added. Stands that an airport already has, such as your own, are not touched.

- **Import XP Parking** on the **Airports Directory** tab reads the stands of all airports in your directory again and replaces them, for example after installing new scenery.
- Inside an airport's **Edit...** dialog, **Import from X-Plane...** loads stands for that airport, and you can add or edit stands manually (name, type, latitude, longitude, heading).

The **radio frequencies** (ATIS, ground, tower, approach) come with the stands, and the **landing aids** (ILS and localizers with their frequency, identifier and course) from X-Plane's navigation data. The briefing and the *Plan* page of the tablet show them for the departure, the arrival with its planned runway, and the alternate. The airport's **Edit...** dialog lists them at the bottom.

Stands can be assigned as Departure/Arrival stands on the mission form, appear on the briefing and desktop/iPad maps, and are checked by the [X-Plane cockpit plugin](Cockpit-Plugin-and-Weather-Watch.md) and automatic end-of-mission detection.

## Notices (NOTAM)

**Notices...** in the *Airports Directory*, or *More → Airport Notices (NOTAM)...* on the briefing, lists what is out of service at the airports: a number, the times in UTC, what it closes, and the text.

- **Paste NOTAMs...** reads them from any website, one or many at once. It needs the usual form with `A)`, `B)`, `C)` and `E)`, or the American one that starts with `!`.
- A plan from SimBrief brings the NOTAMs of its airports along, when it has them. Newer ones replace those with the same number, and those that are over go.
- **Closes** is a runway (`07/25`), several (`07L/25R, 07R/25L`) or `AIRPORT`. A flight that leaves or arrives in that time is planned with another runway and gets an alert. An hour is added on both sides.
- The program fills it in only when the text is plain about it. A closure for some aircraft, or for some hours of the day, stays a text for you to judge, so read the notices.

The briefing and the tablet page list the notices in effect for the flight.

## How the planned runway is chosen

For departure and arrival, in this order:

1. The runway you chose in the mission (**Planned**).
2. The runway in the Little Navmap flight plan (**Flight plan**).
3. With known wind, paved runways first, the runway end with the most headwind (**Best wind**). Ties go to the longer runway.
4. Otherwise the longest paved runway (**Longest**).

A grass, gravel or other unpaved runway is only chosen for you when the airport has no paved one.

Automatic choices prefer runways at least as long as the aircraft's minimum runway length. For the arrival the *landing distance available* is used (length minus displaced threshold).

The briefing shows where each runway came from, for example `RWY 25 (BEST WIND)`.

## Wind components

For the chosen runway the briefing shows headwind or tailwind and crosswind with its side: `HW 12 / XW 7R`. Without weather the components show `N/A`.

## Limits and alerts

Each aircraft has a maximum crosswind and tailwind (**Fleet Registry → Edit → Limits & Maintenance**). When not set, 25 kt crosswind and 10 kt tailwind are used.

| Alert | When |
|---|---|
| SHORT DEP/ARR RUNWAY | The planned runway is shorter than the aircraft's minimum. |
| UNKNOWN DEP/ARR RUNWAY | The planned runway does not exist or is closed; another one is used. |
| NO RUNWAY DATA | The airport has no runway list; only the manual length is checked. |
| CROSSWIND / TAILWIND LIMIT | The wind (gusts included) on the planned runway exceeds the aircraft limit. |
| SHORT ALT RUNWAY | The alternate's longest runway is shorter than the aircraft's minimum. |
