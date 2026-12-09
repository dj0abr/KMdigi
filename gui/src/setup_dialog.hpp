#pragma once

#include "settings.hpp"

#include <QDialog>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QPushButton;
class QTabWidget;

namespace kmdigi {

class RigSetup;

struct SetupValues {
    QString captureKey;
    QString playbackKey;
    QString language;
    QString qrzApiKey;
    double latitude = 0;
    double longitude = 0;
    double altitudeM = 0;
    bool spectrumAveraging = false;
    RigSettings rig;
};

class SetupDialog final : public QDialog {
    Q_OBJECT

public:
    explicit SetupDialog(QWidget* parent);

    void showChoices(const SetupValues& values, bool canChangeAudio, bool canRefreshAudio);
    void setAudioAvailability(bool canChangeAudio, bool canRefreshAudio);
    void setDevices(const QStringList& capture, const QStringList& playback);
    QPushButton* refreshButton() const;
    SetupValues values() const;
    bool audioPageSelected() const;

private:
    struct Coordinate {
        QDoubleSpinBox* input;
        double original = 0;
        double displayed = 0;

        void load(double value);
        double value() const;
    };

    void updateDevices();

    QTabWidget* tabs_;
    QComboBox* capture_;
    QComboBox* playback_;
    QPushButton* refresh_;
    Coordinate latitude_;
    Coordinate longitude_;
    Coordinate altitude_;
    QComboBox* language_;
    QCheckBox* averaging_;
    QLineEdit* qrzApiKey_;
    RigSetup* rig_;
    QStringList captureNames_;
    QStringList playbackNames_;
};

} // namespace kmdigi
