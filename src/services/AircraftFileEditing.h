#pragma once

#include "AircraftTypeFile.h"

#include <QByteArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>

// What the editor of aircraft files needs: the single values and tables that a file can have, cells as text, and what is
// pasted from a spreadsheet.

namespace apron {

struct AircraftFileValue {
    QString section; // empty = at the top of the file
    QString name;
    QString label;
    AircraftFileCell kind = AircraftFileCell::Number;
    bool list = false; // several texts, with commas
    bool needed = false;
};
const QList<AircraftFileValue>& aircraftFileValues();

QString titleOfTable(const QString& section); // "Takeoff limits"
QString hintOfTable(const QString& section);

// "true" is shown as "yes". Null is empty.
QString cellText(const QJsonValue& value);
// What cannot be read stays a text: the check of the file then names the row and the column.
QJsonValue cellValue(const QString& text, AircraftFileCell kind);

struct PastedCells {
    QStringList columns; // from a first row with their names, else empty
    QList<QStringList> rows;
    QString problem;
};
// Rows of a spreadsheet, or with commas or semicolons between the cells
PastedCells readPastedCells(const QString& text, const AircraftFileTable& table);

// One row of a table in a line. What the editor does not know is kept.
QByteArray aircraftFileText(const QJsonObject& file);

} // namespace apron
