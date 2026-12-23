#pragma once

#include "domain/AirportNotices.h"

#include <QDialog>
#include <QHash>
#include <QList>
#include <QStringList>

class QLabel;
class QTableWidget;

namespace apron {

// The notices (NOTAMs) of some airports: entered, or pasted from any website.
class NoticesDialog : public QDialog {
    Q_OBJECT
public:
    explicit NoticesDialog(const QList<Airport>& airports, QWidget* parent = nullptr);

    // Those of every airport of the window, by its code
    QHash<QString, QList<AirportNotice>> notices() const;
    // How many were added; those for other airports are left out and named in the line below the table
    int addPasted(const QString& text);

private:
    void addRow(const QString& icao, const AirportNotice& notice);
    void paste();
    void check();

    QStringList m_icaos;
    QTableWidget* m_table = nullptr;
    QLabel* m_info = nullptr;
};

} // namespace apron
