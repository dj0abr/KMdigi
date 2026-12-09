#pragma once

#include <QDialog>
#include <QJsonArray>
#include <QSet>
#include <QTimer>

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QSettings;
class QTableWidget;

namespace kmdigi {

struct SatelliteFilters;

class SatFilterDialog final : public QDialog {
    Q_OBJECT

public:
    explicit SatFilterDialog(QSettings& settings, QWidget* parent = nullptr);

    void setCatalog(const QJsonArray& catalog);
    void setCurrentSatellite(int id);
    void setUpcomingResult(const QJsonArray& ids);
    void setUpcomingFailed();
    int selectedSatellite() const;

    void accept() override;

signals:
    void upcomingRequested(const QJsonArray& ids);

private:
    enum class UpcomingState { Pending, Ready, Failed };

    SatelliteFilters filters() const;
    void saveFilters();
    void setUpcomingActive(bool active);
    void requestUpcoming(bool keepResults = false);
    void updateResults();
    void updateCount();

    QSettings& settings_;
    QPushButton* upcoming_;
    QFrame* filterPanel_;
    QLineEdit* name_;
    QCheckBox* radio_;
    QCheckBox* telemetry_;
    QLineEdit* mode_;
    QComboBox* downlink_;
    QComboBox* uplink_;
    QComboBox* beacon_;
    QLabel* count_;
    QTableWidget* results_;
    QPushButton* choose_;
    QJsonArray catalog_;
    QSet<int> upcomingIds_;
    QTimer upcomingRefresh_;
    UpcomingState upcomingState_ = UpcomingState::Ready;
    int currentSatellite_ = 0;
};

} // namespace kmdigi
