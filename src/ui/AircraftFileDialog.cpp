#include "AircraftFileDialog.h"
#include "app/Theme.h"
#include "UiHelpers.h"
#include "domain/Language.h"

#include <QAbstractTableModel>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QStackedWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace apron {

// The cells as they were typed. Only their check says what is a number.
class AircraftFileTableModel : public QAbstractTableModel {
public:
    AircraftFileTableModel(const AircraftFileTable& table, QObject* parent) : QAbstractTableModel(parent), m_table(table) {}

    const AircraftFileTable& table() const { return m_table; }
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : static_cast<int>(m_rows.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : static_cast<int>(m_table.columns.size()); }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid()) return {};
        if (role == Qt::DisplayRole || role == Qt::EditRole) return m_rows[index.row()][index.column()];
        if (role == Qt::TextAlignmentRole) {
            const bool number = m_table.columns[index.column()].kind == AircraftFileCell::Number;
            return QVariant::fromValue(Qt::Alignment((number ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter));
        }
        return {};
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation == Qt::Vertical) return role == Qt::DisplayRole ? QVariant(section + 1) : QVariant();
        const AircraftFileColumn& c = m_table.columns[section];
        if (role == Qt::DisplayRole) return c.name + (c.needed ? " *" : "");
        if (role == Qt::ToolTipRole) {
            const QString kind = c.kind == AircraftFileCell::Flag ? tl("yes or no") : c.kind == AircraftFileCell::Text ? tl("a text") : tl("a number");
            return QString("%1: %2%3%4").arg(c.name, kind, c.needed ? "" : tl(", optional"), c.mayBeEmpty ? tl(", empty where the chart has no figure") : "");
        }
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex& index) const override { return QAbstractTableModel::flags(index) | Qt::ItemIsEditable; }
    bool setData(const QModelIndex& index, const QVariant& value, int role) override {
        if (!index.isValid() || role != Qt::EditRole) return false;
        m_rows[index.row()][index.column()] = value.toString().trimmed();
        emit dataChanged(index, index);
        return true;
    }

    void setRows(const QList<QStringList>& rows) {
        beginResetModel();
        m_rows = rows;
        endResetModel();
    }
    const QList<QStringList>& rows() const { return m_rows; }

    void addRow(int at) { // like the one above it: most of its conditions are the same
        beginInsertRows({}, at, at);
        m_rows.insert(at, at > 0 ? m_rows[at - 1] : QStringList(m_table.columns.size()));
        endInsertRows();
    }
    void removeRowsAt(QList<int> which) {
        std::sort(which.begin(), which.end());
        beginResetModel();
        for (auto it = which.crbegin(); it != which.crend(); ++it) m_rows.removeAt(*it);
        endResetModel();
    }
    // Over the cells from there on, with new rows below the last one
    void writeFrom(int row, int column, const QList<QStringList>& cells) {
        beginResetModel();
        for (int r = 0; r < cells.size(); ++r) {
            if (row + r >= m_rows.size()) m_rows.append(QStringList(m_table.columns.size()));
            for (int c = 0; c < cells[r].size() && column + c < m_table.columns.size(); ++c) m_rows[row + r][column + c] = cells[r][c];
        }
        endResetModel();
    }

    void read(const QJsonObject& section) {
        QList<int> to;
        for (const QJsonValue& name : section.value("columns").toArray()) to << columnOf(name.toString());
        QList<QStringList> rows;
        for (const QJsonValue& row : section.value("rows").toArray()) {
            QStringList cells(m_table.columns.size());
            const QJsonArray values = row.toArray();
            for (int i = 0; i < std::min(values.size(), to.size()); ++i) {
                if (to[i] >= 0) cells[to[i]] = cellText(values[i]);
            }
            rows << cells;
        }
        setRows(rows);
    }
    // An optional column without a value is left out
    void write(QJsonObject& section) const {
        QList<int> used;
        QJsonArray names, rows;
        for (int c = 0; c < m_table.columns.size(); ++c) {
            const auto filled = [c](const QStringList& r) { return !r[c].isEmpty(); };
            if (m_table.columns[c].needed || std::any_of(m_rows.cbegin(), m_rows.cend(), filled)) {
                used << c;
                names << m_table.columns[c].name;
            }
        }
        for (const QStringList& r : m_rows) {
            QJsonArray values;
            for (const int c : used) values << cellValue(r[c], m_table.columns[c].kind);
            rows << values;
        }
        section.insert("columns", names);
        section.insert("rows", rows);
    }
    int columnOf(const QString& name) const {
        for (int i = 0; i < m_table.columns.size(); ++i) {
            if (m_table.columns[i].name == name) return i;
        }
        return -1;
    }

private:
    const AircraftFileTable m_table;
    QList<QStringList> m_rows;
};

namespace {
constexpr int kValueColumn = 1;
constexpr auto kFormat = "apron-aircraft-type";

QStringList choicesOf(const AircraftFileValue& v) {
    if (v.name == "category") return QStringList{""} + aircraftCategoryList();
    if (v.name == "fuelType") return {"", "jet", "avgas"};
    return {};
}
} // namespace

std::optional<QJsonObject> AircraftFileDialog::readFile(const QString& path, QString* errorOut) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *errorOut = f.errorString();
        return std::nullopt;
    }
    const QByteArray json = f.readAll();
    QJsonParseError error;
    const QJsonObject file = QJsonDocument::fromJson(json, &error).object();
    if (error.error != QJsonParseError::NoError) {
        *errorOut = tl("Line %1: %2.").arg(json.left(error.offset).count('\n') + 1).arg(error.errorString());
        return std::nullopt;
    }
    if (file.value("format").toString() != kFormat) {
        *errorOut = tl("This is not an aircraft file.");
        return std::nullopt;
    }
    return file;
}

AircraftFileDialog::AircraftFileDialog(DispatchController* controller, const QString& path, QWidget* parent)
    : QDialog(parent), m_controller(controller) {
    if (!path.isEmpty()) {
        QString error;
        m_file = readFile(path, &error).value_or(QJsonObject{});
        // Only a file that the program reads is changed where it is
        if (QFileInfo(controller->aircraftFileTarget(path)) == QFileInfo(path)) m_path = QFileInfo(path).absoluteFilePath();
    }
    m_file.insert("format", kFormat);
    m_file.insert("formatVersion", 1);
    resize(1120, 720);

    m_sections = new QListWidget(this);
    m_sections->setObjectName("sections");
    m_sections->setFixedWidth(language() == Language::French ? 290 : 200);
    m_sections->addItem(tl("Type, weights, fuel, limits"));

    m_values = new QTableWidget(static_cast<int>(aircraftFileValues().size()), 2, this);
    m_values->setObjectName("values");
    m_values->setHorizontalHeaderLabels({tl("WHAT (* = NEEDED)"), tl("VALUE")});
    m_values->verticalHeader()->hide();
    m_values->setColumnWidth(0, 330);
    m_values->horizontalHeader()->setStretchLastSection(true);

    m_hint = new QLabel(this);
    m_hint->setWordWrap(true);
    m_view = new QTableView(this);
    m_view->setObjectName("cells");
    m_view->verticalHeader()->setDefaultSectionSize(20);
    auto* pasteRows = new QPushButton(tl("Paste"), this);
    pasteRows->setToolTip(tl("Rows from a spreadsheet, Ctrl+V. With the names of the columns in the first row they can be in any order."));
    auto* copyTable = new QPushButton(tl("Copy Table"), this);
    copyTable->setToolTip(tl("The whole table with its column names, to be changed in a spreadsheet and pasted back"));
    auto* add = new QPushButton(tl("Add Row"), this);
    add->setToolTip(tl("Below the selected row, as a copy of it"));
    auto* remove = new QPushButton(tl("Remove Rows"), this);
    auto* bar = new QHBoxLayout;
    for (QPushButton* b : {pasteRows, copyTable, add, remove}) {
        b->setAutoDefault(false);
        bar->addWidget(b);
    }
    bar->addStretch();
    auto* tablePage = new QWidget(this);
    auto* tableLayout = new QVBoxLayout(tablePage);
    tableLayout->setContentsMargins(0, 0, 0, 0);
    tableLayout->addWidget(m_hint);
    tableLayout->addWidget(m_view, 1);
    tableLayout->addLayout(bar);

    m_pages = new QStackedWidget(this);
    m_pages->addWidget(m_values);
    m_pages->addWidget(tablePage);

    m_status = new QLabel(this);
    m_status->setObjectName("status");
    m_status->setWordWrap(true);
    m_show = new QPushButton(tl("Show"), this);
    m_show->setAutoDefault(false);
    auto* save = new QPushButton(tl("Save"), this);
    save->setDefault(true);
    auto* cancel = new QPushButton(tl("Cancel"), this);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(m_status, 1);
    bottom->addWidget(m_show);
    bottom->addWidget(save);
    bottom->addWidget(cancel);

    auto* middle = new QHBoxLayout;
    middle->addWidget(m_sections);
    middle->addWidget(m_pages, 1);
    auto* root = new QVBoxLayout(this);
    root->addLayout(middle, 1);
    root->addLayout(bottom);

    m_checkSoon = new QTimer(this);
    m_checkSoon->setSingleShot(true);
    m_checkSoon->setInterval(400);
    connect(m_checkSoon, &QTimer::timeout, this, &AircraftFileDialog::check);

    fillValues(m_file);
    for (const AircraftFileTable& t : aircraftFileTables()) {
        auto* model = new AircraftFileTableModel(t, this);
        model->read(m_file.value(t.section).toObject());
        connect(model, &QAbstractItemModel::dataChanged, this, &AircraftFileDialog::changed);
        connect(model, &QAbstractItemModel::modelReset, this, &AircraftFileDialog::changed);
        connect(model, &QAbstractItemModel::rowsInserted, this, &AircraftFileDialog::changed);
        m_tables << model;
        m_sections->addItem(titleOfTable(t.section));
    }
    connect(m_values, &QTableWidget::itemChanged, this, &AircraftFileDialog::changed);
    connect(m_sections, &QListWidget::currentRowChanged, this, &AircraftFileDialog::showSection);
    connect(pasteRows, &QPushButton::clicked, this, [this]() { paste(QApplication::clipboard()->text()); });
    connect(new QShortcut(QKeySequence::Paste, m_view, nullptr, nullptr, Qt::WidgetShortcut), &QShortcut::activated, pasteRows, &QPushButton::click);
    connect(copyTable, &QPushButton::clicked, this, [this]() {
        const AircraftFileTableModel* t = shownTable();
        QStringList names, lines;
        for (const AircraftFileColumn& c : t->table().columns) names << c.name;
        lines << names.join('\t');
        for (const QStringList& r : t->rows()) lines << r.join('\t');
        QApplication::clipboard()->setText(lines.join('\n') + '\n');
    });
    connect(add, &QPushButton::clicked, this, [this]() {
        AircraftFileTableModel* t = shownTable();
        const int at = m_view->currentIndex().isValid() ? m_view->currentIndex().row() + 1 : t->rowCount();
        t->addRow(at);
        m_view->setCurrentIndex(t->index(at, std::max(0, m_view->currentIndex().column())));
    });
    connect(remove, &QPushButton::clicked, this, [this]() {
        QSet<int> rows;
        for (const QModelIndex& i : m_view->selectionModel()->selectedIndexes()) rows.insert(i.row());
        if (!rows.isEmpty()) shownTable()->removeRowsAt(rows.values());
    });
    connect(m_show, &QPushButton::clicked, this, &AircraftFileDialog::showProblem);
    connect(save, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    m_saved = aircraftFileText(file());
    m_sections->setCurrentRow(0);
    check();
}

AircraftFileDialog::~AircraftFileDialog() = default;

void AircraftFileDialog::fillValues(const QJsonObject& file) {
    const auto& all = aircraftFileValues();
    for (int row = 0; row < all.size(); ++row) {
        const AircraftFileValue& v = all[row];
        auto* what = new QTableWidgetItem(v.label + (v.needed ? " *" : ""));
        what->setFlags(Qt::ItemIsEnabled);
        what->setToolTip(v.section.isEmpty() ? v.name : v.section + tl(": ") + v.name);
        m_values->setItem(row, 0, what);

        const QJsonValue value = v.section.isEmpty() ? file.value(v.name) : file.value(v.section).toObject().value(v.name);
        QStringList texts;
        if (value.isArray()) {
            for (const QJsonValue& t : value.toArray()) texts << t.toString();
        } else {
            texts << cellText(value);
        }
        if (const QStringList choices = choicesOf(v); !choices.isEmpty()) {
            auto* box = new QComboBox(m_values);
            addChoices(box, choices);
            if (box->findData(texts.first()) < 0) box->addItem(texts.first(), texts.first());
            selectChoice(box, texts.first());
            connect(box, &QComboBox::currentTextChanged, this, &AircraftFileDialog::changed);
            m_values->setCellWidget(row, kValueColumn, box);
        } else {
            m_values->setItem(row, kValueColumn, new QTableWidgetItem(texts.join(", ")));
        }
    }
}

QJsonObject AircraftFileDialog::file() const {
    QJsonObject out = m_file;
    const auto& all = aircraftFileValues();
    for (int row = 0; row < all.size(); ++row) {
        const AircraftFileValue& v = all[row];
        const auto* box = qobject_cast<QComboBox*>(m_values->cellWidget(row, kValueColumn));
        const QTableWidgetItem* item = m_values->item(row, kValueColumn);
        const QString text = box ? box->currentData().toString() : item ? item->text() : QString();
        QJsonValue value = cellValue(text, v.kind);
        if (v.list && !value.isNull()) {
            QJsonArray list;
            for (const QString& t : text.split(',')) {
                if (!t.trimmed().isEmpty()) list << t.trimmed();
            }
            value = list;
        }
        QJsonObject section = v.section.isEmpty() ? out : out.value(v.section).toObject();
        if (value.isNull()) section.remove(v.name);
        else section.insert(v.name, value);
        if (v.section.isEmpty()) out = section;
        else if (section.isEmpty()) out.remove(v.section);
        else out.insert(v.section, section);
    }
    for (const AircraftFileTableModel* t : m_tables) {
        QJsonObject section = out.value(t->table().section).toObject();
        if (t->rowCount() > 0) {
            t->write(section);
            out.insert(t->table().section, section);
        } else {
            section.remove("columns");
            section.remove("rows");
            if (section.isEmpty()) out.remove(t->table().section);
            else out.insert(t->table().section, section);
        }
    }
    return out;
}

AircraftFileTableModel* AircraftFileDialog::shownTable() const {
    const int row = m_sections->currentRow() - 1;
    return row >= 0 && row < m_tables.size() ? m_tables[row] : nullptr;
}

void AircraftFileDialog::showSection(int row) {
    m_pages->setCurrentIndex(row > 0 ? 1 : 0);
    AircraftFileTableModel* t = shownTable();
    if (!t) return;
    m_view->setModel(t);
    for (int c = 0; c < t->columnCount(); ++c) m_view->setColumnWidth(c, std::max(70, m_view->horizontalHeader()->sectionSizeHint(c) + 8));
    m_hint->setText(hintOfTable(t->table().section));
}

void AircraftFileDialog::changed() { m_checkSoon->start(); }

void AircraftFileDialog::updateTitles() {
    for (int i = 0; i < m_tables.size(); ++i) {
        const int rows = m_tables[i]->rowCount();
        m_sections->item(i + 1)->setText(titleOfTable(m_tables[i]->table().section) + (rows > 0 ? QString(" (%1)").arg(rows) : QString()));
    }
    const QString name = m_file.value("name").toString();
    setWindowTitle(m_path.isEmpty() ? tl("New Aircraft File") : tl("Aircraft File ") + QFileInfo(m_path).fileName() + (name.isEmpty() ? "" : " - " + name));
}

void AircraftFileDialog::check() {
    m_checkSoon->stop();
    m_problem.clear();
    const auto tables = readAircraftType(aircraftFileText(file()), &m_problem);
    m_status->setText(tables ? tl("The file is in order: %1 for %2.").arg(tables->name, tables->icaoTypes.join(", ")) : tl("NOT COMPLETE: ") + m_problem);
    m_status->setStyleSheet(themed(tables ? "color:#006400;" : "color:#a00000; font-weight:bold;"));
    static const QRegularExpression place("^(\\w+), row (\\d+)");
    m_show->setVisible(place.match(m_problem).hasMatch());
    updateTitles();
}

// "takeoff, row 12: v1 is ..."
void AircraftFileDialog::showProblem() {
    static const QRegularExpression place("^(\\w+), row (\\d+)(?:: (\\w+))?");
    const auto found = place.match(m_problem);
    for (int i = 0; i < m_tables.size(); ++i) {
        if (m_tables[i]->table().section != found.captured(1)) continue;
        m_sections->setCurrentRow(i + 1);
        m_view->setCurrentIndex(m_tables[i]->index(found.captured(2).toInt() - 1, std::max(0, m_tables[i]->columnOf(found.captured(3)))));
        m_view->setFocus();
    }
}

void AircraftFileDialog::paste(const QString& text) {
    AircraftFileTableModel* t = shownTable();
    if (!t) return;
    const PastedCells pasted = readPastedCells(text, t->table());
    if (!pasted.problem.isEmpty()) {
        QMessageBox::warning(this, tl("Paste"), pasted.problem);
        return;
    }
    if (pasted.columns.isEmpty()) {
        const QModelIndex at = m_view->currentIndex();
        t->writeFrom(at.isValid() ? at.row() : t->rowCount(), at.isValid() ? at.column() : 0, pasted.rows);
        return;
    }
    QList<QStringList> rows;
    for (const QStringList& cells : pasted.rows) {
        QStringList row(t->table().columns.size());
        for (int i = 0; i < std::min(cells.size(), pasted.columns.size()); ++i) {
            if (const int to = t->columnOf(pasted.columns[i]); to >= 0) row[to] = cells[i];
        }
        rows << row;
    }
    if (t->rowCount() > 0) {
        QMessageBox ask(QMessageBox::Question, tl("Paste"), tl("The table has %1 rows. Replace them with the %2 pasted ones?").arg(t->rowCount()).arg(rows.size()),
                        QMessageBox::Cancel, this);
        QPushButton* replace = ask.addButton(tl("Replace"), QMessageBox::AcceptRole);
        QPushButton* append = ask.addButton(tl("Add Below"), QMessageBox::ActionRole);
        ask.exec();
        if (ask.clickedButton() == append) rows = t->rows() + rows;
        else if (ask.clickedButton() != replace) return;
    }
    t->setRows(rows);
}

QString AircraftFileDialog::fileNameOf(const QString& aircraftName) const {
    QString name = aircraftName.simplified();
    static const QRegularExpression notAllowed("[\\\\/:*?\"<>|]");
    name.replace(notAllowed, "-");
    while (name.endsWith('.')) name.chop(1);
    return name;
}

void AircraftFileDialog::accept() {
    check();
    const QJsonObject now = file();
    if (!m_problem.isEmpty() &&
        QMessageBox::question(this, tl("Save Aircraft File"), tl("The file is not complete:\n\n%1\n\nSave it all the same? It is not used until that is put right.").arg(m_problem)) !=
            QMessageBox::Yes) {
        return;
    }
    QString path = m_path;
    if (path.isEmpty()) {
        const QString name = fileNameOf(now.value("name").toString());
        if (name.isEmpty()) {
            QMessageBox::warning(this, tl("Save Aircraft File"), tl("Enter a name first: the file is named after it."));
            m_sections->setCurrentRow(0);
            return;
        }
        path = m_controller->aircraftFileTarget(m_controller->aircraftFilesFolder() + "/" + name + ".json");
        if (QFileInfo::exists(path) &&
            QMessageBox::question(this, tl("Save Aircraft File"), tl("There is already an aircraft file named %1. Replace it?").arg(QFileInfo(path).fileName())) != QMessageBox::Yes) {
            return;
        }
    }
    QString error;
    if (!m_controller->saveAircraftFile(path, aircraftFileText(now), &error)) {
        QMessageBox::warning(this, tl("Aircraft File Not Saved"), error);
        return;
    }
    QDialog::accept();
}

void AircraftFileDialog::reject() {
    if (aircraftFileText(file()) != m_saved &&
        QMessageBox::question(this, tl("Aircraft File"), tl("Close without saving the changes?")) != QMessageBox::Yes) {
        return;
    }
    QDialog::reject();
}

} // namespace apron
