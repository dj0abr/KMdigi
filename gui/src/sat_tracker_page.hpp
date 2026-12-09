#pragma once

#include "udp_rxtx.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>
#include <QWidget>

#include <memory>

class QDoubleSpinBox;
class QLabel;
class QSettings;
class QTableWidget;

namespace kmdigi {

class SatTracker;

class SatTrackerPage final : public QWidget {
    Q_OBJECT

public:
    struct ObserverLocation {
        double latitude;
        double longitude;
        double altitudeM;
    };

    explicit SatTrackerPage(QSettings& settings, QWidget* parent = nullptr);
    ~SatTrackerPage() override;
    ObserverLocation observerLocation() const;
    void setObserverLocation(double latitude, double longitude, double altitudeM);
    void setObserverCoordinates(double latitude, double longitude);
    void publishMap();

signals:
    void mapChanged(const QString& name, const QJsonObject& map);
    void catalogChanged(const QJsonArray& satellites);
    void upcomingReceived(int request, const QJsonArray& satellites);

private:
    void openFilter();
    void saveConfiguration();
    void sendConfiguration();
    bool sendUpcoming(int request, const QJsonArray& ids);
    QJsonObject observerConfiguration() const;
    void receiveDatagrams();
    void updateCatalog(const QJsonArray& satellites);
    void updateSatelliteName();
    void updateTransponders();
    void updateReadings();
    QString statusText() const;
    QString passText(const QJsonObject& pass) const;

    QSettings& settings_;
    double latitude_;
    double longitude_;
    double altitudeM_;
    QLabel* satelliteName_;
    QDoubleSpinBox* minimumElevation_;
    QLabel* observerLocation_;
    QLabel* status_;
    QLabel* azimuth_;
    QLabel* elevation_;
    QLabel* range_;
    QLabel* rangeRate_;
    QLabel* dataAge_;
    QLabel* sampleTime_;
    QLabel* activePass_;
    QLabel* nextPass_;
    QTableWidget* transponderProfiles_;
    QLabel* transponderEmpty_;
    QTimer configureDelay_;
    UdpRxTx udp_;
    std::unique_ptr<SatTracker> tracker_;
    QJsonArray catalog_;
    QJsonObject state_;
    int satelliteId_;
    int upcomingSequence_ = 0;
    bool receivedCatalog_ = false;
    bool sendFailed_ = false;
};

} // namespace kmdigi
