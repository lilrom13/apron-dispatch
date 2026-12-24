#include "PostFlightDialog.h"
#include "app/Theme.h"
#include "domain/AviationCalc.h"
#include "domain/PostFlight.h"
#include "domain/Language.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimeZone>
#include <QVBoxLayout>
#include <algorithm>

namespace apron {

namespace {
constexpr const char* kTimeFormat = "yyyy-MM-ddTHH:mm";

QDateTimeEdit* makeUtcEdit(QWidget* parent, const QDateTime& value) {
    auto* e = new QDateTimeEdit(parent);
    e->setTimeZone(QTimeZone::UTC);
    e->setDisplayFormat("yyyy-MM-dd HH:mm 'Z'");
    e->setCalendarPopup(true);
    e->setDateTime(value);
    return e;
}

QDateTime utcOr(const QString& iso, const QDateTime& fallback) {
    const QDateTime dt = parseUtcDateTime(iso);
    return dt.isValid() ? dt : fallback;
}
} // namespace

PostFlightDialog::PostFlightDialog(const Mission& mission, const QList<Airport>& airports, int plannedRampFuelLbs, int plannedTripFuelLbs,
                                   QWidget* parent)
    : QDialog(parent), m_mission(mission), m_plannedTripFuelLbs(plannedTripFuelLbs) {
    setWindowTitle(tl("Post-Flight Record - %1").arg(mission.missionCode));
    resize(560, 520);

    const PostFlightRecord& prev = mission.postFlight;
    QDateTime etd = parseUtcDateTime(mission.departureDateTimeUtc);
    if (!etd.isValid()) etd = QDateTime::currentDateTimeUtc();
    const int ete = mission.estimatedFlightMinutes.value_or(60);

    auto* root = new QVBoxLayout(this);

    auto* timesBox = new QGroupBox(tl("Actual Times (UTC)"), this);
    auto* tg = new QGridLayout(timesBox);
    m_offBlock = makeUtcEdit(timesBox, utcOr(prev.offBlockUtc, etd));
    m_takeoff = makeUtcEdit(timesBox, utcOr(prev.takeoffUtc, etd.addSecs(10 * 60)));
    m_landing = makeUtcEdit(timesBox, utcOr(prev.landingUtc, etd.addSecs((10 + ete) * 60)));
    m_onBlock = makeUtcEdit(timesBox, utcOr(prev.onBlockUtc, etd.addSecs((15 + ete) * 60)));
    m_hasAirborne = new QCheckBox(tl("Record takeoff / landing times"), timesBox);
    m_hasAirborne->setChecked(!prev.recorded || !prev.takeoffUtc.isEmpty());
    tg->addWidget(new QLabel(tl("Off-Block:"), timesBox), 0, 0);
    tg->addWidget(m_offBlock, 0, 1);
    tg->addWidget(new QLabel(tl("On-Block:"), timesBox), 0, 2);
    tg->addWidget(m_onBlock, 0, 3);
    tg->addWidget(m_hasAirborne, 1, 0, 1, 4);
    tg->addWidget(new QLabel(tl("Takeoff:"), timesBox), 2, 0);
    tg->addWidget(m_takeoff, 2, 1);
    tg->addWidget(new QLabel(tl("Landing:"), timesBox), 2, 2);
    tg->addWidget(m_landing, 2, 3);
    root->addWidget(timesBox);

    auto* fuelBox = new QGroupBox(tl("Fuel && Landings"), this);
    auto* ff = new QFormLayout(fuelBox);
    m_fuelOut = new QSpinBox(fuelBox);
    m_fuelOut->setRange(0, 100000);
    m_fuelOut->setSingleStep(50);
    m_fuelOut->setSuffix(" " + weightUnitName());
    m_fuelBefore = prev.recorded ? std::pair(prev.fuelOutLbs, prev.fuelInLbs) : std::pair(plannedRampFuelLbs, std::max(0, plannedRampFuelLbs - plannedTripFuelLbs));
    m_fuelOut->setValue(shownWeight(m_fuelBefore.first));
    m_fuelIn = new QSpinBox(fuelBox);
    m_fuelIn->setRange(0, 100000);
    m_fuelIn->setSingleStep(50);
    m_fuelIn->setSuffix(" " + weightUnitName());
    m_fuelIn->setValue(shownWeight(m_fuelBefore.second));
    m_landings = new QSpinBox(fuelBox);
    m_landings->setRange(1, 50);
    m_landings->setValue(prev.recorded ? std::max(1, prev.landings) : 1);
    ff->addRow(tl("Fuel at Off-Block (out):"), m_fuelOut);
    ff->addRow(tl("Fuel at On-Block (in):"), m_fuelIn);
    ff->addRow(tl("Landings:"), m_landings);
    m_landedAt = new QComboBox(fuelBox);
    m_landedAt->setToolTip(tl("Another airport than planned: a diversion, or a return to the departure. The aircraft is then at that airport."));
    const auto add = [this, &mission](const Airport& a) {
        const QString role = a.id == mission.arrivalAirportId ? tl(" (planned)") : a.id == mission.alternateAirportId ? tl(" (alternate)")
                           : a.id == mission.departureAirportId ? tl(" (returned to departure)") : QString();
        m_landedAt->addItem(a.icao + role + "  " + a.name, a.id);
    };
    const QStringList first{mission.arrivalAirportId, mission.alternateAirportId, mission.departureAirportId};
    for (const QString& id : first) {
        const auto it = std::find_if(airports.cbegin(), airports.cend(), [&id](const Airport& a) { return a.id == id; });
        if (it != airports.cend() && m_landedAt->findData(id) < 0) add(*it);
    }
    for (const Airport& a : airports) {
        if (!first.contains(a.id)) add(a);
    }
    m_landedAt->setCurrentIndex(std::max(0, m_landedAt->findData(endAirportId(mission))));
    ff->addRow(tl("Landed at:"), m_landedAt);
    root->addWidget(fuelBox);

    auto* crewBox = new QGroupBox(tl("Crew Flown"), this);
    auto* cf = new QFormLayout(crewBox);
    m_pic = new QLineEdit(prev.recorded ? prev.actualPic : mission.captainName, crewBox);
    m_sic = new QLineEdit(prev.recorded ? prev.actualSic : mission.firstOfficerName, crewBox);
    m_remarks = new QPlainTextEdit(prev.remarks, crewBox);
    m_remarks->setFixedHeight(60);
    cf->addRow(tl("PIC *:"), m_pic);
    cf->addRow(tl("SIC:"), m_sic);
    cf->addRow(tl("Remarks:"), m_remarks);
    m_defects = new QPlainTextEdit(crewBox);
    m_defects->setFixedHeight(44);
    m_defects->setPlaceholderText(tl("What does not work, one per line. The aircraft stays on the ground until it is fixed or deferred on the Maintenance tab."));
    cf->addRow(tl("New Defects:"), m_defects);
    root->addWidget(crewBox);

    m_summary = new QLabel(this);
    m_summary->setFrameStyle(QFrame::Panel | QFrame::Sunken);
    m_summary->setWordWrap(true);
    m_summary->setStyleSheet(themed("background:#ffffff; font-family:'Courier New',monospace; padding:4px 6px;"));
    root->addWidget(m_summary);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Save)->setText(tl("Save && Complete Flight"));
    connect(buttons, &QDialogButtonBox::accepted, this, &PostFlightDialog::onAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    auto syncAirborne = [this]() {
        m_takeoff->setEnabled(m_hasAirborne->isChecked());
        m_landing->setEnabled(m_hasAirborne->isChecked());
        updateSummary();
    };
    connect(m_hasAirborne, &QCheckBox::toggled, this, syncAirborne);
    for (auto* e : {m_offBlock, m_takeoff, m_landing, m_onBlock}) {
        connect(e, &QDateTimeEdit::dateTimeChanged, this, &PostFlightDialog::updateSummary);
    }
    connect(m_fuelOut, &QSpinBox::valueChanged, this, &PostFlightDialog::updateSummary);
    connect(m_fuelIn, &QSpinBox::valueChanged, this, &PostFlightDialog::updateSummary);
    syncAirborne();
}

PostFlightRecord PostFlightDialog::record() const {
    PostFlightRecord r;
    r.recorded = true;
    r.offBlockUtc = m_offBlock->dateTime().toUTC().toString(kTimeFormat);
    r.onBlockUtc = m_onBlock->dateTime().toUTC().toString(kTimeFormat);
    if (m_hasAirborne->isChecked()) {
        r.takeoffUtc = m_takeoff->dateTime().toUTC().toString(kTimeFormat);
        r.landingUtc = m_landing->dateTime().toUTC().toString(kTimeFormat);
    }
    r.fuelOutLbs = enteredWeight(m_fuelOut->value(), m_fuelBefore.first);
    r.fuelInLbs = enteredWeight(m_fuelIn->value(), m_fuelBefore.second);
    r.landings = m_landings->value();
    if (const QString at = m_landedAt->currentData().toString(); at != m_mission.arrivalAirportId) r.landedAirportId = at;
    r.actualPic = m_pic->text().trimmed();
    r.actualSic = m_sic->text().trimmed();
    r.remarks = m_remarks->toPlainText().trimmed();
    return r;
}

void PostFlightDialog::suggestDefect(const QString& text) { m_defects->setPlainText(text); }

QStringList PostFlightDialog::defects() const {
    QStringList out;
    for (const QString& line : m_defects->toPlainText().split('\n')) {
        if (const QString text = line.simplified(); !text.isEmpty()) out << text;
    }
    return out;
}

void PostFlightDialog::updateSummary() {
    const PostFlightRecord r = record();
    const auto block = blockMinutes(r);
    const auto air = airborneMinutes(r);
    const int used = fuelUsedLbs(r);
    QString text = tl("BLOCK %1  |  FLIGHT %2  |  FUEL USED %3").arg(block ? formatDuration(*block) : QString("--")).arg(air ? formatDuration(*air) : QString("--")).arg(weightText(used));
    if (m_plannedTripFuelLbs > 0) {
        const int diff = used - m_plannedTripFuelLbs;
        text += tl(" (plan trip %1, %2)").arg(weightText(m_plannedTripFuelLbs), signedWeight(diff));
    }
    const QStringList problems = validatePostFlight(r);
    if (!problems.isEmpty()) text += "\n" + problems.join("\n");
    m_summary->setText(text);
    m_summary->setStyleSheet(themed(QString("background:#ffffff; font-family:'Courier New',monospace; padding:4px 6px; color:%1;")
                                 .arg(problems.isEmpty() ? "#0a246a" : "#900000")));
}

void PostFlightDialog::onAccept() {
    const QStringList problems = validatePostFlight(record());
    if (!problems.isEmpty()) {
        QMessageBox::warning(this, tl("Post-Flight Record"), problems.join("\n"));
        return;
    }
    accept();
}

} // namespace apron
