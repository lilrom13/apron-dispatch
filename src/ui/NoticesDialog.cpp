#include "NoticesDialog.h"
#include "UiHelpers.h"
#include "domain/Language.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace apron {

namespace {
enum Column { ColAirport, ColNumber, ColFrom, ColUntil, ColCloses, ColText, ColCount };
}

NoticesDialog::NoticesDialog(const QList<Airport>& airports, QWidget* parent) : QDialog(parent) {
    for (const Airport& a : airports) m_icaos << a.icao;
    m_icaos.removeDuplicates();
    setWindowTitle(tl("Airport Notices (NOTAM) - ") + m_icaos.join(", "));
    resize(980, 420);
    auto* root = new QVBoxLayout(this);
    auto* hint = new QLabel(tl("What a notice closes is left out of the planning of the flights at that time: a runway such as 09/27, or AIRPORT. "
                            "Times are UTC, as 2026-12-25 18:00; leave them empty for no limit."), this);
    hint->setWordWrap(true);
    root->addWidget(hint);
    m_table = makeRecordTable(this, {tl("Airport"), tl("Number"), tl("From (UTC)"), tl("Until (UTC)"), tl("Closes"), tl("Text")});
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setWordWrap(true);
    root->addWidget(m_table, 1);
    m_info = new QLabel(this);
    m_info->setWordWrap(true);
    root->addWidget(m_info);
    for (const Airport& a : airports) {
        for (const AirportNotice& n : a.notices) addRow(a.icao, n);
    }
    m_table->resizeColumnsToContents();
    m_table->resizeRowsToContents();

    auto* row = new QHBoxLayout;
    auto* btnPaste = new QPushButton(tl("Paste NOTAMs..."), this);
    auto* btnAdd = new QPushButton(tl("Add"), this);
    auto* btnRemove = new QPushButton(tl("Remove"), this);
    for (QPushButton* b : {btnPaste, btnAdd, btnRemove}) {
        b->setAutoDefault(false);
        row->addWidget(b);
    }
    row->addStretch();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    row->addWidget(buttons);
    root->addLayout(row);
    connect(btnPaste, &QPushButton::clicked, this, &NoticesDialog::paste);
    connect(btnAdd, &QPushButton::clicked, this, [this]() {
        addRow(m_icaos.value(0), {});
        const int last = m_table->rowCount() - 1;
        m_table->setCurrentCell(last, ColText);
        m_table->editItem(m_table->item(last, ColText));
    });
    connect(btnRemove, &QPushButton::clicked, this, [this]() {
        QList<int> rows;
        for (const QModelIndex& i : m_table->selectionModel()->selectedRows()) rows << i.row();
        std::sort(rows.begin(), rows.end(), std::greater<>());
        for (int r : rows) m_table->removeRow(r);
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &NoticesDialog::check);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void NoticesDialog::addRow(const QString& icao, const AirportNotice& n) {
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    const QStringList cells{icao, n.number, QString(n.fromUtc).replace('T', ' '), QString(n.untilUtc).replace('T', ' '), n.closes, n.text};
    for (int c = 0; c < ColCount; ++c) m_table->setItem(row, c, new QTableWidgetItem(cells[c]));
}

QHash<QString, QList<AirportNotice>> NoticesDialog::notices() const {
    QHash<QString, QList<AirportNotice>> out;
    for (const QString& icao : m_icaos) out[icao] = {};
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const auto text = [&](int c) { return m_table->item(r, c) ? m_table->item(r, c)->text().simplified() : QString(); };
        AirportNotice n;
        n.number = text(ColNumber).toUpper();
        n.fromUtc = noticeTime(text(ColFrom));
        n.untilUtc = noticeTime(text(ColUntil));
        n.closes = text(ColCloses).toUpper();
        n.text = text(ColText);
        const QString icao = text(ColAirport).toUpper();
        if (out.contains(icao) && !(n.text.isEmpty() && n.closes.isEmpty())) out[icao] << n;
    }
    return out;
}

int NoticesDialog::addPasted(const QString& text) {
    const QList<NoticeOf> all = parseNotams(text);
    const auto known = notices();
    int added = 0;
    QStringList others;
    for (const NoticeOf& n : all) {
        if (!m_icaos.contains(n.icao)) {
            others << n.icao;
            continue;
        }
        const QList<AirportNotice> there = known.value(n.icao);
        if (std::any_of(there.cbegin(), there.cend(), [&](const AirportNotice& k) { return !k.number.isEmpty() && k.number == n.notice.number; })) continue;
        addRow(n.icao, n.notice);
        ++added;
    }
    others.removeDuplicates();
    m_table->resizeColumnsToContents();
    m_table->resizeRowsToContents();
    QString info = all.isEmpty() ? tl("No NOTAM found in the text. It needs the lines A), B), C) and E).")
                                 : tl("%1 of %2 added.").arg(added).arg(all.size());
    if (!others.isEmpty()) info += tl(" Not of these airports: ") + others.join(", ") + ".";
    m_info->setText(info);
    return added;
}

void NoticesDialog::paste() {
    bool ok = false;
    const QString text = QInputDialog::getMultiLineText(this, tl("Paste NOTAMs"), tl("One or many, in the usual form with A), B), C) and E):"), {}, &ok);
    if (ok && !text.trimmed().isEmpty()) addPasted(text);
}

void NoticesDialog::check() {
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const auto text = [&](int c) { return m_table->item(r, c) ? m_table->item(r, c)->text().simplified() : QString(); };
        QString wrong;
        if (!m_icaos.contains(text(ColAirport).toUpper())) wrong = tl("The airport is one of ") + m_icaos.join(", ") + ".";
        for (int c : {ColFrom, ColUntil}) {
            if (!text(c).isEmpty() && noticeTime(text(c)).isEmpty()) wrong = tl("\"%1\" is no time. Write it as 2026-12-25 18:00.").arg(text(c));
        }
        if (wrong.isEmpty()) continue;
        m_table->selectRow(r);
        QMessageBox::warning(this, tl("Airport Notices"), tl("Line %1: %2").arg(r + 1).arg(wrong));
        return;
    }
    accept();
}

} // namespace apron
