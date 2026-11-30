#include "modes.hpp"
#include "language.hpp"
#include "settings.hpp"

#include <KMwaterfalltext/WaterfallTextProtocol.hpp>

#include <QCoreApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

namespace kmdigi {

namespace {

using namespace kmwaterfalltext::wire;

class WaterfallTextPage final : public ModePage {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::WaterfallTextPage)

public:
    explicit WaterfallTextPage(QWidget* parent) : ModePage(parent)
    {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* panel = new QFrame;
        panel->setObjectName(QStringLiteral("panel"));
        auto* form = new QFormLayout(panel);
        form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

        text_ = new QLineEdit;
        text_->setObjectName(QStringLiteral("waterfallText"));
        text_->setMaxLength(maxTextBytes);
        text_->setValidator(new QRegularExpressionValidator(
            QRegularExpression(QStringLiteral("[A-Za-z0-9 /_.?+-]*")), text_));
        auto* textLabel = new QLabel;
        textLabel->setBuddy(text_);
        form->addRow(textLabel, text_);

        rowMs_ = new QComboBox;
        rowMs_->setObjectName(QStringLiteral("waterfallTextRowMs"));
        for (int ms = minRowMs; ms <= int(maxRowMs); ms += rowStepMs) {
            rowMs_->addItem(QString{}, ms);
        }
        rowMs_->setCurrentIndex(rowMs_->findData(int(defaultRowMs)));
        auto* rowLabel = new QLabel;
        rowLabel->setBuddy(rowMs_);
        form->addRow(rowLabel, rowMs_);

        level_ = new QSpinBox;
        level_->setObjectName(QStringLiteral("waterfallTextLevel"));
        level_->setRange(0, 100);
        level_->setValue(defaultLevel);
        level_->setSuffix(QStringLiteral(" %"));
        auto* levelLabel = new QLabel;
        levelLabel->setBuddy(level_);
        form->addRow(levelLabel, level_);

        send_ = new QPushButton;
        send_->setObjectName(QStringLiteral("waterfallTextSend"));
        form->addRow(QString(), send_);
        layout->addWidget(panel);
        layout->addStretch();

        connect(send_, &QPushButton::clicked, this, [this] {
            if (transmitting_) {
                emit stopRequested();
            } else {
                emit waterfallTextRequested(text_->text(), rowMs_->currentData().toInt(), level_->value());
            }
        });
        connect(text_, &QLineEdit::textChanged, this, &WaterfallTextPage::updateSendButton);
        setRadioState(false, false);
        retranslateOnLanguageChange(this, [this, textLabel, rowLabel, levelLabel] {
            textLabel->setText(tr("Sende&text"));
            rowLabel->setText(tr("&Rasterzeile"));
            levelLabel->setText(tr("Text&pegel"));
            text_->setToolTip(tr("Bis zu %1 Zeichen. Erlaubt sind A–Z, Ziffern, Leerzeichen und / - _ . ? +.")
                                  .arg(maxTextBytes));
            level_->setToolTip(tr("Pegel des erzeugten Textsignals. Der Sendepegel oben wirkt zusätzlich."));
            for (int i = 0; i < rowMs_->count(); ++i) {
                rowMs_->setItemText(i, tr("%1 ms").arg(rowMs_->itemData(i).toInt()));
            }
            updateSendButton();
        });
    }

    void bindSettings(QSettings& settings) override
    {
        settings::bindChoice(settings, *rowMs_, settings::waterfallTextRowMs);
        bool valid = false;
        const auto percent = settings.value(settings::waterfallTextLevel).toInt(&valid);
        if (valid && percent >= level_->minimum() && percent <= level_->maximum()) {
            level_->setValue(percent);
        }
        connect(level_, qOverload<int>(&QSpinBox::valueChanged), &settings, [&settings](int value) {
            settings.setValue(settings::waterfallTextLevel, value);
        });
    }

    void setRadioState(bool ready, bool transmitting) override
    {
        ready_ = ready;
        transmitting_ = transmitting;
        text_->setReadOnly(transmitting);
        rowMs_->setEnabled(!transmitting);
        level_->setEnabled(!transmitting);
        updateSendButton();
    }

    void resetReceive() override {}
    void receive(const QByteArray&) override {}

private:
    void updateSendButton()
    {
        send_->setText(transmitting_ ? tr("Senden stoppen") : tr("Senden"));
        send_->setEnabled(ready_ && (transmitting_ ||
                          (text_->hasAcceptableInput() && !text_->text().trimmed().isEmpty())));
    }

    QLineEdit* text_;
    QComboBox* rowMs_;
    QSpinBox* level_;
    QPushButton* send_;
    bool ready_ = false;
    bool transmitting_ = false;
};

} // namespace

ModeSpec waterfallTextMode()
{
    return {QStringLiteral("wftext"), QT_TRANSLATE_NOOP("Modes", "Wasserfalltext"),
            {0, 3000, 500, {}, 525, 2475, kmaudio::SpectrumResolution::waterfallText},
            makeWaterfallTextInterface,
            [](QWidget* parent) -> ModePage* { return new WaterfallTextPage(parent); },
            nullptr, true, true};
}

} // namespace kmdigi
