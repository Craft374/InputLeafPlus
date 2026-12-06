/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#pragma once

#include <QRect>
#include <QSize>

namespace popover {

// A tray icon in the lower half of the screen (Windows taskbar) gets a popover that grows
// upwards from a fixed bottom edge; a menu-bar icon gets one that grows downwards.
bool bottomAnchored(const QRect& available, const QRect& icon);

// Where a popover of `size` goes next to the tray `icon`, kept inside `available`. With a bottom
// anchor the bottom edge depends only on the icon, so a height change never moves it.
QRect geometry(const QRect& available, const QRect& icon, const QSize& size);

} // namespace popover
