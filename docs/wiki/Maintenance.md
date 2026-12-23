# Maintenance

![Maintenance](../images/08-maintenance.png)

## Airframe hours and cycles

Each aircraft has a **base** airframe time and cycle count (the values when you started tracking it). Every completed mission adds its flight time (block time when no takeoff/landing times were recorded) and its landings. The **Maintenance** tab shows the result per aircraft.

Set the base values in **Fleet Registry → Edit → Limits & Maintenance**.

## Inspection items

On the same page, add the maintenance programme. Each item has:

| Field | Meaning |
|---|---|
| Name | For example *Phase 1 Inspection*. |
| Interval hours / cycles / days | Any combination; 0 means not limited by that measure. |
| Last done at hours / cycles / date | When it was last performed. |
| Notes | Free text. |

An item is **due soon** within 10% of its interval (at most 10 hours, 10 cycles or 30 days) and **overdue** past it. The first limit reached counts.

## Technical log

What does not work on an aircraft goes into its **technical log**, at the bottom of the tab.

1. **Report a Defect...**, or write it under *New Defects* when you record the post-flight. After a hard landing (more than 600 ft/min) that field already holds the inspection.
2. A new defect keeps the aircraft **on the ground**: its missions get a **DEFECT NOT CLEARED** danger alert.
3. **Defer, Fix or Edit...** either closes it with the work that was done, or lets the aircraft fly on with it until a date, as a minimum equipment list does. The buttons *B (3 days)*, *C (10 days)* and *D (120 days)* set the usual repair intervals. Past the date the aircraft is on the ground again.
4. A deferred defect can have limits: a highest flight level, which is checked against the cruise of each mission, and a restriction in your own words.

The defects that are not fixed are on the briefing, in its text form and on the tablet. **Show fixed defects** lists the history. *Find a Flight* offers no flights to an aircraft that is on the ground.

## The Maintenance tab

- **Fleet Airframe Totals**: hours, cycles, tracked flights, number of overdue and due-soon items, and defects that are not fixed. Rows are coloured red (overdue), yellow (due soon) or green.
- **Maintenance Items**: the selected aircraft's items with state, what remains and when they were last done.
- **Mark Selected Item Done Now** sets the item's last-done values to the current hours, cycles and today's date.
- **Edit Items...** opens the aircraft dialog.

The tab title shows the number of items due and of defects that keep an aircraft on the ground (`Maintenance [1 DUE]`) and the Operations Board shows the same count.

## Alerts

Missions using an aircraft with an overdue item get a **MAINTENANCE OVERDUE** danger alert; due-soon items give a warning. An item that falls due during the mission is a danger alert as well; the hours and landings of the planned flights before it are counted, without drafts. Both appear on the briefing and the operations board.
