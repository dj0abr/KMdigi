#include "modes.hpp"
#include "language.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <stdexcept>

namespace kmdigi {

void Modem::startTransmit(const QString&, int, const QString&)
{
    throw UiError<std::logic_error>([] {
        return tr("Diese Betriebsart unterstützt diesen Sendebefehl nicht.");
    });
}

void Modem::startWaterfallText(const QString&, int, int)
{
    throw UiError<std::logic_error>([] {
        return tr("Diese Betriebsart unterstützt keinen Wasserfalltext.");
    });
}

QString ModeSpec::displayName() const
{
    return QCoreApplication::translate("Modes", name);
}

const std::vector<ModeSpec>& modes()
{
    static const std::vector<ModeSpec> list{rttyMode(), sstvMode(), kgstvMode(), waterfallTextMode(),
                                            pskBakeMode(), mmBakeMode(), ft4_8Mode()};
    return list;
}

const ModeSpec* findMode(const QString& id)
{
    const auto& list = modes();
    const auto it = std::find_if(list.begin(), list.end(),
                                [&](const ModeSpec& mode) { return mode.id == id; });
    return it == list.end() ? nullptr : &*it;
}

int playbackLevelAtFullScale(const QString& id, int receiveMode)
{
    if (id == QStringLiteral("kgstv")) {
        return isHsmodemMode(receiveMode) ? 250 : 140;
    }
    if (id == QStringLiteral("ft4-8")) {
        return 100;
    }
    if (id == QStringLiteral("rtty") || id == QStringLiteral("sstv")) {
        return 55;
    }
    return kmaudio::wire::maxPlaybackLevel;
}

} // namespace kmdigi
