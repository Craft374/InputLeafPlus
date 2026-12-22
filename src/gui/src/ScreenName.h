/*
 * InputLeap -- mouse and keyboard sharing utility
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 *
 * This package is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#pragma once

#include <QRegularExpression>
#include <QString>

// Same rule as the core's Config::isValidScreenName(): the server refuses to start when its config
// holds a single name or alias that breaks it.
inline bool isValidScreenName(const QString& name)
{
    static const QRegularExpression rule(QStringLiteral(
        R"(\A[A-Za-z0-9_]([-A-Za-z0-9_]*[A-Za-z0-9_])?(\.[A-Za-z0-9_]([-A-Za-z0-9_]*[A-Za-z0-9_])?)*\.?\z)"));
    return rule.match(name).hasMatch();
}
