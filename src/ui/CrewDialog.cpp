#include "CrewDialog.h"
#include "UiHelpers.h"
#include "app/Theme.h"
#include "domain/Language.h"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QTableWidget>
#include <QVBoxLayout>

namespace apron {

namespace {
QString clock(const QDateTime& t) { return textLocale().toString(t.toUTC(), "d MMM HH:mm") + "Z"; }
QString dateText(const QDate& d) { return d.isValid() ? d.toString(Qt::ISODate) : QString("--"); }
}

CrewDialog::CrewDialog(const QList<CrewStatusRow>& pilots, const CrewLimits& limits, const QDateTime& now, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tl("Crew Overview"));
    resize(1240, 420);
    auto* table = makeRecordTable(this, {tl("PILOT"), "ATTENTION", tl("POSITION"), tl("IS AT"), tl("LAST FLIGHT"), tl("RESTED FROM"), tl("NEXT FLIGHT"), tl("7 DAYS"), tl("28 DAYS"), tl("LANDINGS"), tl("CURRENT UNTIL"),
                                         "LICENCE", tl("MEDICAL")});
    table->setRowCount(static_cast<int>(pilots.size()));
    for (int row = 0; row < pilots.size(); ++row) {
        const PilotStatus& s = pilots[row].status;
        const QString hours28 = limits.maxFlightHours28Days > 0 ? tl("%1 of %2h").arg(formatDuration(s.minutes28Days)).arg(limits.maxFlightHours28Days)
                                                                : formatDuration(s.minutes28Days);
        const QStringList cells{pilots[row].name, s.attention.isEmpty() ? QString("--") : s.attention.join("; "), pilots[row].position.isEmpty() ? tl("not in the crew list") : tl(pilots[row].position),
                                s.inFlight ? tl("flying ") + s.lastCode : s.lastIcao.isEmpty() ? QString("--") : s.lastIcao,
                                s.lastEnd.isValid() ? s.lastCode + ", " + clock(s.lastEnd) : QString("--"),
                                !s.restedFrom.isValid() || s.restedFrom <= now ? tl("now") : clock(s.restedFrom),
                                s.nextFrom.isValid() ? s.nextCode + ", " + clock(s.nextFrom) : QString("--"),
                                formatDuration(s.minutes7Days), hours28,
                                tl("%1, %2 at night").arg(s.landings).arg(s.nightLandings), dateText(s.currentUntil), dateText(s.licence), dateText(s.medical)};
        for (int column = 0; column < cells.size(); ++column) {
            auto* item = new QTableWidgetItem(cells[column]);
            if (!s.attention.isEmpty()) item->setForeground(ink(QColor(s.grounded ? "#a80000" : "#7a4f00")));
            table->setItem(row, column, item);
        }
    }
    table->resizeColumnsToContents();
    table->horizontalHeader()->setStretchLastSection(true);

    auto* note = new QLabel(tl("Hours and landings come from the logbook and, for flights that are not recorded, from the plan. LANDINGS are those of the last 90 days; "
                            "a captain with passengers needs three. RESTED FROM is the earliest departure after a full rest. All times are UTC."), this);
    note->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* root = new QVBoxLayout(this);
    root->addWidget(table, 1);
    root->addWidget(note);
    root->addWidget(buttons);
}

} // namespace apron
