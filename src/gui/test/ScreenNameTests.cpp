/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#include "../src/ScreenName.h"
#include <gtest/gtest.h>

// The expected values are what Config::isValidScreenName() in src/lib/server/Config.cpp answers.
TEST(ScreenNameTests, same_rule_as_the_core)
{
    for (const char* good : {"a", "_", "My-PC", "MacBook-Pro.local", "a.", "a_b-c.d1"}) {
        EXPECT_TRUE(isValidScreenName(QString::fromUtf8(good))) << good;
    }
    for (const char* bad : {"", ".", "-PC", "PC-", "a..b", "a..", "a.-b", "a-.b", "My PC", "PC(2)", "PC\n",
                            "\xEA\xB1\xB0\xEC\x8B\xA4PC", "\xC3\xA9"}) {
        EXPECT_FALSE(isValidScreenName(QString::fromUtf8(bad))) << bad;
    }
}
