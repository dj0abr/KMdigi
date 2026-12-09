#pragma once

#include <QString>

class QComboBox;
class QSettings;

namespace kmdigi {
struct TextOverlay;
}

namespace kmdigi::settings {

inline const auto windowGeometry = QStringLiteral("windowGeometry");
inline const auto mode = QStringLiteral("mode");
inline const auto language = QStringLiteral("ui/language");
inline const auto satMapLayer = QStringLiteral("satTracker/mapLayer");
inline const auto legacyTxLevel = QStringLiteral("txLevel");
inline const auto txLevel = QStringLiteral("txLevelRelative");
inline const auto waterfallId = QStringLiteral("waterfallId");
inline const auto audioCapture = QStringLiteral("audio/capture");
inline const auto audioPlayback = QStringLiteral("audio/playback");
inline const auto qrzApiKey = QStringLiteral("ft4-8/qrzApiKey");
inline const auto kgstvCallsign = QStringLiteral("kgstv/callsign");
inline const auto kgstvTxModulation = QStringLiteral("kgstv/txModulation");
inline const auto kgstvRxModulation = QStringLiteral("kgstv/rxModulation");
inline const auto sstvTxMode = QStringLiteral("sstv/txMode");
inline const auto waterfallTextRowMs = QStringLiteral("wftext/rowMs");
inline const auto waterfallTextLevel = QStringLiteral("wftext/level");
inline const auto waterfallAveraging = QStringLiteral("waterfall/averaging/");
inline const auto waterfallRanges = QStringLiteral("waterfall/ranges/");
inline const auto legacyWaterfallMinDb = QStringLiteral("waterfall/minDb");
inline const auto legacyWaterfallMaxDb = QStringLiteral("waterfall/maxDb");

void bindChoice(QSettings& settings, QComboBox& choice, const QString& key);
TextOverlay loadTextOverlay(const QSettings& settings);
void saveTextOverlay(QSettings& settings, const TextOverlay& overlay);

} // namespace kmdigi::settings
