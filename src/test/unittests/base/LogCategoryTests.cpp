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

#include "base/Log.h"

#include <gtest/gtest.h>

using namespace inputleap;

TEST(LogCategoryTests, parseCategories)
{
    EXPECT_EQ(0u, Log::parseCategories(nullptr));
    EXPECT_EQ(0u, Log::parseCategories(""));
    EXPECT_EQ(unsigned(Log::kKeyboard), Log::parseCategories("keyboard"));
    EXPECT_EQ(unsigned(Log::kKeyboard | Log::kNetwork | Log::kScreen),
              Log::parseCategories("keyboard, bogus,network,,screen"));
    EXPECT_EQ(unsigned(Log::kMouse | Log::kClipboard), Log::parseCategories("mouse,clipboard"));
}

TEST(LogCategoryTests, categoriesForFile)
{
    // keyboard-only files, any path style
    EXPECT_EQ(unsigned(Log::kKeyboard),
              Log::categoriesForFile("/src/lib/platform/OSXKeyState.cpp", kDEBUG2));
    EXPECT_EQ(unsigned(Log::kKeyboard),
              Log::categoriesForFile("C:\\src\\lib\\platform\\MSWindowsKeyState.cpp", kDEBUG1));
    EXPECT_EQ(unsigned(Log::kClipboard),
              Log::categoriesForFile("src/lib/platform/MSWindowsClipboard.cpp", kDEBUG));

    // mixed files: everything at DEBUG1, only mouse at DEBUG2
    unsigned screen = Log::categoriesForFile("/a/OSXScreen.mm", kDEBUG1);
    EXPECT_TRUE(screen & Log::kKeyboard);
    EXPECT_TRUE(screen & Log::kScreen);
    EXPECT_EQ(unsigned(Log::kMouse), Log::categoriesForFile("/a/OSXScreen.mm", kDEBUG2));
    EXPECT_EQ(unsigned(Log::kScreen), Log::categoriesForFile("/a/MSWindowsScreenSaver.cpp", kDEBUG));
    EXPECT_TRUE(Log::categoriesForFile("/a/server/Server.cpp", kDEBUG1) & Log::kKeyboard);
    EXPECT_TRUE(Log::categoriesForFile("/a/client/ServerProxy.cpp", kDEBUG1) & Log::kNetwork);
    EXPECT_EQ(unsigned(Log::kNetwork), Log::categoriesForFile("/a/client/Client.cpp", kDEBUG));

    // not categorized, too verbose, or no file
    EXPECT_EQ(0u, Log::categoriesForFile("/a/ipc/IpcServer.cpp", kDEBUG));
    EXPECT_EQ(0u, Log::categoriesForFile("/a/server/ServerApp.cpp", kDEBUG));
    EXPECT_EQ(0u, Log::categoriesForFile("/a/OSXKeyState.cpp", kDEBUG3));
    EXPECT_EQ(0u, Log::categoriesForFile(nullptr, kDEBUG));
}
