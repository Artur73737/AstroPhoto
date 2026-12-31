#include <astro/features/telescope/serial/WinSerial.hpp>
#include <astro/features/telescope/lx200/OnStep.hpp>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <algorithm>
#include <stdexcept>
#include <system_error>
#include <chrono>
#include <thread>

namespace astro::telescope {
namespace {
// GUID_DEVCLASS_PORTS from devguid.h.
constexpr GUID portsClass{0x4d36e978,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}};

std::string utf8(const wchar_t* text) {
    const auto size = WideCharToMultiByte(CP_UTF8,0,text,-1,nullptr,0,nullptr,nullptr);
    if (size <= 1) return {};
    std::string value(size,'\0');
    WideCharToMultiByte(CP_UTF8,0,text,-1,value.data(),size,nullptr,nullptr);
    value.pop_back();
    return value;
}

bool validPort(std::string_view port) {
    return port.starts_with("COM") && port.size() >= 4 && port.size() <= 8 && port[3] != '0' &&
           port.find_first_not_of("0123456789",3) == std::string_view::npos;
}

[[noreturn]] void fail(const char* operation) {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
}

class WinSerial final : public Link {
public:
    explicit WinSerial(const std::string& path, unsigned baud)
        : handle_(CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr)) {
        if (handle_ == INVALID_HANDLE_VALUE) fail("Open mount COM port");
        try {
            DCB config{};
            config.DCBlength = sizeof(config);
            if (!GetCommState(handle_, &config)) fail("Get mount COM settings");
            config.BaudRate = baud;
            config.ByteSize = 8;
            config.Parity = NOPARITY;
            config.StopBits = ONESTOPBIT;
            config.fBinary = TRUE;
            config.fParity = FALSE;
            config.fOutxCtsFlow = FALSE;
            config.fOutxDsrFlow = FALSE;
            config.fDsrSensitivity = FALSE;
            config.fOutX = FALSE;
            config.fInX = FALSE;
            config.fNull = FALSE;
            config.fErrorChar = FALSE;
            config.fAbortOnError = FALSE;
            config.fDtrControl = DTR_CONTROL_DISABLE;
            config.fRtsControl = RTS_CONTROL_DISABLE;
            if (!SetCommState(handle_, &config)) fail("Set mount COM settings");
            COMMTIMEOUTS timeouts{0, 0, 500, 0, 500};
            if (!SetCommTimeouts(handle_, &timeouts)) fail("Set mount COM timeouts");
            // Some USB bridges deliver bytes buffered during port setup.
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            if (!PurgeComm(handle_, PURGE_RXCLEAR | PURGE_TXCLEAR)) fail("Clear mount COM buffers");
        } catch (...) {
            CloseHandle(handle_);
            throw;
        }
    }

    ~WinSerial() override { CloseHandle(handle_); }

    void write(std::string_view bytes) override {
        const auto size = static_cast<DWORD>(bytes.size());
        DWORD count{};
        if (!WriteFile(handle_, bytes.data(), size, &count, nullptr)) fail("Write mount COM port");
        if (count != size) throw std::runtime_error("Mount serial write timeout");
    }

    char read() override {
        char byte{};
        DWORD count{};
        if (!ReadFile(handle_, &byte, 1, &count, nullptr)) fail("Read mount COM port");
        if (count != 1) throw std::runtime_error("Mount serial read timeout");
        return byte;
    }
private:
    HANDLE handle_;
};
} // namespace

std::vector<SerialPortInfo> serialPorts() {
    const auto devices = SetupDiGetClassDevsW(&portsClass,nullptr,nullptr,DIGCF_PRESENT);
    if (devices == INVALID_HANDLE_VALUE) fail("List Windows COM ports");
    struct DeviceList {
        HDEVINFO devices;
        ~DeviceList() { SetupDiDestroyDeviceInfoList(devices); }
    } list{devices};
    std::vector<SerialPortInfo> ports;
    for (DWORD i = 0;; ++i) {
        SP_DEVINFO_DATA info{};
        info.cbSize = sizeof(info);
        if (!SetupDiEnumDeviceInfo(devices,i,&info)) {
            if (GetLastError() == ERROR_NO_MORE_ITEMS) break;
            fail("Enumerate Windows COM ports");
        }
        wchar_t port[32]{};
        const auto key = SetupDiOpenDevRegKey(devices,&info,DICS_FLAG_GLOBAL,0,DIREG_DEV,KEY_QUERY_VALUE);
        if (key == INVALID_HANDLE_VALUE) continue;
        DWORD bytes = sizeof(port);
        const auto result = RegGetValueW(key,nullptr,L"PortName",RRF_RT_REG_SZ,nullptr,port,&bytes);
        RegCloseKey(key);
        if (result != ERROR_SUCCESS) continue;
        auto name = utf8(port);
        if (!validPort(name)) continue;
        wchar_t friendly[512]{}, instance[512]{};
        SetupDiGetDeviceRegistryPropertyW(devices,&info,SPDRP_FRIENDLYNAME,nullptr,
            reinterpret_cast<PBYTE>(friendly),sizeof(friendly),nullptr);
        SetupDiGetDeviceInstanceIdW(devices,&info,instance,512,nullptr);
        const std::wstring_view id(instance);
        auto label = utf8(friendly);
        const bool usb = id.starts_with(L"USB\\") || id.starts_with(L"FTDIBUS\\");
        if (!std::any_of(ports.begin(),ports.end(),[&](const auto& entry) { return entry.name == name; }))
            ports.push_back({name,label.empty() ? name : std::move(label),usb});
    }
    std::sort(ports.begin(),ports.end(),[](const auto& a,const auto& b) {
        if (a.usb != b.usb) return a.usb;
        if (a.name.size() != b.name.size()) return a.name.size() < b.name.size();
        return a.name < b.name;
    });
    return ports;
}

std::unique_ptr<Link> openSerial(std::string_view port, unsigned baud) {
    if (!validPort(port) || baud < 1200 || baud > 2000000)
        throw std::invalid_argument("Enter a Windows COM port and valid baud rate");
    return std::make_unique<WinSerial>("\\\\.\\" + std::string(port), baud);
}
} // namespace astro::telescope
