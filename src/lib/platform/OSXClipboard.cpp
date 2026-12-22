/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2012-2016 Symless Ltd.
 * Copyright (C) 2004 Chris Schoeneman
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

#include "platform/OSXClipboard.h"

#include "inputleap/Clipboard.h"
#include "platform/OSXClipboardUTF8Converter.h"
#include "platform/OSXClipboardUTF16Converter.h"
#include "platform/OSXClipboardTextConverter.h"
#include "platform/OSXClipboardBMPConverter.h"
#include "platform/OSXClipboardHTMLConverter.h"
#include "platform/OSXClipboardImageConverter.h"
#include "base/Log.h"
#include "arch/XArch.h"

namespace inputleap {

namespace {

const CFStringRef kFilesFlavor = CFSTR("com.inputleafplus.files");      // also in the app's FileClipMac.mm

class OSXClipboardFilesConverter : public IOSXClipboardConverter {
public:
    IClipboard::EFormat getFormat() const override { return IClipboard::kFiles; }
    CFStringRef getOSXFormat() const override { return kFilesFlavor; }
    std::string fromIClipboard(const std::string& id) const override { return id; }
    std::string toIClipboard(const std::string& id) const override { return id; }
};

} // namespace

OSXClipboard::OSXClipboard() :
    m_time(0),
    m_pboard(nullptr)
{
    m_converters.push_back(new OSXClipboardHTMLConverter);
    m_converters.push_back(new OSXClipboardBMPConverter);
    // Mac apps paste TIFF/PNG, not BMP; TIFF is written since it encodes fast
    m_converters.push_back(new OSXClipboardImageConverter(CFSTR("public.tiff"), true));
    m_converters.push_back(new OSXClipboardImageConverter(CFSTR("public.png"), false));
    m_converters.push_back(new OSXClipboardUTF8Converter);
    m_converters.push_back(new OSXClipboardUTF16Converter);
    m_converters.push_back(new OSXClipboardTextConverter);
    m_converters.push_back(new OSXClipboardFilesConverter);



    OSStatus createErr = PasteboardCreate(kPasteboardClipboard, &m_pboard);
    if (createErr != noErr) {
        LOG_DEBUG("failed to create clipboard reference: error %i", createErr);
        LOG_ERR("unable to connect to pasteboard, clipboard sharing disabled");
        m_pboard = nullptr;
        return;

    }

    OSStatus syncErr = PasteboardSynchronize(m_pboard);
    if (syncErr != noErr) {
        LOG_DEBUG("failed to synchronize clipboard: error %i", syncErr);
    }
}

OSXClipboard::~OSXClipboard()
{
    clearConverters();
}

    bool
OSXClipboard::clear()
{
    LOG_DEBUG("emptying clipboard");
    if (m_pboard == nullptr)
        return false;

    OSStatus err = PasteboardClear(m_pboard);
    if (err != noErr) {
        LOG_DEBUG("failed to clear clipboard: error %i", err);
        return false;
    }

    return true;
}

    bool
OSXClipboard::synchronize()
{
    if (m_pboard == nullptr)
        return false;

    PasteboardSyncFlags flags = PasteboardSynchronize(m_pboard);
    LOG_DEBUG2("flags: %x", flags);

    if (flags & kPasteboardModified) {
        return true;
    }
    return false;
}

bool OSXClipboard::empty() const
{
    ItemCount count = 0;
    return m_pboard == nullptr || PasteboardGetItemCount(m_pboard, &count) != noErr || count == 0;
}

bool OSXClipboard::hasFlavor(CFStringRef type) const
{
    PasteboardItemID item;
    PasteboardFlavorFlags flags;
    return m_pboard != nullptr && PasteboardGetItemIdentifier(m_pboard, 1, &item) == noErr &&
        PasteboardGetItemFlavorFlags(m_pboard, item, type, &flags) == noErr;
}

bool OSXClipboard::hasRemoteFiles() const
{
    return hasFlavor(kFilesFlavor);
}

bool OSXClipboard::hasLocalFiles() const
{
    // screenshot tools write a file URL plus a picture, which must stay a picture; Finder's only picture is the icon
    return hasFlavor(CFSTR("public.file-url")) && !hasRemoteFiles() &&
        (hasFlavor(CFSTR("com.apple.finder.noderef")) || hasFlavor(CFSTR("com.apple.icns")) || !has(kBitmap));
}

void OSXClipboard::add(EFormat format, const std::string& data)
{
    if (m_pboard == nullptr)
        return;

    LOG_DEBUG("add %zd bytes to clipboard format: %d", data.size(), format);
    if (format == IClipboard::kText) {
        LOG_DEBUG(" format of data to be added to clipboard was kText");
    }
    else if (format == IClipboard::kBitmap) {
        LOG_DEBUG(" format of data to be added to clipboard was kBitmap");
    }
    else if (format == IClipboard::kHTML) {
        LOG_DEBUG(" format of data to be added to clipboard was kHTML");
    }

    for (auto index = m_converters.begin(); index != m_converters.end(); ++index) {

        IOSXClipboardConverter* converter = *index;

        // skip converters for other formats
        if (converter->getFormat() == format) {
            std::string osXData = converter->fromIClipboard(data);
            if (osXData.empty()) {
                continue;
            }
            CFStringRef flavorType = converter->getOSXFormat();
            CFDataRef dataRef = CFDataCreate(kCFAllocatorDefault, (std::uint8_t *)osXData.data(),
                                             osXData.size());
            PasteboardItemID itemID = 0;

            if (dataRef != nullptr) {
                const OSStatus result = PasteboardPutItemFlavor(
                    m_pboard,
                    itemID,
                    flavorType,
                    dataRef,
                    kPasteboardFlavorNoFlags);
                CFRelease(dataRef);

                if (result == noErr) {
                    LOG_DEBUG("added %zd bytes to clipboard format: %d", data.size(), format);
                }
                else {
                    LOG_DEBUG("failed to add clipboard format %d: error %i", format, result);
                }
            }
        }

    }
}

bool
OSXClipboard::open(Time time) const
{
    if (m_pboard == nullptr)
        return false;

    LOG_DEBUG("opening clipboard");
    m_time = time;
    return true;
}

void
OSXClipboard::close() const
{
    LOG_DEBUG("closing clipboard");
    /* not needed */
}

IClipboard::Time
OSXClipboard::getTime() const
{
    return m_time;
}

bool
OSXClipboard::has(EFormat format) const
{
    if (m_pboard == nullptr)
        return false;

    PasteboardItemID item;
    PasteboardGetItemIdentifier(m_pboard, (CFIndex) 1, &item);

    for (auto index = m_converters.begin(); index != m_converters.end(); ++index) {
        IOSXClipboardConverter* converter = *index;
        if (converter->getFormat() == format) {
            PasteboardFlavorFlags flags;
            CFStringRef type = converter->getOSXFormat();

            OSStatus res;

            if ((res = PasteboardGetItemFlavorFlags(m_pboard, item, type, &flags)) == noErr) {
                return true;
            }
        }
    }

    return false;
}

std::string OSXClipboard::get(EFormat format) const
{
    CFStringRef type;
    PasteboardItemID item;
    std::string result;

    if (m_pboard == nullptr)
        return result;

    PasteboardGetItemIdentifier(m_pboard, (CFIndex) 1, &item);


    // find the converter for the first clipboard format we can handle
    IOSXClipboardConverter* converter = nullptr;
    for (auto index = m_converters.begin(); index != m_converters.end(); ++index) {
        converter = *index;

        PasteboardFlavorFlags flags;
        type = converter->getOSXFormat();

        if (converter->getFormat() == format &&
                PasteboardGetItemFlavorFlags(m_pboard, item, type, &flags) == noErr) {
            break;
        }
        converter = nullptr;
    }

    // if no converter then we don't recognize any formats
    if (converter == nullptr) {
        LOG_DEBUG("Unable to find converter for data");
        return result;
    }

    // get the clipboard data.
    CFDataRef buffer = nullptr;
    try {
        OSStatus err = PasteboardCopyItemFlavorData(m_pboard, item, type, &buffer);

        if (err != noErr) {
            throw err;
        }

        result = std::string((char *) CFDataGetBytePtr(buffer), CFDataGetLength(buffer));
    }
    catch (OSStatus err) {
        LOG_DEBUG("exception thrown in OSXClipboard::get MacError (%d)", err);
    }
    catch (...) {
        LOG_DEBUG("unknown exception in OSXClipboard::get");
        RETHROW_XTHREAD
    }

    if (buffer != nullptr)
        CFRelease(buffer);

    return converter->toIClipboard(result);
}

    void
OSXClipboard::clearConverters()
{
    if (m_pboard == nullptr)
        return;

    for (auto index = m_converters.begin(); index != m_converters.end(); ++index) {
        delete *index;
    }
    m_converters.clear();
}

} // namespace inputleap
