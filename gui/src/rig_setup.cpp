#include "rig_setup.hpp"
#include "rig_control.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>

#ifdef Q_OS_WIN
#include <QtCore/qt_windows.h>

#include <vector>
#endif

namespace kmdigi {
namespace {

QStringList serialPorts()
{
    QStringList ports;
#ifdef Q_OS_WIN
    std::vector<wchar_t> names(4096);
    while (!QueryDosDeviceW(nullptr, names.data(), static_cast<DWORD>(names.size()))) {
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return ports;
        names.resize(names.size() * 2);
    }
    static const QRegularExpression portName(QStringLiteral("^COM[0-9]+$"),
                                              QRegularExpression::CaseInsensitiveOption);
    for (const wchar_t* name = names.data(); *name;) {
        const auto device = QString::fromWCharArray(name);
        if (portName.match(device).hasMatch()) ports.append(device.toUpper());
        name += device.size() + 1;
    }
#elif defined(Q_OS_LINUX)
    const QDir dev(QStringLiteral("/dev"));
    const auto devices = dev.entryInfoList({QStringLiteral("ttyUSB*"), QStringLiteral("ttyACM*")},
                                           QDir::Files | QDir::System);
    static const QRegularExpression portName(QStringLiteral("^tty(?:USB|ACM)[0-9]+$"));
    for (const auto& device : devices) {
        if (device.exists() && portName.match(device.fileName()).hasMatch()) {
            ports.append(device.absoluteFilePath());
        }
    }
#endif
    ports.sort();
    return ports;
}

} // namespace

RigSetup::RigSetup(QWidget* parent)
    : QWidget(parent), enabled_(new QCheckBox), ptt_(new QCheckBox),
      executable_(new QLineEdit), model_(new QComboBox),
      device_(new QComboBox), baud_(new QComboBox), mode_(new QComboBox), qo100Hz_(new QLineEdit),
      status_(new QLabel)
{
    enabled_->setObjectName(QStringLiteral("setupRigEnabled"));
    ptt_->setObjectName(QStringLiteral("setupRigPtt"));
    ptt_->setEnabled(false);
    connect(enabled_, &QCheckBox::toggled, ptt_, &QCheckBox::setEnabled);
    executable_->setObjectName(QStringLiteral("setupRigExecutable"));
    model_->setObjectName(QStringLiteral("setupRigModel"));
    device_->setObjectName(QStringLiteral("setupRigDevice"));
    baud_->setObjectName(QStringLiteral("setupRigBaud"));
    mode_->setObjectName(QStringLiteral("setupRigMode"));
    qo100Hz_->setObjectName(QStringLiteral("setupRigQo100Hz"));
    status_->setObjectName(QStringLiteral("setupRigListStatus"));
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    executable_->setPlaceholderText(rigctldProgram({}));
    device_->setEditable(true);
    device_->setInsertPolicy(QComboBox::NoInsert);
    device_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    device_->setMinimumContentsLength(16);
    model_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    model_->setMinimumContentsLength(22);
    qo100Hz_->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[0-9]{0,15}")), qo100Hz_));

    auto* layout = new QFormLayout(this);
    layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->addRow(enabled_);
    auto* browse = new QPushButton;
    auto* refresh = new QPushButton;
    auto* refreshPortsButton = new QPushButton;
    refreshPortsButton->setObjectName(QStringLiteral("setupRigRefreshPorts"));
    refreshPortsButton->setAutoDefault(false);
    connect(refreshPortsButton, &QPushButton::clicked, this, &RigSetup::refreshPorts);
    const auto addRow = [layout](QWidget* field, QPushButton* button = nullptr) {
        auto* label = new QLabel;
        label->setBuddy(field);
        if (!button) {
            layout->addRow(label, field);
        } else {
            auto* row = new QHBoxLayout;
            row->addWidget(field, 1);
            row->addWidget(button);
            layout->addRow(label, row);
        }
        return label;
    };
    auto* pathLabel = addRow(executable_, browse);
    auto* modelLabel = addRow(model_, refresh);
    auto* deviceLabel = addRow(device_, refreshPortsButton);
    auto* baudLabel = addRow(baud_);
    auto* modeLabel = addRow(mode_);
    auto* qo100Label = addRow(qo100Hz_);
    layout->addRow(ptt_);
    layout->addRow(status_);

    model_->addItem(QString{}, 0);
    baud_->addItem(QString{}, 0);
    for (const int speed : {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600}) {
        baud_->addItem(QString::number(speed), speed);
    }
    mode_->addItem(QString{}, true);
    mode_->addItem(QStringLiteral("USB"), false);
    refresh->setObjectName(QStringLiteral("setupRigRefresh"));
    refresh->setAutoDefault(false);
    browse->setAutoDefault(false);

    connect(browse, &QPushButton::clicked, this, [this] {
        const auto path = QFileDialog::getOpenFileName(this, tr("rigctld auswählen"), executable_->text());
        if (!path.isEmpty()) {
            executable_->setText(path);
            loadModels();
        }
    });
    connect(refresh, &QPushButton::clicked, this, [this] {
        loadedProgram_.clear();
        loadModels();
    });
    connect(&list_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, &RigSetup::readModels);
    connect(&list_, &QProcess::errorOccurred, this, [this, refresh](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        timeout_.stop();
        refresh->setEnabled(true);
        modelStatus([detail = list_.errorString()] { return tr("rigctld konnte nicht gestartet werden (%1).").arg(detail); });
    });
    connect(&list_, &QProcess::stateChanged, refresh, [refresh](QProcess::ProcessState state) {
        refresh->setEnabled(state == QProcess::NotRunning);
    });
    timeout_.setSingleShot(true);
    connect(&timeout_, &QTimer::timeout, &list_, &QProcess::kill);
    connect(model_, qOverload<int>(&QComboBox::activated), this, [this] {
        selectedModel_ = model_->currentData().toInt();
    });

    retranslateOnLanguageChange(this, [=, this] {
        enabled_->setText(tr("Transceiversteuerung aktivieren"));
        ptt_->setText(tr("PTT über CAT"));
        pathLabel->setText(tr("rigctld-Programm"));
        browse->setText(tr("Durchsuchen …"));
        modelLabel->setText(tr("Transceivermodell"));
        refresh->setText(tr("Liste laden"));
        deviceLabel->setText(tr("Geräteanschluss"));
        device_->lineEdit()->setPlaceholderText(tr("Port auswählen oder eingeben"));
        refreshPortsButton->setText(tr("Ports aktualisieren"));
        device_->setToolTip(tr("Serieller Port oder, bei Netzwerkgeräten, Adresse:Port."));
        baudLabel->setText(tr("Baudrate"));
        modeLabel->setText(tr("CAT-Betriebsart für FT4/FT8"));
        qo100Label->setText(tr("QO-100 CAT-Frequenz (Hz)"));
        qo100Hz_->setPlaceholderText(tr("Optional, Frequenz am Funkgerät"));
        model_->setItemText(0, tr("Modell auswählen"));
        baud_->setItemText(0, tr("Gerätestandard"));
        mode_->setItemText(0, tr("USB-D / DATA-U (PKTUSB)"));
        status_->setText(statusText_ ? statusText_() : QString{});
    });
}

void RigSetup::load(const RigSettings& settings)
{
    loadedSettings_ = settings;
    selectedModel_ = settings.model;
    enabled_->setChecked(settings.enabled);
    ptt_->setChecked(settings.catPtt);
    executable_->setText(settings.executable);
    device_->setEditText(settings.device);
    baud_->setCurrentIndex(qMax(0, baud_->findData(settings.baud)));
    mode_->setCurrentIndex(settings.dataMode ? 0 : 1);
    qo100Hz_->setText(settings.qo100Hz > 0 ? QString::number(settings.qo100Hz) : QString{});
    model_->setCurrentIndex(qMax(0, model_->findData(selectedModel_)));
}

RigSettings RigSetup::values() const
{
    return {enabled_->isChecked(), executable_->text().trimmed(), selectedModel_, device_->currentText().trimmed(),
            baud_->currentData().toInt(), mode_->currentData().toBool(), qo100Hz_->text().toLongLong(), ptt_->isChecked()};
}

void RigSetup::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refreshPorts();
}

void RigSetup::refreshPorts()
{
    const auto previous = device_->currentText();
    device_->clear();
    device_->addItems(serialPorts());
    device_->setCurrentIndex(device_->findText(previous));
    if (device_->currentIndex() < 0) device_->setEditText(previous);
}

void RigSetup::loadModels()
{
    const auto program = rigctldProgram(executable_->text().trimmed());
    if (loadedProgram_ == program || list_.state() != QProcess::NotRunning) return;

    loadedProgram_.clear();
    while (model_->count() > 1) model_->removeItem(model_->count() - 1);
    model_->setEnabled(false);
    modelStatus([] { return tr("Transceivermodelle werden geladen …"); });
    timeout_.start(5000);
    list_.start(program, {QStringLiteral("-l")});
}

void RigSetup::readModels(int exitCode, QProcess::ExitStatus exitStatus)
{
    timeout_.stop();
    const auto output = QString::fromLocal8Bit(list_.readAllStandardOutput());
    list_.readAllStandardError();
    if (list_.program() != rigctldProgram(executable_->text().trimmed())) {
        loadModels();
        return;
    }
    if (exitStatus == QProcess::NormalExit && exitCode == 0) {
        static const QRegularExpression row(QStringLiteral(R"(^\s*(\d+)\s+(.+?)\s+\S+\s+\S+\s+(?:RIG_MODEL_\S+|\(null\))\s*$)"));
        for (const auto& line : output.split(QLatin1Char('\n'))) {
            const auto match = row.match(line);
            if (!match.hasMatch()) continue;
            const auto id = match.captured(1).toInt();
            if (id == 2 || model_->findData(id) >= 0) continue;  // NET rigctl is a client backend.
            model_->addItem(QStringLiteral("%1 (%2)").arg(match.captured(2).simplified()).arg(id), id);
        }
    }
    if (model_->count() == 1) {
        modelStatus([] { return tr("rigctld hat keine Transceivermodelle geliefert."); });
        return;
    }
    loadedProgram_ = list_.program();
    model_->setEnabled(true);
    model_->setCurrentIndex(qMax(0, model_->findData(selectedModel_)));
    modelStatus({});
}

bool RigSetup::canApply()
{
    const auto selected = values();
    if (!selected.enabled || (loadedSettings_.enabled && selected.model == loadedSettings_.model &&
                              selected.executable == loadedSettings_.executable)) return true;
    if (selectedModel_ > 0 && loadedProgram_ == rigctldProgram(executable_->text().trimmed()) &&
        model_->findData(selectedModel_) > 0) return true;
    modelStatus([] { return tr("Liste laden und ein Transceivermodell auswählen."); });
    return false;
}

void RigSetup::modelStatus(const UiText& status)
{
    statusText_ = status;
    status_->setText(statusText_ ? statusText_() : QString{});
}

} // namespace kmdigi
