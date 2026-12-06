/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#include "PopoverGeometry.h"

#include <algorithm>

namespace popover {

namespace {
constexpr int kGap = 8;
}

bool bottomAnchored(const QRect& available, const QRect& icon)
{
    return icon.center().y() > available.center().y();
}

QRect geometry(const QRect& available, const QRect& icon, const QSize& size)
{
    const int width = std::min(size.width(), available.width() - 2 * kGap);
    const int height = std::min(size.height(), available.height() - 2 * kGap);

    int x = icon.center().x() - width / 2;
    x = std::clamp(x, available.left() + kGap, available.right() + 1 - kGap - width);

    int y;
    if (bottomAnchored(available, icon)) {
        const int bottom = std::min(icon.top(), available.bottom() + 1) - kGap;
        y = bottom - height;
    } else {
        y = std::max(icon.bottom() + 1, available.top()) + kGap;
    }
    y = std::clamp(y, available.top() + kGap, available.bottom() + 1 - kGap - height);
    return QRect(x, y, width, height);
}

} // namespace popover
