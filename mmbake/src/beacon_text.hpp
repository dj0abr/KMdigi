// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <QString>
namespace kmmmbake::detail {
QString decodeBeaconText(const QByteArray& bytes);
}
