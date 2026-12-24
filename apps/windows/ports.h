// Serial ports present on this PC.
#pragma once

#include <string>
#include <vector>

struct PortInfo {
    std::wstring name;   // COM3
    std::wstring label;  // COM3  USB Serial Device
};

std::vector<PortInfo> list_ports();
