// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <KMwaterfalltext/WaterfallTextProtocol.hpp>
#include <KMwaterfalltext/export.hpp>

#include <memory>

namespace kmwaterfalltext {

// Call the lifecycle methods from one control thread. Settings and text are sent via UDP.
class KMWATERFALLTEXT_EXPORT WaterfallTextInterface {
public:
    WaterfallTextInterface();
    ~WaterfallTextInterface();
    WaterfallTextInterface(const WaterfallTextInterface&) = delete;
    WaterfallTextInterface& operator=(const WaterfallTextInterface&) = delete;

    // Starts the worker and waits until its fixed UDP control port is bound. May throw.
    void startUdpControl();
    // Aborts an active transmission, joins the worker and releases the control port.
    void stop() noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kmwaterfalltext
