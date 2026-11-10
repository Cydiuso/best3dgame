#pragma once

// Tastencodes für Input (isKeyDown, wasKeyPressed, ...): Windows-Virtual-Key-Codes, z. B. 'W', VK_SPACE, VK_SHIFT.
// Unter Windows kommen sie aus <windows.h>, sonst übersetzt das Fenster seine Tasten in dieselben Werte.
#ifdef _WIN32
#include <windows.h>
#else
enum : int {
    VK_BACK = 0x08,
    VK_TAB = 0x09,
    VK_RETURN = 0x0D,
    VK_SHIFT = 0x10,
    VK_CONTROL = 0x11,
    VK_MENU = 0x12, // Alt
    VK_ESCAPE = 0x1B,
    VK_SPACE = 0x20,
    VK_PRIOR = 0x21,
    VK_NEXT = 0x22,
    VK_END = 0x23,
    VK_HOME = 0x24,
    VK_LEFT = 0x25,
    VK_UP = 0x26,
    VK_RIGHT = 0x27,
    VK_DOWN = 0x28,
    VK_INSERT = 0x2D,
    VK_DELETE = 0x2E,
    // '0'..'9' und 'A'..'Z' wie ASCII
    VK_F1 = 0x70, // F1..F12 = 0x70..0x7B
};
#endif
