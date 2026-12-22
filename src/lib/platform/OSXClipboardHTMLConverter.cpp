/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2014-2016 Symless Ltd.
 * Patch by Ryan Chapman
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 *
 * This package is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "platform/OSXClipboardHTMLConverter.h"

namespace inputleap {

OSXClipboardHTMLConverter::OSXClipboardHTMLConverter()
{
    // do nothing
}

OSXClipboardHTMLConverter::~OSXClipboardHTMLConverter()
{
    // do nothing
}

IClipboard::EFormat
OSXClipboardHTMLConverter::getFormat() const
{
    return IClipboard::kHTML;
}

CFStringRef
OSXClipboardHTMLConverter::getOSXFormat() const
{
    return CFSTR("public.html");
}

// Both sides are UTF-8 already. Mac apps guess the encoding of public.html without this, and guess
// wrong for Korean (browsers write the same tag).
static const std::string kCharset = "<meta charset='utf-8'>";

std::string OSXClipboardHTMLConverter::doFromIClipboard(const std::string& data) const
{
    return kCharset + data;
}

std::string OSXClipboardHTMLConverter::doToIClipboard(const std::string& data) const
{
    return data.compare(0, kCharset.size(), kCharset) == 0 ? data.substr(kCharset.size()) : data;
}

} // namespace inputleap
