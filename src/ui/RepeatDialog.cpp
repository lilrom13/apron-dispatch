#include "RepeatDialog.h"
#include "domain/AviationCalc.h"
#include "domain/Language.h"

#include <QCheckBox>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>

namespace apron {

RepeatDialog::RepeatDialog(const DispatchController* controller, const QString& missionId, QWidget* parent)
    : QDialog(parent), m_controller(controller), m_missionId(missionId) {
    const Mission mission = controller->findMission(missionId).value_or(Mission{});
    const QDateTime departure = parseUtcDateTime(mission.departureDateTimeUtc);
    const QDate flown = departure.isValid() ? departure.date() : QDateTime::currentDateTimeUtc().date();
    setWindowTitle(tl("Repeat ") + mission.missionCode);
    setMinimumWidth(480);

    auto* form = new QFormLayout;
    const Airport* dep = controller->findAirport(mission.departureAirportId);
    const Airport* arr = controller->findAirport(mission.arrivalAirportId);
    form->addRow(tl("Flight:"), new QLabel(QString("%1 - %2, %3").arg(dep ? dep->icao : "----", arr ? arr->icao : "----",
                                                                 departure.isValid() ? departure.toString("HH:mm") + "Z" : tl("no departure time")), this));
    auto* days = new QHBoxLayout;
    for (int day = 1; day <= 7; ++day) {
        auto* box = new QCheckBox(textLocale().dayName(day, QLocale::ShortFormat), this);
        box->setChecked(day == flown.dayOfWeek());
        connect(box, &QCheckBox::toggled, this, &RepeatDialog::refresh);
        days->addWidget(box);
        m_weekdays << box;
    }
    days->addStretch();
    form->addRow(tl("On:"), days);
    const auto dateEdit = [this](const QDate& value) {
        auto* e = new QDateEdit(value, this);
        e->setDisplayFormat("yyyy-MM-dd");
        e->setCalendarPopup(true);
        connect(e, &QDateEdit::dateChanged, this, &RepeatDialog::refresh);
        return e;
    };
    const QDate start = std::max(flown, QDateTime::currentDateTimeUtc().date()).addDays(1);
    m_from = dateEdit(start);
    m_to = dateEdit(start.addDays(4 * 7 - 1));
    form->addRow(tl("From:", "date"), m_from);
    form->addRow(tl("Until:"), m_to);
    const auto& all = controller->data().missions;
    const auto legs = std::count_if(all.cbegin(), all.cend(), [&](const Mission& m) { return tripKey(m) == tripKey(mission); });
    m_wholeTrip = new QCheckBox(tl("The whole trip, %1 legs").arg(legs), this);
    m_wholeTrip->setVisible(legs > 1);
    m_wholeTrip->setChecked(legs > 1);
    m_passengers = new QCheckBox(tl("With the same passengers"), this);
    form->addRow(QString(), m_wholeTrip);
    form->addRow(QString(), m_passengers);

    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    m_summary->setMinimumHeight(60);
    m_summary->setAlignment(Qt::AlignTop);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_create = buttons->addButton(tl("Create"), QDialogButtonBox::AcceptRole);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_wholeTrip, &QCheckBox::toggled, this, &RepeatDialog::refresh);

    auto* root = new QVBoxLayout(this);
    root->addLayout(form);
    root->addWidget(m_summary, 1);
    root->addWidget(buttons);
    refresh();
}

RepeatRequest RepeatDialog::request() const {
    RepeatRequest r;
    r.missionId = m_missionId;
    r.wholeTrip = m_wholeTrip->isChecked();
    for (int i = 0; i < m_weekdays.size(); ++i) if (m_weekdays[i]->isChecked()) r.weekdays.insert(i + 1);
    r.from = m_from->date();
    r.to = m_to->date();
    r.withPassengers = m_passengers->isChecked();
    return r;
}

void RepeatDialog::refresh() {
    const QList<QList<Mission>> plan = m_controller->planRepeats(request());
    qsizetype missions = 0;
    QStringList dates;
    constexpr int kListed = 12;
    for (const QList<Mission>& flights : plan) {
        missions += flights.size();
        if (dates.size() < kListed) dates << textLocale().toString(parseUtcDateTime(flights.first().departureDateTimeUtc).date(), "ddd d MMM");
    }
    m_create->setEnabled(missions > 0);
    m_create->setText(missions > 0 ? tl("Create %1 Mission(s)").arg(missions) : tl("Create"));
    m_summary->setText(plan.isEmpty() ? tl("No days, or the flights are planned already.")
                                      : dates.join(", ") + (plan.size() > kListed ? tl(" and %1 more").arg(plan.size() - kListed) : QString()) +
                                            tl(". Same time (UTC), aircraft, crew and route; the weather comes with each flight."));
}

} // namespace apron
