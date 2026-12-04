// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

// Stable, readable-on-dark color for a nickname.
inline QString nickColor(const QString &nick)
{
    static const char *const palette[] = {
        "#e06c75", "#e5c07b", "#98c379", "#56b6c2", "#61afef", "#c678dd", "#d19a66", "#7ec699",
        "#f78c6c", "#82aaff", "#c792ea", "#ffcb6b", "#89ddff", "#f07178", "#a6e22e", "#ff9e64",
    };
    constexpr quint32 count = sizeof(palette) / sizeof(palette[0]);

    quint32 hash = 5381;
    for (QChar c : nick.toLower())
        hash = hash * 33 + c.unicode();
    return QLatin1String(palette[hash % count]);
}
