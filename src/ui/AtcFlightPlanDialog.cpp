#include "AtcFlightPlanDialog.h"
#include "UiHelpers.h"
#include "app/DispatchController.h"
#include "app/Theme.h"
#include "domain/Language.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace apron {

AtcFlightPlanDialog::AtcFlightPlanDialog(DispatchController* controller, const QString& missionId, QWidget* parent)
    : QDialog(parent), m_controller(controller), m_missionId(missionId) {
    const auto mission = controller->findMission(missionId);
    setWindowTitle(tl("ATC Flight Plan") + (mission ? " - " + mission->missionCode : QString()));
    resize(680, 420);

    const AtcSettings usual = usualAtcSettings(mission ? controller->findAircraft(mission->aircraftId) : nullptr);
    auto* form = new QFormLayout;
    const auto field = [&](const QString& label, const QString& text, const QString& tip) {
        auto* e = new QLineEdit(text, this);
        e->setToolTip(tip);
        form->addRow(label, e);
        connect(e, &QLineEdit::textChanged, this, &AtcFlightPlanDialog::refresh);
        return e;
    };
    m_callsign = field(tl("Callsign:"), usual.callsign, tl("Up to 7 letters and digits: the registration, or the three letters of an airline and a number."));
    m_callsign->setMaxLength(10);
    m_equipment = field(tl("Equipment:"), usual.equipment,
                        tl("Radio and navigation, a slash, the transponder.\nS standard (VHF, VOR, ILS), D DME, F ADF, G GNSS, R RNAV (see PBN), W RVSM, Y 8.33 kHz\n"
                        "Transponder: C altitude, S Mode S, L with ADS-B"));
    m_pbn = field(tl("PBN:"), usual.pbn, tl("What R in the equipment means.\nB2 RNAV 5, D2 RNAV 1, O2 RNP 1, S1 RNP approach, all with GNSS"));
    m_remarks = field(tl("Remarks:"), {}, tl("For example: new pilot, text only"));

    m_text = new QPlainTextEdit(this);
    m_text->setObjectName("plan");
    m_text->setReadOnly(true);
    m_text->setFont(monoFont(10.0));
    m_facts = new QLabel(this);
    m_facts->setWordWrap(true);
    m_problems = new QLabel(this);
    m_problems->setWordWrap(true);
    m_problems->setStyleSheet(themed("color:#7a4f00;"));

    auto* copyButton = new QPushButton(tl("Copy"), this);
    auto* vatsim = new QPushButton(tl("Open in VATSIM"), this);
    vatsim->setToolTip(tl("Opens the page where VATSIM flight plans are filed, with this one filled in. You check it and file it there."));
    auto* ivao = new QPushButton(tl("Copy and Open IVAO"), this);
    ivao->setToolTip(tl("Copies the plan and opens the flight plan page of IVAO. Paste it where the page imports a flight plan."));
    auto* close = new QPushButton(tl("Close"), this);
    auto* buttons = new QHBoxLayout;
    for (QPushButton* b : {copyButton, vatsim, ivao}) buttons->addWidget(b);
    buttons->addStretch(1);
    buttons->addWidget(close);

    auto* root = new QVBoxLayout(this);
    root->addLayout(form);
    root->addWidget(m_text, 1);
    root->addWidget(m_facts);
    root->addWidget(m_problems);
    root->addLayout(buttons);

    connect(copyButton, &QPushButton::clicked, this, &AtcFlightPlanDialog::copy);
    connect(vatsim, &QPushButton::clicked, this, [this]() { open(vatsimPrefileUrl(m_plan)); });
    connect(ivao, &QPushButton::clicked, this, [this]() {
        copy();
        open(QUrl("https://fpl.ivao.aero"));
    });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    refresh();
}

void AtcFlightPlanDialog::refresh() {
    const auto mission = m_controller->findMission(m_missionId);
    if (!mission || !m_problems) return;
    m_plan = atcFlightPlan(*mission, m_controller->inputsFor(*mission), m_controller->computeMetrics(*mission),
                           {m_callsign->text(), m_equipment->text(), m_pbn->text()}, m_remarks->text());
    m_text->setPlainText(m_plan.text);
    QString facts = tl("Persons on board: %1.").arg(m_plan.persons);
    if (m_plan.enduranceMin > 0) facts += tl(" Fuel endurance: ") + formatDuration(m_plan.enduranceMin) + ".";
    m_facts->setText(facts + tl(" The networks ask for these next to the plan."));
    m_problems->setText(m_plan.problems.join(' '));
    m_problems->setVisible(!m_plan.problems.isEmpty());
}

void AtcFlightPlanDialog::keepSettings() {
    const auto mission = m_controller->findMission(m_missionId);
    const Aircraft* own = mission ? m_controller->findAircraft(mission->aircraftId) : nullptr;
    if (!own) return;
    Aircraft plain = *own;
    plain.atc = {};
    const AtcSettings usual = usualAtcSettings(&plain);
    const auto changed = [](const QLineEdit* e, const QString& standard) {
        const QString text = e->text().trimmed().toUpper();
        return text == standard ? QString() : text;
    };
    const AtcSettings now{changed(m_callsign, usual.callsign), changed(m_equipment, usual.equipment), changed(m_pbn, usual.pbn)};
    if (now.callsign == own->atc.callsign && now.equipment == own->atc.equipment && now.pbn == own->atc.pbn) return;
    plain.atc = now;
    m_controller->saveAircraft(plain);
}

void AtcFlightPlanDialog::copy() {
    keepSettings();
    QApplication::clipboard()->setText(m_plan.text);
}

void AtcFlightPlanDialog::open(const QUrl& url) {
    keepSettings();
    if (!QDesktopServices::openUrl(url)) {
        QMessageBox::warning(this, tl("ATC Flight Plan"), tl("The browser could not be opened. The address is:\n\n") + url.toString());
    }
}

} // namespace apron
