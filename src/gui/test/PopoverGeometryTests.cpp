/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#include "../src/PopoverGeometry.h"

#include <gtest/gtest.h>

TEST(PopoverGeometryTests, taskbarIconKeepsBottomEdgeAcrossHeights)
{
    const QRect available(0, 0, 1920, 1032);     // taskbar below, 48 px
    const QRect icon(1700, 1040, 24, 24);
    const QRect small = popover::geometry(available, icon, QSize(320, 300));
    const QRect tall = popover::geometry(available, icon, QSize(320, 520));
    EXPECT_TRUE(popover::bottomAnchored(available, icon));
    EXPECT_EQ(small.bottom(), tall.bottom());
    EXPECT_TRUE(available.contains(small));
    EXPECT_TRUE(available.contains(tall));
}

TEST(PopoverGeometryTests, menuBarIconKeepsTopEdgeAndStaysOnScreen)
{
    const QRect available(0, 25, 1512, 957);     // menu bar above
    const QRect icon(1490, 0, 22, 24);           // icon at the far right
    const QRect rect = popover::geometry(available, icon, QSize(320, 2000));
    EXPECT_FALSE(popover::bottomAnchored(available, icon));
    EXPECT_GE(rect.top(), available.top());
    EXPECT_TRUE(available.contains(rect));
    EXPECT_EQ(rect.width(), 320);
}
