/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#pragma once

// macOS shortcut 61, "Select next source in Input menu" (the user's Caps Lock, via Karabiner F18).
// The server turns it off while a remote screen is controlled. Nothing saves that change, but it
// lasts until logout, so a server that is killed or crashes on the remote screen would leave the
// Mac's language key dead. A marker file records "we turned it off" so the next server start, or
// the GUI after the server stopped, turns it back on.

#include <ApplicationServices/ApplicationServices.h>

#include <cstdio>
#include <string>
#include <unistd.h>

extern "C" {
CGError CGSSetSymbolicHotKeyEnabled(int hotKey, bool enabled);
bool CGSIsSymbolicHotKeyEnabled(int hotKey);
}

namespace inputleap {

constexpr int kInputSourceHotKey = 61;

inline std::string inputSourceHotKeyMarker()
{
    return "/tmp/inputleap-input-source-hotkey-off-" + std::to_string(getuid());
}

// true if it was on and is now off
inline bool disableInputSourceHotKey()
{
    if (!CGSIsSymbolicHotKeyEnabled(kInputSourceHotKey)) {
        return false;
    }
    // marker first: if we die between the two calls, the shortcut is still restored
    if (FILE* f = std::fopen(inputSourceHotKeyMarker().c_str(), "w")) {
        std::fclose(f);
    }
    CGSSetSymbolicHotKeyEnabled(kInputSourceHotKey, false);
    return true;
}

// turns it back on only if we turned it off (the marker exists), never a user's own choice
inline void restoreInputSourceHotKeyIfOff()
{
    if (access(inputSourceHotKeyMarker().c_str(), F_OK) == 0) {
        CGSSetSymbolicHotKeyEnabled(kInputSourceHotKey, true);
        std::remove(inputSourceHotKeyMarker().c_str());
    }
}

} // namespace inputleap
