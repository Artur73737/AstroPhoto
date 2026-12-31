#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace astro::telescope {
class Link;
struct SerialPortInfo {
    std::string name, label;
    bool usb{};
};
std::vector<SerialPortInfo> serialPorts();
std::unique_ptr<Link> openSerial(std::string_view port, unsigned baud);
} // namespace astro::telescope
