#pragma once

#include "domain/Models.h"
#include "services/AirportsApiClient.h"
#include <QDialog>
#include <QList>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace apron {

class AirportLookupDialog : public QDialog {
    Q_OBJECT
public:
    explicit AirportLookupDialog(QWidget* parent = nullptr);

    QList<Airport> selectedAirports() const;

private slots:
    void onContinentChanged();
    void onSearchClicked();
    void onPrevPage();
    void onNextPage();
    void onCountriesLoaded(const QList<CountryInfo>& countries);
    void onCountriesFailed(const QString& error);
    void onAirportsLoaded(const AirportSearchPage& page);
    void onAirportsFailed(const QString& error);
    void updateImportButton();

private:
    void runSearch(const QString& cursor = {});

    AirportsApiClient* m_api = nullptr;
    QComboBox* m_continent = nullptr;
    QComboBox* m_country = nullptr;
    QComboBox* m_type = nullptr;
    QLineEdit* m_code = nullptr;
    QLineEdit* m_name = nullptr;
    QPushButton* m_btnSearch = nullptr;

    QTableWidget* m_table = nullptr;
    QPushButton* m_btnPrev = nullptr;
    QPushButton* m_btnNext = nullptr;
    QPushButton* m_btnImport = nullptr;
    QLabel* m_status = nullptr;

    QList<Airport> m_results;
    QString m_nextCursor;
    QString m_prevCursor;
};

} // namespace apron
