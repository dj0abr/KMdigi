// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <KMpskbake/PskBakeProtocol.hpp>
#include <KMpskbake/export.hpp>

#include <memory>

namespace kmpskbake {

// Call the lifecycle methods from the application's control thread.
class KMPSKBAKE_EXPORT PskBakeInterface {
public:
    PskBakeInterface();
    ~PskBakeInterface();
    PskBakeInterface(const PskBakeInterface&) = delete;
    PskBakeInterface& operator=(const PskBakeInterface&) = delete;

    // Starts reception and waits for the fixed UDP input port to bind. May throw.
    void start();
    // Joins the worker and releases the input port.
    void stop() noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kmpskbake
