#pragma once

#include <QString>

#include <memory>

namespace kmdigi {

inline constexpr bool isReservedRadioPort(quint16 port)
{
    return port >= 47120 && port <= 47136;
}

class SatTracker {
public:
    explicit SatTracker(quint16 guiPort, const QString& cacheDirectory = {});
    ~SatTracker();

    quint16 controlPort() const;

private:
    class Thread;
    std::unique_ptr<Thread> thread_;
    quint16 controlPort_ = 0;
};

} // namespace kmdigi
