#include "modes.hpp"
#include "language.hpp"

#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextCursor>
#include <QTextDocument>
#include <QVBoxLayout>

#include <algorithm>

namespace kmdigi {
namespace {

class RttyPage final : public ModePage {
    Q_DECLARE_TR_FUNCTIONS(kmdigi::RttyPage)

public:
    explicit RttyPage(QWidget* parent) : ModePage(parent)
    {
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* rxPanel = new QFrame;
        rxPanel->setObjectName(QStringLiteral("panel"));
        auto* rxLayout = new QVBoxLayout(rxPanel);
        auto* receiveLabel = new QLabel;
        rxLayout->addWidget(receiveLabel);
        received_ = new QPlainTextEdit;
        received_->setReadOnly(true);
        received_->setMaximumBlockCount(2000);
        rxLayout->addWidget(received_);
        layout->addWidget(rxPanel, 2);

        auto* txPanel = new QFrame;
        txPanel->setObjectName(QStringLiteral("panel"));
        auto* txLayout = new QVBoxLayout(txPanel);
        auto* controls = new QHBoxLayout;
        auto* transmitLabel = new QLabel;
        controls->addWidget(transmitLabel);
        controls->addStretch();
        tx_ = new QPushButton;
        controls->addWidget(tx_);
        txLayout->addLayout(controls);

        editor_ = new QPlainTextEdit;
        editor_->setMaximumBlockCount(2000);
        txLayout->addWidget(editor_);
        layout->addWidget(txPanel, 1);

        connect(tx_, &QPushButton::clicked, this, [this] {
            if (transmitting_) {
                emit stopRequested();
            } else {
                emit startRequested({}, 0);
            }
        });
        connect(editor_->document(), &QTextDocument::contentsChange,
                this, [this](int offset, int, int added) {
            if (editor_->isReadOnly() || added <= 0) {
                return;
            }
            QTextCursor selected(editor_->document());
            selected.setPosition(offset);
            selected.setPosition(std::min(offset + added, editor_->document()->characterCount() - 1),
                                 QTextCursor::KeepAnchor);
            const auto text = selected.selectedText()
                                  .replace(QChar::ParagraphSeparator, QLatin1Char('\n')).toUtf8();
            if (!text.isEmpty()) {
                emit textEntered(text);
            }
        });
        setRadioState(false, false);
        retranslateOnLanguageChange(this, [this, receiveLabel, transmitLabel] {
            receiveLabel->setText(tr("Empfang"));
            transmitLabel->setText(tr("Sendetext"));
            received_->setPlaceholderText(tr("Warte auf RTTY-Empfang"));
            editor_->setPlaceholderText(tr("Eingaben werden während der Sendung sofort übertragen"));
            updateTransmitLabel();
        });
    }

    void setRadioState(bool ready, bool transmitting) override
    {
        const bool canEdit = transmitting && !waterfallIdActive_;
        const bool started = canEdit && editor_->isReadOnly();
        transmitting_ = transmitting;
        tx_->setEnabled(ready);
        updateTransmitLabel();
        editor_->setReadOnly(!canEdit);
        if (started) {
            editor_->setFocus();
        }
    }

    void setWaterfallIdActive(bool active) override { waterfallIdActive_ = active; }

    void resetReceive() override
    {
        previousCr_ = false;
    }

    void receive(const QByteArray& payload) override
    {
        QString display;
        for (const auto character : QString::fromUtf8(payload)) {
            if (character == QLatin1Char('\r')) {
                display += QLatin1Char('\n');
            } else if (character != QLatin1Char('\n') || !previousCr_) {
                display += character;
            }
            previousCr_ = character == QLatin1Char('\r');
        }
        if (!display.isEmpty()) {
            received_->moveCursor(QTextCursor::End);
            received_->insertPlainText(display);
            received_->ensureCursorVisible();
        }
    }

private:
    void updateTransmitLabel()
    {
        tx_->setText(transmitting_ ? tr("Senden stoppen") : tr("Senden beginnen"));
    }

    QPlainTextEdit* received_;
    QPlainTextEdit* editor_;
    QPushButton* tx_;
    bool transmitting_ = false;
    bool waterfallIdActive_ = false;
    bool previousCr_ = false;
};

} // namespace

ModeSpec rttyMode()
{
    return {QStringLiteral("rtty"), QT_TRANSLATE_NOOP("Modes", "RTTY"),
            {1500, 3000, 250, {{2125, QStringLiteral("Mark")},
                               {2295, QStringLiteral("Space")}}, 0, 0, kmaudio::SpectrumResolution::narrowband},
            makeRttyInterface,
            [](QWidget* parent) -> ModePage* { return new RttyPage(parent); },
            [](int) { return QStringLiteral("RTTY"); }};
}

} // namespace kmdigi
