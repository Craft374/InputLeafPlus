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

#include <gtest/gtest.h>

namespace inputleap {

namespace {

// 2x2 24bpp DIB; rows padded to 8 bytes. Pixels given top row first, as BGR.
std::string makeDib24(bool bottomUp, const std::uint8_t (&px)[4][3])
{
    std::string dib(40 + 2 * 8, '\0');
    std::uint8_t* p = reinterpret_cast<std::uint8_t*>(&dib[0]);
    store_little_endian_u32(p, 40);
    store_little_endian_s32(p, 2);
    store_little_endian_s32(p, bottomUp ? 2 : -2);
    store_little_endian_u16(p, 1);
    store_little_endian_u16(p, 24);
    for (int y = 0; y < 2; ++y) {
        const int row = bottomUp ? 1 - y : y;
        for (int x = 0; x < 2; ++x) {
            for (int c = 0; c < 3; ++c) {
                dib[40 + row * 8 + x * 3 + c] = static_cast<char>(px[y * 2 + x][c]);
            }
        }
    }
    return dib;
}

const std::uint8_t kPixels[4][3] = {{0, 0, 255}, {0, 255, 0}, {255, 0, 0}, {10, 20, 30}};

void expectCanonical32(const std::string& dib)
{
    ASSERT_EQ(40u + 2 * 2 * 4, dib.size());
    const auto* p = reinterpret_cast<const std::uint8_t*>(dib.data());
    EXPECT_EQ(40u, load_little_endian_u32(p));
    EXPECT_EQ(2, load_little_endian_s32(p + 4));
    EXPECT_EQ(2, load_little_endian_s32(p + 8));
    EXPECT_EQ(32, load_little_endian_u16(p + 14));
    EXPECT_EQ(0u, load_little_endian_u32(p + 16));
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            const std::uint8_t* got = p + 40 + (1 - y) * 8 + x * 4;   // bottom-up
            for (int c = 0; c < 3; ++c) {
                EXPECT_EQ(kPixels[y * 2 + x][c], got[c]) << "x=" << x << " y=" << y;
            }
            EXPECT_EQ(255, got[3]);
        }
    }
}

} // namespace

TEST(OSXClipboardImageConverterTests, tiffRoundTrip_preservesPixelsAndOrientation)
{
    OSXClipboardImageConverter converter(CFSTR("public.tiff"), true);
    EXPECT_EQ(IClipboard::kBitmap, converter.getFormat());

    for (bool bottomUp : {true, false}) {
        std::string tiff = converter.fromIClipboard(makeDib24(bottomUp, kPixels));
        ASSERT_FALSE(tiff.empty());
        expectCanonical32(converter.toIClipboard(tiff));
    }
}

TEST(OSXClipboardImageConverterTests, readOnlyFlavor_isNotWritten)
{
    OSXClipboardImageConverter converter(CFSTR("public.png"), false);
    EXPECT_TRUE(converter.fromIClipboard(makeDib24(true, kPixels)).empty());
}

TEST(OSXClipboardImageConverterTests, badInput_returnsEmpty)
{
    OSXClipboardImageConverter converter(CFSTR("public.tiff"), true);
    std::string truncated = makeDib24(true, kPixels);
    truncated.resize(50);
    EXPECT_TRUE(converter.fromIClipboard(truncated).empty());
    EXPECT_TRUE(converter.toIClipboard("not an image").empty());
}

} // namespace inputleap
