#include "settings.hpp"
#include "overlay_editor.hpp"

#include <QComboBox>
#include <QSettings>

#include <algorithm>
#include <cmath>

namespace kmdigi::settings {
namespace {
const auto rigGroup = QStringLiteral("transceiver/");
}

RigSettings loadRig(const QSettings& settings)
{
    return {settings.value(rigGroup + QStringLiteral("enabled")).toBool(),
            settings.value(rigGroup + QStringLiteral("executable")).toString(),
            settings.value(rigGroup + QStringLiteral("model")).toInt(),
            settings.value(rigGroup + QStringLiteral("device")).toString(),
            settings.value(rigGroup + QStringLiteral("baud")).toInt(),
            settings.value(rigGroup + QStringLiteral("dataMode"), true).toBool(),
            settings.value(rigGroup + QStringLiteral("qo100Hz")).toLongLong(),
            settings.value(rigGroup + QStringLiteral("catPtt")).toBool()};
}

void saveRig(QSettings& settings, const RigSettings& rig)
{
    settings.setValue(rigGroup + QStringLiteral("enabled"), rig.enabled);
    settings.setValue(rigGroup + QStringLiteral("executable"), rig.executable);
    settings.setValue(rigGroup + QStringLiteral("model"), rig.model);
    settings.setValue(rigGroup + QStringLiteral("device"), rig.device);
    settings.setValue(rigGroup + QStringLiteral("baud"), rig.baud);
    settings.setValue(rigGroup + QStringLiteral("dataMode"), rig.dataMode);
    settings.setValue(rigGroup + QStringLiteral("qo100Hz"), rig.qo100Hz);
    settings.setValue(rigGroup + QStringLiteral("catPtt"), rig.catPtt);
}


void bindChoice(QSettings& settings, QComboBox& choice, const QString& key)
{
    bool ok = false;
    const auto value = settings.value(key).toInt(&ok);
    if (ok) {
        const auto index = choice.findData(value);
        if (index >= 0) {
            choice.setCurrentIndex(index);
        }
    }
    QObject::connect(&choice, qOverload<int>(&QComboBox::currentIndexChanged), &settings,
                     [&settings, &choice, key](int index) {
        if (index >= 0) {
            settings.setValue(key, choice.itemData(index));
        }
    });
}

TextOverlay loadTextOverlay(const QSettings& settings)
{
    TextOverlay overlay;
    for (std::size_t i = 0; i < overlay.texts.size(); ++i) {
        overlay.texts[i] = settings.value(QStringLiteral("overlay/text%1").arg(i)).toString()
                                  .left(i < TextOverlay::firstFreeText ? 24 : 100);
    }
    overlay.selected = std::clamp(settings.value(QStringLiteral("overlay/selected")).toInt(),
                                  0, TextOverlay::freeTextCount - 1);
    for (std::size_t i = 0; i < overlay.layers.size(); ++i) {
        auto& layer = overlay.layers[i];
        const auto prefix = QStringLiteral("overlay/layer%1/").arg(i);
        const auto position = [&settings, &prefix](const QString& key, double fallback) {
            bool ok = false;
            const auto value = settings.value(prefix + key, fallback).toDouble(&ok);
            return ok && std::isfinite(value) ? std::clamp(value, 0., 1.) : fallback;
        };
        layer.position = {position(QStringLiteral("x"), layer.position.x()),
                          position(QStringLiteral("y"), layer.position.y())};
        layer.font = std::clamp(settings.value(prefix + QStringLiteral("font"), layer.font).toInt(), 0, 2);
        layer.size = std::clamp(settings.value(prefix + QStringLiteral("size"), layer.size).toInt(), 10, 48);
        layer.bold = settings.value(prefix + QStringLiteral("bold"), layer.bold).toBool();
    }
    return overlay;
}

void saveTextOverlay(QSettings& settings, const TextOverlay& overlay)
{
    for (std::size_t i = 0; i < overlay.texts.size(); ++i) {
        settings.setValue(QStringLiteral("overlay/text%1").arg(i), overlay.texts[i]);
    }
    settings.setValue(QStringLiteral("overlay/selected"), overlay.selected);
    for (std::size_t i = 0; i < overlay.layers.size(); ++i) {
        const auto& layer = overlay.layers[i];
        const auto prefix = QStringLiteral("overlay/layer%1/").arg(i);
        settings.setValue(prefix + QStringLiteral("x"), layer.position.x());
        settings.setValue(prefix + QStringLiteral("y"), layer.position.y());
        settings.setValue(prefix + QStringLiteral("font"), layer.font);
        settings.setValue(prefix + QStringLiteral("size"), layer.size);
        settings.setValue(prefix + QStringLiteral("bold"), layer.bold);
    }
}

} // namespace kmdigi::settings
