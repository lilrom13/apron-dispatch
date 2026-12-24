#include "DefectDialog.h"
#include "app/Theme.h"
#include "domain/TechnicalLog.h"
#include "domain/Language.h"

#include <QCheckBox>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace apron {

namespace {
QDate dateOr(const QString& iso, const QDate& fallback) {
    const QDate d = QDate::fromString(iso, Qt::ISODate);
    return d.isValid() ? d : fallback;
}

QDateEdit* makeDateEdit(const QDate& value, QWidget* parent) {
    auto* e = new QDateEdit(value, parent);
    e->setDisplayFormat("yyyy-MM-dd");
    e->setCalendarPopup(true);
    return e;
}
} // namespace

DefectDialog::DefectDialog(const Defect& defect, const QString& tailNumber, const QDate& today, QWidget* parent)
    : QDialog(parent), m_defect(defect), m_today(today) {
    setWindowTitle(tl("Technical Log - %1").arg(tailNumber));
    resize(520, 380);
    const QDate reported = dateOr(defect.reportedOn, today);

    auto* form = new QFormLayout;
    form->addRow(tl("Reported:"), new QLabel(reported.toString(Qt::ISODate) + (defect.missionCode.isEmpty() ? QString() : tl(" after ") + defect.missionCode), this));
    m_text = new QPlainTextEdit(defect.text, this);
    m_text->setPlaceholderText(tl("What does not work, for example: Weather radar inoperative"));
    m_text->setFixedHeight(56);
    form->addRow(tl("Defect *:"), m_text);

    m_deferred = new QCheckBox(tl("Fly on with it until"), this);
    m_deferred->setChecked(!defect.deferredTo.isEmpty());
    m_deferredTo = makeDateEdit(dateOr(defect.deferredTo, reported.addDays(kRepairIntervals[1].days)), this);
    auto* until = new QHBoxLayout;
    until->addWidget(m_deferred);
    until->addWidget(m_deferredTo);
    for (const RepairInterval& r : kRepairIntervals) {
        auto* b = new QPushButton(tl(r.name), this);
        b->setAutoDefault(false);
        b->setToolTip(tl("The usual repair interval of this category in a minimum equipment list"));
        connect(b, &QPushButton::clicked, this, [this, reported, days = r.days]() {
            m_deferred->setChecked(true);
            m_deferredTo->setDate(reported.addDays(days));
        });
        until->addWidget(b);
    }
    until->addStretch();
    form->addRow(tl("Deferred:"), until);
    m_maxFlightLevel = new QSpinBox(this);
    m_maxFlightLevel->setRange(0, 600);
    m_maxFlightLevel->setSingleStep(10);
    m_maxFlightLevel->setPrefix("FL");
    m_maxFlightLevel->setSpecialValueText(tl("No limit"));
    m_maxFlightLevel->setValue(defect.maxFlightLevel);
    form->addRow(tl("Not above:"), m_maxFlightLevel);
    m_restriction = new QLineEdit(defect.restriction, this);
    m_restriction->setPlaceholderText(tl("For example: No flight into forecast storms"));
    form->addRow(tl("Restriction:"), m_restriction);

    m_fixed = new QCheckBox(tl("Fixed on"), this);
    m_fixed->setChecked(!defect.fixedOn.isEmpty());
    m_fixedOn = makeDateEdit(dateOr(defect.fixedOn, today), this);
    auto* fixed = new QHBoxLayout;
    fixed->addWidget(m_fixed);
    fixed->addWidget(m_fixedOn);
    fixed->addStretch();
    form->addRow(tl("Repair:"), fixed);
    m_work = new QLineEdit(defect.work, this);
    m_work->setPlaceholderText(tl("For example: Radar transceiver replaced"));
    form->addRow(tl("Work done:"), m_work);

    m_state = new QLabel(this);
    m_state->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        if (m_text->toPlainText().trimmed().isEmpty()) {
            QMessageBox::information(this, tl("Technical Log"), tl("Describe the defect."));
            return;
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* root = new QVBoxLayout(this);
    root->addLayout(form);
    root->addWidget(m_state);
    root->addStretch();
    root->addWidget(buttons);

    for (auto* box : {m_deferred, m_fixed}) connect(box, &QCheckBox::toggled, this, &DefectDialog::showState);
    connect(m_deferredTo, &QDateEdit::dateChanged, this, &DefectDialog::showState);
    showState();
}

Defect DefectDialog::defect() const {
    Defect d = m_defect;
    d.text = m_text->toPlainText().simplified();
    d.deferredTo = m_deferred->isChecked() ? m_deferredTo->date().toString(Qt::ISODate) : QString();
    d.maxFlightLevel = m_maxFlightLevel->value();
    d.restriction = m_restriction->text().trimmed();
    d.fixedOn = m_fixed->isChecked() ? m_fixedOn->date().toString(Qt::ISODate) : QString();
    d.work = m_work->text().trimmed();
    return d;
}

void DefectDialog::showState() {
    m_deferredTo->setEnabled(m_deferred->isChecked());
    m_fixedOn->setEnabled(m_fixed->isChecked());
    m_work->setEnabled(m_fixed->isChecked());
    const DefectState state = defectState(defect(), m_today);
    m_state->setText(state == DefectState::Fixed      ? tl("The aircraft can fly.")
                     : state == DefectState::Deferred ? tl("The aircraft can fly. The defect and its limits are on every briefing.")
                                                      : tl("The aircraft stays on the ground: its missions get a danger alert until this is fixed or deferred."));
    m_state->setStyleSheet(themed(isOnTheGround(state) ? "color:#900000; font-weight:bold;" : "color:#0a246a;"));
}

} // namespace apron
