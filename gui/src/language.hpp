#pragma once

#include <QMetaType>
#include <QString>
#include <QTranslator>

#include <functional>
#include <stdexcept>
#include <utility>

class QByteArray;
class QSettings;
class QWidget;

namespace kmdigi {

QString uiLanguage(const QSettings& settings);
class UiLanguage {
public:
    explicit UiLanguage(const QString& language);
    void setLanguage(const QString& language);

private:
    QTranslator qtTranslation_;
    QTranslator applicationTranslation_;
    QString language_;
};

// Evaluate with the current language when displaying a stored message.
using UiText = std::function<QString()>;

void retranslateOnLanguageChange(QWidget* widget, std::function<void()> retranslate);

struct UiErrorText {
    UiText text;
};

template<class Error = std::runtime_error>
class UiError : public Error, public UiErrorText {
public:
    explicit UiError(UiText message) : Error(message().toStdString()), UiErrorText{std::move(message)} {}
};

UiText errorText(const std::exception& error);
QString translateModuleMessage(const QByteArray& message);

} // namespace kmdigi

Q_DECLARE_METATYPE(kmdigi::UiText)
