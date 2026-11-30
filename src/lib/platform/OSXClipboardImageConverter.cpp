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

#include "platform/OSXClipboardImageConverter.h"

#include "base/BitUtilities.h"
#include "base/Log.h"

#include <ImageIO/ImageIO.h>
#include <cstring>

namespace inputleap {

namespace {

const CGBitmapInfo kClipboardImageBGRA =
    static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst) | kCGBitmapByteOrder32Little;

// The IClipboard bitmap is always 24/32bpp BI_RGB (see IClipboard.h); anything else is refused.
CGImageRef createCGImageFromDIB(const std::string& dib)
{
    if (dib.size() < 40) {
        return nullptr;
    }
    const auto* p = reinterpret_cast<const std::uint8_t*>(dib.data());
    const std::uint32_t headerSize = load_little_endian_u32(p);
    const std::int32_t width = load_little_endian_s32(p + 4);
    const std::int32_t height = load_little_endian_s32(p + 8);
    const std::uint16_t bpp = load_little_endian_u16(p + 14);
    const std::uint32_t compression = load_little_endian_u32(p + 16);
    const std::uint32_t colors = load_little_endian_u32(p + 32);
    if (headerSize < 40 || width <= 0 || height == 0 || height == INT32_MIN ||
        (bpp != 24 && bpp != 32) || compression != 0) {
        return nullptr;
    }

    const bool bottomUp = height > 0;
    const std::size_t w = static_cast<std::size_t>(width);
    const std::size_t h = static_cast<std::size_t>(bottomUp ? height : -height);
    const std::size_t srcStride = (w * bpp + 31) / 32 * 4;
    const std::uint64_t offset = std::uint64_t(headerSize) + std::uint64_t(colors) * 4;
    if (offset > dib.size() || (dib.size() - offset) / srcStride < h) {
        return nullptr;
    }

    // Windows leaves the 4th byte of 32bpp BI_RGB undefined (often 0), so force it opaque.
    CFMutableDataRef pixels = CFDataCreateMutable(kCFAllocatorDefault, 0);
    CFDataSetLength(pixels, static_cast<CFIndex>(w * h * 4));
    std::uint8_t* dst = CFDataGetMutableBytePtr(pixels);
    const std::uint8_t* src = p + offset;
    const std::size_t srcPixel = bpp / 8;
    for (std::size_t y = 0; y < h; ++y) {
        const std::uint8_t* row = src + (bottomUp ? h - 1 - y : y) * srcStride;
        std::uint8_t* out = dst + y * w * 4;
        for (std::size_t x = 0; x < w; ++x) {
            std::memcpy(out + x * 4, row + x * srcPixel, 3);
            out[x * 4 + 3] = 0xff;
        }
    }

    CGDataProviderRef provider = CGDataProviderCreateWithCFData(pixels);
    CFRelease(pixels);
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGImageRef image = CGImageCreate(w, h, 8, 32, w * 4, space, kClipboardImageBGRA, provider,
                                     nullptr, false, kCGRenderingIntentDefault);
    CGColorSpaceRelease(space);
    CGDataProviderRelease(provider);
    return image;
}

} // namespace

OSXClipboardImageConverter::OSXClipboardImageConverter(CFStringRef uti, bool write) :
    m_uti(uti),
    m_write(write)
{
}

IClipboard::EFormat OSXClipboardImageConverter::getFormat() const
{
    return IClipboard::kBitmap;
}

CFStringRef OSXClipboardImageConverter::getOSXFormat() const
{
    return m_uti;
}

std::string OSXClipboardImageConverter::fromIClipboard(const std::string& dib) const
{
    if (!m_write) {
        return {};
    }
    CGImageRef image = createCGImageFromDIB(dib);
    if (image == nullptr) {
        LOG_DEBUG("unsupported clipboard bitmap, not converting to image");
        return {};
    }

    std::string result;
    CFMutableDataRef out = CFDataCreateMutable(kCFAllocatorDefault, 0);
    CGImageDestinationRef dest = CGImageDestinationCreateWithData(out, m_uti, 1, nullptr);
    if (dest != nullptr) {
        CGImageDestinationAddImage(dest, image, nullptr);
        if (CGImageDestinationFinalize(dest)) {
            result.assign(reinterpret_cast<const char*>(CFDataGetBytePtr(out)),
                          static_cast<std::size_t>(CFDataGetLength(out)));
        }
        CFRelease(dest);
    }
    CFRelease(out);
    CGImageRelease(image);
    return result;
}

std::string OSXClipboardImageConverter::toIClipboard(const std::string& data) const
{
    CFDataRef bytes = CFDataCreateWithBytesNoCopy(
        kCFAllocatorDefault, reinterpret_cast<const UInt8*>(data.data()),
        static_cast<CFIndex>(data.size()), kCFAllocatorNull);
    CGImageSourceRef source = CGImageSourceCreateWithData(bytes, nullptr);
    CFRelease(bytes);
    if (source == nullptr) {
        return {};
    }
    CGImageRef image = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
    CFRelease(source);
    if (image == nullptr) {
        return {};
    }

    const std::size_t w = CGImageGetWidth(image);
    const std::size_t h = CGImageGetHeight(image);
    std::string dib;
    if (w > 0 && h > 0 && w <= 32768 && h <= 32768) {
        // 32bpp bottom-up BI_RGB DIB, the canonical IClipboard bitmap
        dib.resize(40 + w * h * 4);
        std::uint8_t* header = reinterpret_cast<std::uint8_t*>(&dib[0]);
        store_little_endian_u32(header, 40);
        store_little_endian_s32(header, static_cast<std::int32_t>(w));
        store_little_endian_s32(header, static_cast<std::int32_t>(h));
        store_little_endian_u16(header, 1);
        store_little_endian_u16(header, 32);
        store_little_endian_u32(header, 0);
        store_little_endian_u32(header, static_cast<std::uint32_t>(w * h * 4));
        store_little_endian_s32(header, 2835);
        store_little_endian_s32(header, 2835);
        store_little_endian_u32(header, 0);
        store_little_endian_u32(header, 0);

        CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef ctx = CGBitmapContextCreate(&dib[40], w, h, 8, w * 4, space,
                                                 kClipboardImageBGRA);
        CGColorSpaceRelease(space);
        if (ctx != nullptr) {
            const CGRect rect = CGRectMake(0, 0, w, h);
            // Windows ignores alpha in a BI_RGB DIB: put transparency over white, not black.
            CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
            CGContextFillRect(ctx, rect);
            // flip so memory rows run bottom-up as the DIB expects
            CGContextTranslateCTM(ctx, 0, h);
            CGContextScaleCTM(ctx, 1, -1);
            CGContextDrawImage(ctx, rect, image);
            CGContextRelease(ctx);
        }
        else {
            dib.clear();
        }
    }
    CGImageRelease(image);
    return dib;
}

} // namespace inputleap
