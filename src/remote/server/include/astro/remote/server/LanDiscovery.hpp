#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <astro/remote/authentication/RemoteAuth.hpp>
#include <stdexcept>
#include <string_view>

namespace astro::remote {
inline bool lanAddress(const in_addr& address) {
    const auto ip = ntohl(address.s_addr);
    return (ip >> 24) == 10 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8 ||
           (ip >> 16) == 0xa9fe || (ip >> 24) == 127;
}

// UDP only advertises the TCP port. Neither the QR nor the LAN session key is advertised.
struct LanDiscovery {
    SOCKET fd{INVALID_SOCKET};
    ~LanDiscovery() { stop(); }
    void stop() {
        if (fd != INVALID_SOCKET) closesocket(fd);
        fd = INVALID_SOCKET;
    }
    bool start() {
        stop();
        fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (fd == INVALID_SOCKET) return false;
        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_port = htons(47655);
        u_long nonblocking = 1;
        if (ioctlsocket(fd, FIONBIO, &nonblocking) || bind(fd, (sockaddr*)&local, sizeof(local))) stop();
        return fd != INVALID_SOCKET;
    }
    void poll(int port, const std::string& host) const {
        if (fd == INVALID_SOCKET) return;
        for (int i = 0; i < 8; ++i) {
            sockaddr_in peer{};
            int len = sizeof(peer);
            char packet[128];
            int n = recvfrom(fd, packet, sizeof(packet), 0, (sockaddr*)&peer, &len);
            if (n < 0) return;
            if (!lanAddress(peer.sin_addr)) continue;
            const std::string query(packet, n);
            constexpr std::string_view prefix = "ASTROPHOTO_DISCOVER_1 ";
            if (!query.starts_with(prefix) || query.size() != prefix.size() + 32 ||
                query.find_first_not_of("0123456789abcdef", prefix.size()) != std::string::npos) continue;
            const auto response = "ASTROPHOTO_SERVER_1 " + query.substr(prefix.size()) + " " +
                                  std::to_string(port) + " " + host;
            sendto(fd, response.data(), static_cast<int>(response.size()), 0, (sockaddr*)&peer, len);
        }
    }
};

// Android supplies a 2048-bit RSA modulus with fixed public exponent 65537.
inline std::string wrapLanSecret(const std::string& modulus, const std::string& secret) {
    struct Handles {
        BCRYPT_ALG_HANDLE alg{};
        BCRYPT_KEY_HANDLE key{};
        ~Handles() {
            if (key) BCryptDestroyKey(key);
            if (alg) BCryptCloseAlgorithmProvider(alg, 0);
        }
    } h;
    auto check = [](NTSTATUS result) {
        if (result < 0) throw std::runtime_error("Invalid LAN public key");
    };
    if (modulus.size() != 256 || !(modulus.front() & 128) || !(modulus.back() & 1))
        throw std::invalid_argument("Invalid LAN key");
    check(BCryptOpenAlgorithmProvider(&h.alg, BCRYPT_RSA_ALGORITHM, nullptr, 0));
    BCRYPT_RSAKEY_BLOB header{BCRYPT_RSAPUBLIC_MAGIC, 2048, 3, 256, 0, 0};
    std::string blob(reinterpret_cast<const char*>(&header), sizeof(header));
    blob.append("\x01\x00\x01", 3).append(modulus);
    check(BCryptImportKeyPair(h.alg, nullptr, BCRYPT_RSAPUBLIC_BLOB, &h.key,
                              (PUCHAR)blob.data(), static_cast<ULONG>(blob.size()), 0));
    BCRYPT_OAEP_PADDING_INFO padding{BCRYPT_SHA256_ALGORITHM, nullptr, 0};
    std::string encrypted(256, '\0');
    ULONG size{};
    check(BCryptEncrypt(h.key, (PUCHAR)secret.data(), static_cast<ULONG>(secret.size()), &padding,
                        nullptr, 0, (PUCHAR)encrypted.data(), 256, &size, BCRYPT_PAD_OAEP));
    encrypted.resize(size);
    return base64Encode(encrypted);
}
}  // namespace astro::remote
