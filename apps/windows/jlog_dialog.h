// Asks where JLOG is: on this PC, or on another one of the LAN.
#pragma once

#include <windows.h>

#include <string>

#include "theme.h"

struct JlogTarget {
    bool lan = false;
    std::wstring code;     // as typed, but correct when lan is set
    std::wstring address;  // empty: search
};

// False when the user cancelled.
bool ask_jlog_target(HWND owner, HINSTANCE inst, const Theme& theme, JlogTarget& target);
