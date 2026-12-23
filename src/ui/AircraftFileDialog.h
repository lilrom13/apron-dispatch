#pragma once

#include "app/DispatchController.h"
#include "services/AircraftFileEditing.h"

#include <QDialog>
#include <QHash>
#include <QJsonObject>

class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTableView;
class QTableWidget;
class QTimer;

namespace apron {

class AircraftFileTableModel;

// Makes and changes an aircraft file: its single values and its tables, where rows can be pasted from a spreadsheet.
class AircraftFileDialog : public QDialog {
    Q_OBJECT
public:
    // An empty path starts a new file. A file from outside of the aircraft files folders is the start of a new one.
    AircraftFileDialog(DispatchController* controller, const QString& path = {}, QWidget* parent = nullptr);
    ~AircraftFileDialog() override;

    static std::optional<QJsonObject> readFile(const QString& path, QString* errorOut);

    QJsonObject file() const;        // as it is on the screen
    QString problem() const { return m_problem; }
    void paste(const QString& text); // into the table that is shown

    void accept() override;
    void reject() override;

private:
    void showSection(int row);
    void check();
    void showProblem();
    void changed();
    void fillValues(const QJsonObject& file);
    void updateTitles();
    AircraftFileTableModel* shownTable() const;
    QString fileNameOf(const QString& aircraftName) const;

    DispatchController* m_controller;
    QString m_path;
    QJsonObject m_file; // as read: keeps what the editor does not know
    QByteArray m_saved;
    QString m_problem;
    QList<AircraftFileTableModel*> m_tables; // as aircraftFileTables()
    QListWidget* m_sections = nullptr;
    QStackedWidget* m_pages = nullptr;
    QTableWidget* m_values = nullptr;
    QLabel* m_hint = nullptr;
    QTableView* m_view = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_show = nullptr;
    QTimer* m_checkSoon = nullptr;
};

} // namespace apron
