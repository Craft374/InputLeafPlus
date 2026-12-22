/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#include "platform/OSXClipboardHTMLConverter.h"

#include <gtest/gtest.h>

namespace inputleap {

TEST(OSXClipboardHTMLConverterTests, conversion_keepsKorean)
{
    OSXClipboardHTMLConverter converter;

    EXPECT_EQ("<b>안녕 é 😀</b>", converter.toIClipboard("<b>안녕 é 😀</b>"));
    EXPECT_EQ("<meta charset='utf-8'><b>안녕</b>", converter.fromIClipboard("<b>안녕</b>"));
}

TEST(OSXClipboardHTMLConverterTests, roundTrip_isUnchanged)
{
    OSXClipboardHTMLConverter converter;

    EXPECT_EQ("<b>안녕</b>", converter.toIClipboard(converter.fromIClipboard("<b>안녕</b>")));
}

} // namespace inputleap
