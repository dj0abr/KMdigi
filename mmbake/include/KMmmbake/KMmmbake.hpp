// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <KMmmbake/MmBakeProtocol.hpp>
#include <KMmmbake/export.hpp>

#include <memory>

namespace kmmmbake {

// Call the lifecycle methods from the application's control thread.
class KMMMBAKE_EXPORT MmBakeInterface {
public:
    MmBakeInterface();
    ~MmBakeInterface();
    MmBakeInterface(const MmBakeInterface&) = delete;
    MmBakeInterface& operator=(const MmBakeInterface&) = delete;

    // Starts the worker and waits for the UDP control port to bind. May throw.
    void start();
    // Joins the worker and releases the ports.
    void stop() noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kmmmbake
