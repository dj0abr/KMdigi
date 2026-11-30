#include "language.hpp"
#include "settings.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QLocale>
#include <QSettings>
#include <QWidget>

static void initTranslationResources()
{
    static const auto initialized = [] {
        Q_INIT_RESOURCE(kmdigi_translations);
        return true;
    }();
    Q_UNUSED(initialized);
}

namespace kmdigi {
namespace {

class LanguageChangeFilter final : public QObject {
public:
    LanguageChangeFilter(QWidget* widget, std::function<void()> retranslate)
        : QObject(widget), retranslate_(std::move(retranslate))
    {
        retranslate_();
        widget->installEventFilter(this);
    }

private:
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::LanguageChange) {
            retranslate_();
        }
        return false;
    }

    std::function<void()> retranslate_;
};

} // namespace

void retranslateOnLanguageChange(QWidget* widget, std::function<void()> retranslate)
{
    new LanguageChangeFilter(widget, std::move(retranslate));
}

QString uiLanguage(const QSettings& settings)
{
    return settings.value(settings::language).toString() == QStringLiteral("en")
        ? QStringLiteral("en") : QStringLiteral("de");
}

UiLanguage::UiLanguage(const QString& language)
{
    initTranslationResources();
    setLanguage(language);
}

void UiLanguage::setLanguage(const QString& language)
{
    if (language_ == language) {
        return;
    }
    QCoreApplication::removeTranslator(&applicationTranslation_);
    if (language_ == QStringLiteral("de")) {
        QCoreApplication::removeTranslator(&qtTranslation_);
    }

    language_ = language;
    QLocale::setDefault(QLocale(language));
    if (language == QStringLiteral("de") && qtTranslation_.load(QStringLiteral(":/i18n/qtbase_de.qm"))) {
        QCoreApplication::installTranslator(&qtTranslation_);
    }
    if (applicationTranslation_.load(QStringLiteral(":/i18n/kmdigi_%1.qm").arg(language))) {
        QCoreApplication::installTranslator(&applicationTranslation_);
    }
}

UiText errorText(const std::exception& error)
{
    if (const auto* localized = dynamic_cast<const UiErrorText*>(&error)) {
        return localized->text;
    }
    return [detail = QByteArray(error.what())] { return translateModuleMessage(detail); };
}

QString translateModuleMessage(const QByteArray& message)
{
    if (message.isEmpty()) {
        return {};
    }
    const auto separator = message.indexOf(": ");
    if (separator >= 0) {
        const auto operation = message.left(separator);
        const auto translated = QCoreApplication::translate("ModuleMessages", operation.constData());
        if (translated != QString::fromUtf8(operation)) {
            return translated + QString::fromUtf8(message.mid(separator));
        }
    }
    return QCoreApplication::translate("ModuleMessages", message.constData());
}

} // namespace kmdigi
