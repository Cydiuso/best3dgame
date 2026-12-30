#pragma once

// Key codes for Input (isKeyDown, wasKeyPressed, ...): Windows virtual key codes, e.g. 'W', VK_SPACE, VK_SHIFT. On
// Windows they come from <windows.h>, otherwise the window translates its keys into the same values.
#ifdef _WIN32
#include <windows.h>
#else
enum : int {
    VK_MBUTTON = 0x04,  // middle button of the mouse (arrives as a key, like the side buttons)
    VK_XBUTTON1 = 0x05, // side buttons of the mouse: back
    VK_XBUTTON2 = 0x06, // ... and forward (they arrive as keys: wasKeyPressed)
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
    VK_NUMPAD0 = 0x60, // number pad 0..9 = 0x60..0x69
    // '0'..'9' and 'A'..'Z' as in ASCII
    VK_F1 = 0x70, // F1..F12 = 0x70..0x7B
    VK_OEM_PLUS = 0xBB,  // the key "+"
    VK_OEM_MINUS = 0xBD, // the key "-"
    VK_OEM_2 = 0xBF,     // the key "#" of a German keyboard, "/" of an American one
    VK_OEM_4 = 0xDB,     // the key "[" of an American keyboard
    VK_OEM_6 = 0xDD,     // the key "]" of an American keyboard
};
#endif
