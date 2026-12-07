// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

// The desktop's file manager
namespace Desktop {

// The file selected in the file manager (Explorer, the Finder); elsewhere,
// its folder opened
void reveal(const QString &path);

} // namespace Desktop
