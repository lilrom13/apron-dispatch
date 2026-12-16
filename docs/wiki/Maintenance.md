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

## The Maintenance tab

- **Fleet Airframe Totals**: hours, cycles, tracked flights, number of overdue and due-soon items. Rows are coloured red (overdue), yellow (due soon) or green.
- **Maintenance Items**: the selected aircraft's items with state, what remains and when they were last done.
- **Mark Selected Item Done Now** sets the item's last-done values to the current hours, cycles and today's date.
- **Edit Items...** opens the aircraft dialog.

The tab title shows the number of items due (`Maintenance [1 DUE]`) and the Operations Board shows the same count.

## Alerts

Missions using an aircraft with an overdue item get a **MAINTENANCE OVERDUE** danger alert; due-soon items give a warning. An item that falls due during the mission is a danger alert as well; the hours and landings of the planned flights before it are counted, without drafts. Both appear on the briefing and the operations board.
