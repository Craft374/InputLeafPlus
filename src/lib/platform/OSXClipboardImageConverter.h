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
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once

#include "platform/OSXClipboard.h"

namespace inputleap {

//! Convert between the IClipboard bitmap (BMP without file header) and an
//! image flavor Mac apps actually paste (public.tiff, public.png).
class OSXClipboardImageConverter : public IOSXClipboardConverter {
public:
    //! \p write false: flavor is only read from the Mac, never put on it
    OSXClipboardImageConverter(CFStringRef uti, bool write);

    IClipboard::EFormat getFormat() const override;
    CFStringRef getOSXFormat() const override;
    std::string fromIClipboard(const std::string& dib) const override;
    std::string toIClipboard(const std::string& image) const override;

private:
    CFStringRef m_uti;
    bool m_write;
};

} // namespace inputleap
