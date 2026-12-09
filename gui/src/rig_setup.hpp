#pragma once

#include "language.hpp"
#include "settings.hpp"

#include <QProcess>
#include <QTimer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;

namespace kmdigi {

class RigSetup final : public QWidget {
    Q_OBJECT

public:
    explicit RigSetup(QWidget* parent = nullptr);

    void load(const RigSettings& settings);
    RigSettings values() const;
    void loadModels();
    bool canApply();

protected:
    void showEvent(QShowEvent* event) override;

private:
    void refreshPorts();
    void modelStatus(const UiText& status);
    void readModels(int exitCode, QProcess::ExitStatus exitStatus);

    QCheckBox* enabled_;
    QCheckBox* ptt_;
    QLineEdit* executable_;
    QComboBox* model_;
    QComboBox* device_;
    QComboBox* baud_;
    QComboBox* mode_;
    QLineEdit* qo100Hz_;
    QLabel* status_;
    QProcess list_;
    QTimer timeout_;
    QString loadedProgram_;
    RigSettings loadedSettings_;
    int selectedModel_ = 0;
    UiText statusText_;
};

} // namespace kmdigi
