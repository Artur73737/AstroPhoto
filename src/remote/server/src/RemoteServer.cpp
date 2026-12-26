#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <astro/remote/server/RemoteServer.hpp>
#include <astro/remote/authentication/RemoteAuth.hpp>
#include <astro/remote/gallery/RemoteGallery.hpp>
#include <astro/remote/media/RemoteMedia.hpp>
#include <astro/localization/messages/Localization.hpp>
#include <astro/control/queue/ControlQueue.hpp>
#include <astro/mcp/protocol/McpProtocol.hpp>
#include <ixwebsocket/IXWebSocketServer.h>
#include <ixwebsocket/IXNetSystem.h>
#include <astro/remote/server/LanDiscovery.hpp>
#include <mutex>
#include <set>
#include <condition_variable>
#include <optional>
#include <thread>
#include <atomic>
#include <fstream>
#include <map>
#include <chrono>
namespace astro::remote {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
struct Server::Impl {
    struct Client {
        explicit Client(const std::string& key) : auth(key) {}
        Session auth;
        Gallery gallery;
        Clock::time_point opened{Clock::now()}, window{opened};
        std::atomic<bool> authenticated{};
        int requests{};
        enum class Lan { None, Pending, Allow, Deny, Challenge };
        Lan lan{};
        std::string modulus;
        bool remember{};
        std::string id, address;
        struct ImageRequest {
            Json id, args;
            std::string tool;
        };
        std::mutex sendMutex, imageMutex, galleryMutex;
        std::condition_variable_any imageReady;
        std::optional<ImageRequest> image;
        bool imageActive{};
        std::string encodedKey, encodedJpeg;
        std::jthread imageWorker;
    };
    ControlQueue& control;
    const Mailbox& mailbox;
    std::filesystem::path settings;
    mutable std::mutex mutex;
    RemoteStatus state;
    std::map<ix::WebSocket*, std::shared_ptr<Client>> clients;
    std::atomic<bool> quit{};
    std::atomic<int> desired{};
    std::atomic<unsigned> generation{};
    std::thread worker;
    Clock::time_point pairingDeadline{};
    bool pairingUsed{};
    std::set<std::string> trusted;
    std::filesystem::path trustFile() const { return settings.parent_path() / "lan-phones.json"; }
    void saveTrust() {
        state.lanTrusted = !trusted.empty();
        std::ofstream file(trustFile());
        file << Json(trusted).dump();
        if (!file.flush()) state.error = "Unable to save trusted LAN phones";
    }
    Impl(ControlQueue& queue, const Mailbox& source, std::filesystem::path file)
        : control(queue), mailbox(source), settings(std::move(file)) {
        wchar_t name[256]{};
        DWORD size = static_cast<DWORD>(std::size(name));
        if (!GetComputerNameW(name, &size)) throw std::runtime_error("Cannot read computer name");
        const auto length = WideCharToMultiByte(CP_UTF8, 0, name, size, nullptr, 0, nullptr, nullptr);
        state.host.resize(length);
        WideCharToMultiByte(CP_UTF8, 0, name, size, state.host.data(), length, nullptr, nullptr);
        try {
            std::ifstream input(settings);
            Json j;
            input >> j;
            int p = j.at("port");
            if (p >= 1024 && p <= 65535) state.port = p;
        } catch (...) {
        }
        try {
            std::ifstream saved(trustFile());
            if (saved) trusted = Json::parse(saved).get<std::set<std::string>>();
            state.lanTrusted = !trusted.empty();
        } catch (...) { state.error = "Cannot read trusted LAN phones"; }
        worker = std::thread([this] { run(); });
    }
    ~Impl() {
        quit = true;
        if (worker.joinable()) worker.join();
    }
    void log(const std::string& level, const std::string& message) {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        char time[16]{};
        sprintf_s(time, "%02u:%02u:%02u", now.wHour, now.wMinute, now.wSecond);
        std::lock_guard lock(mutex);
        state.logs.push_back({time, level, message});
        if (state.logs.size() > 500) state.logs.erase(state.logs.begin());
    }
    static void englishDiagnostics(Json& value) {
        if (value.is_array()) {
            for (auto& item : value)
                englishDiagnostics(item);
            return;
        }
        if (!value.is_object()) return;
        for (auto it = value.begin(); it != value.end(); ++it) {
            if (it->is_string() && (it.key() == "detail" || it.key() == "error" || it.key() == "message" ||
                                    it.key() == "backend_status" || it.key() == "state" || it.key() == "label"))
                *it = localizeMessage(it->get<std::string>(), "en");
            else if (it->is_structured())
                englishDiagnostics(*it);
        }
    }
    Json call(const std::string& method, const Json& params) {
        auto result = Json::parse(control.request(Json{{"method", method}, {"params", params}}.dump()));
        if (method == "state" || method == "logs" || method == "command_status") englishDiagnostics(result);
        return result;
    }
    std::filesystem::path output() {
        auto j = call("config", Json::object());
        auto path = pathFromUtf8(j.at("config").at("output_directory").get<std::string>());
        return path.is_absolute() ? path : settings.parent_path() / path;
    }
    void sendControl(Client& client, ix::WebSocket& socket, const Json& response) {
        std::lock_guard lock(client.sendMutex);
        socket.sendText(client.auth.send(response).dump());
    }
    void imageLoop(Client* client, std::weak_ptr<ix::WebSocket> connection, std::stop_token stop) {
        while (!stop.stop_requested()) {
            Client::ImageRequest request;
            {
                std::unique_lock lock(client->imageMutex);
                if (!client->imageReady.wait(lock, stop, [&] { return client->image.has_value(); })) return;
                request = std::move(*client->image);
                client->image.reset();
            }
            auto socket = connection.lock();
            if (!socket) return;
            try {
                auto& [id, args, tool] = request;
                std::string jpeg;
                std::string revision;
                if (tool == "gallery_image") {
                    std::lock_guard lock(client->galleryMutex);
                    jpeg = client->gallery.image(output(), args.at("id").get<std::string>());
                } else {
                    const int maxEdge = tool == "preview_live" ? args.value("max_edge", 1024) : 1024;
                    if (maxEdge < 320 || maxEdge > 2048) throw std::invalid_argument("Invalid Live View resolution");
                    const auto source = tool == "preview_stack"          ? "stack"
                                        : tool == "preview_capture"      ? "capture"
                                        : args.value("processed", false) ? "live"
                                                                         : "raw_live";
                    LiveFrame original;
                    std::string packet;
                    std::size_t offset{};
                    Json metadata;
                    if (std::string_view(source) == "raw_live") {
                        original = mailbox.livePreview();
                        if (original.jpeg.empty()) throw std::runtime_error("No active Live View frame");
                        revision = std::to_string(original.revision);
                    } else {
                        packet = control.request(
                            Json{{"method", "remote_preview"}, {"params", {{"source", source}}}}.dump(),
                            std::chrono::seconds(2), ControlQueue::Priority::Preview);
                        const auto newline = packet.find('\n');
                        if (newline == std::string::npos) throw std::runtime_error("Missing preview metadata");
                        offset = newline + 1;
                        metadata = Json::parse(packet.substr(0, newline));
                        revision = metadata.at("revision").dump();
                        if (metadata.contains("render_revision")) revision += ":" + metadata.at("render_revision").dump();
                    }
                    if (tool == "preview_live" && args.value("after_revision", std::string{}) == revision) {
                        {
                            std::lock_guard lock(client->imageMutex);
                            client->imageActive = false;
                        }
                        if (!stop.stop_requested())
                            sendControl(*client, *socket, {{"id", id}, {"image_unchanged", true}});
                        continue;
                    }
                    const auto cacheKey = std::string(source) + ":" + std::to_string(maxEdge) + ":" + revision;
                    if (cacheKey == client->encodedKey)
                        jpeg = client->encodedJpeg;
                    else {
                        if (!original.jpeg.empty()) {
                            jpeg = cameraJpeg({reinterpret_cast<const char*>(original.jpeg.data()), original.jpeg.size()},
                                              original, maxEdge);
                        } else {
                            PreviewPixels pixels;
                            pixels.width = metadata.at("width");
                            pixels.height = metadata.at("height");
                            pixels.rgba.assign(packet.begin() + offset, packet.end());
                            jpeg = previewJpeg(std::move(pixels), maxEdge);
                        }
                        client->encodedKey = cacheKey;
                        client->encodedJpeg = jpeg;
                    }
                }
                if (stop.stop_requested()) return;
                std::lock_guard lock(client->sendMutex);
                if (socket->bufferedAmount() != 0) throw std::runtime_error("Preview skipped while socket is busy");
                {
                    std::lock_guard imageLock(client->imageMutex);
                    client->imageActive = false;
                }
                socket->sendBinary(client->auth.sendImage(
                    {{"id", id}, {"mime_type", "image/jpeg"}, {"revision", revision}}, jpeg));
            } catch (const std::exception& e) {
                {
                    std::lock_guard lock(client->imageMutex);
                    client->imageActive = false;
                }
                if (!stop.stop_requested())
                    sendControl(*client, *socket, {{"id", request.id}, {"error", localizeMessage(e.what(), "en")}});
            }
        }
    }
    void message(const std::shared_ptr<ix::ConnectionState>& connection, ix::WebSocket& socket,
                 const ix::WebSocketMessagePtr& msg, const std::string& key,
                 const std::weak_ptr<ix::WebSocket>& connectionSocket) {
        if (msg->type == ix::WebSocketMessageType::Open) {
            if (msg->openInfo.uri != "/astrophoto" ||
                (msg->openInfo.headers.count("Origin") && !msg->openInfo.headers.at("Origin").empty())) {
                socket.close(1008, "Native clients only");
                return;
            }
            auto client = std::make_shared<Client>(key);
            client->imageWorker = std::jthread([this, raw = client.get(), connectionSocket](std::stop_token stop) {
                imageLoop(raw, connectionSocket, stop);
            });
            client->id = connection->getId();
            client->address = connection->getRemoteIp();
            {
                std::lock_guard lock(mutex);
                clients[&socket] = client;
            }
            socket.sendText(client->auth.challenge(state.host).dump());
            return;
        }
        std::shared_ptr<Client> client;
        {
            std::lock_guard lock(mutex);
            auto it = clients.find(&socket);
            if (it != clients.end()) client = it->second;
        }
        if (!client) return;
        if (msg->type == ix::WebSocketMessageType::Close || msg->type == ix::WebSocketMessageType::Error) {
            {
                std::lock_guard lock(mutex);
                if (state.lanRequest.id == client->id) state.lanRequest = {};
                clients.erase(&socket);
                std::erase_if(state.peers, [&](const auto& peer) { return peer.id == client->id; });
            }
            if (client->authenticated) log("Info", "Device disconnected: " + client->auth.device());
            return;
        }
        if (msg->type != ix::WebSocketMessageType::Message) return;
        try {
            if (msg->binary || msg->str.size() > 1024 * 1024) throw std::runtime_error("Invalid request size or type");
            const auto now = Clock::now();
            if (now - client->window > std::chrono::seconds(1)) {
                client->window = now;
                client->requests = 0;
            }
            if (++client->requests > 120) throw std::runtime_error("Request rate exceeded");
            const auto wire = Json::parse(msg->str);
            if (!client->authenticated) {
                {
                    std::lock_guard lock(mutex);
                    using Lan = Client::Lan;
                    if (wire.value("type", "") == "lan_pair" && client->lan == Lan::None) {
                        in_addr addr{};
                        auto name = wire.at("device_name").get<std::string>();
                        if (msg->str.size() > 1024 || inet_pton(AF_INET, client->address.c_str(), &addr) != 1 ||
                            !lanAddress(addr) || name.empty() || name.size() > 96 ||
                            std::any_of(name.begin(), name.end(), [](unsigned char ch){ return ch < 32 || ch == 127; }))
                            throw std::runtime_error("Invalid LAN request");
                        auto encoded = wire.at("modulus").get<std::string>();
                        auto modulus = base64Decode(encoded);
                        if (modulus.size() != 256 || base64Encode(modulus) != encoded)
                            throw std::runtime_error("Invalid LAN key");
                        client->modulus = encoded;
                        if (trusted.contains(encoded)) client->lan = Lan::Allow;
                        else {
                            if (!state.lanRequest.id.empty() || trusted.size() >= 32)
                                throw std::runtime_error("LAN pairing busy or device limit reached");
                            state.lanRequest = {client->id, name + "  [" + hmac("AstroPhoto LAN", encoded).substr(0, 12) + "]", client->address};
                            client->lan = Lan::Pending;
                        }
                        return;
                    }
                    if (client->lan != Lan::None && client->lan != Lan::Challenge)
                        throw std::runtime_error("Awaiting PC approval");
                    if (client->lan == Lan::None && (pairingUsed || Clock::now() > pairingDeadline))
                        throw std::runtime_error("Pairing QR expired or already used; generate a new QR on the PC");
                    client->auth.authenticate(wire);
                    client->authenticated = true;
                    if (client->lan == Lan::None) {
                        pairingUsed = true;
                        state.token.clear();
                        state.pairingSeconds = 0;
                    } else if (client->remember) {
                        trusted.insert(client->modulus);
                        saveTrust();
                    }
                    state.peers.push_back({client->id, client->auth.device(), client->address});
                }
                socket.sendText(
                    client->auth
                        .send({{"type", "authenticated"}, {"server_name", state.host}, {"version", kProtocolVersion}})
                        .dump());
                log("Info", "Device authenticated: " + client->auth.device() + " (" + client->address + ")");
                return;
            }
            auto request = client->auth.receive(wire);
            const auto id = request.at("id");
            Json response{{"id", id}};
            try {
                const auto tool = request.at("tool").get<std::string>();
                const auto args = request.value("arguments", Json::object());
                if (tool == "gallery_list") {
                    std::lock_guard lock(client->galleryMutex);
                    response["result"] = client->gallery.list(output());
                } else if (tool == "preview_live" || tool == "preview_capture" || tool == "preview_stack" ||
                         tool == "gallery_image") {
                    {
                        std::lock_guard lock(client->imageMutex);
                        if (client->imageActive) throw std::runtime_error("Preview request already pending");
                        client->image = Client::ImageRequest{id, args, tool};
                        client->imageActive = true;
                    }
                    client->imageReady.notify_one();
                    return;
                } else {
                    mcp::Protocol protocol(
                        [this](const auto& method, const auto& params) { return call(method, params); },
                        [] { return Json{{"running", true}}; });
                    if (tool == "tools")
                        response["result"] = protocol.tools();
                    else {
                        auto reply = protocol.dispatch({{"jsonrpc", "2.0"},
                                                        {"id", id},
                                                        {"method", "tools/call"},
                                                        {"params", {{"name", tool}, {"arguments", args}}}});
                        if (!reply) throw std::runtime_error("Missing command response");
                        if (reply->contains("error"))
                            throw std::runtime_error((*reply)["error"].at("message").get<std::string>());
                        auto result = reply->at("result");
                        if (result.value("isError", false))
                            throw std::runtime_error(result.at("content").at(0).at("text").get<std::string>());
                        response["result"] =
                            result.contains("structuredContent") ? result["structuredContent"] : result;
                    }
                }
            } catch (const std::exception& e) {
                response["error"] = localizeMessage(e.what(), "en");
                log("Warning", std::string("Request failed: ") + e.what());
            }
            if (socket.bufferedAmount() > 16 * 1024 * 1024)
                throw std::runtime_error("Client cannot keep up with preview stream");
            sendControl(*client, socket, response);
        } catch (const std::exception& e) {
            log("Warning", std::string("Connection rejected: ") + e.what());
            socket.close(1008, "Invalid or unauthorized request");
        }
    }
    void run() {
        ix::initNetSystem();
        std::unique_ptr<ix::WebSocketServer> server;
        LanDiscovery discovery;
        unsigned revision{};
        int active{};
        while (!quit) {
            const int port = desired.load();
            const auto next = generation.load();
            if (active != port || revision != next) {
                {
                    std::lock_guard lock(mutex);
                    state.busy = true;
                }
                discovery.stop();
                if (server) {
                    server->stop();
                    server.reset();
                    log("Info", "WebSocket server stopped");
                }
                {
                    std::lock_guard lock(mutex);
                    state.running = false;
                    state.lanRequest = {};
                    state.lanDiscovery = false;
                    state.peers.clear();
                    clients.clear();
                    state.token.clear();
                    state.addresses.clear();
                }
                active = port;
                revision = next;
                if (port) try {
                        const auto key = randomSecret();
                        server = std::make_unique<ix::WebSocketServer>(port, "0.0.0.0", 4, 4, 5, AF_INET, 15);
                        server->disablePerMessageDeflate();
                        server->setOnConnectionCallback([this, key](std::weak_ptr<ix::WebSocket> weak, auto connection) {
                            const auto socket = weak.lock();
                            if (!socket) return;
                            socket->setOnMessageCallback([this, key, weak, connection](const auto& msg) {
                                if (auto active = weak.lock()) message(connection, *active, msg, key, weak);
                            });
                        });
                        auto result = server->listen();
                        if (!result.first) throw std::runtime_error(result.second);
                        std::vector<std::pair<int, std::string>> ranked;
                        ULONG bufferSize = 16384;
                        std::vector<unsigned char> adapters(bufferSize);
                        ULONG adapterResult{};
                        for (int attempt = 0; attempt < 3; ++attempt) {
                            adapterResult = GetAdaptersAddresses(
                                AF_INET, GAA_FLAG_INCLUDE_GATEWAYS, nullptr,
                                reinterpret_cast<IP_ADAPTER_ADDRESSES*>(adapters.data()), &bufferSize);
                            if (adapterResult != ERROR_BUFFER_OVERFLOW) break;
                            adapters.resize(bufferSize);
                        }
                        if (adapterResult != NO_ERROR)
                            throw std::runtime_error("Cannot enumerate local network interfaces");
                        for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(adapters.data()); adapter;
                             adapter = adapter->Next) {
                            if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
                                continue;
                            for (auto* entry = adapter->FirstUnicastAddress; entry; entry = entry->Next) {
                                if (entry->Address.lpSockaddr->sa_family != AF_INET) continue;
                                const auto* address =
                                    &reinterpret_cast<sockaddr_in*>(entry->Address.lpSockaddr)->sin_addr;
                                const auto ipValue = ntohl(address->s_addr);
                                if (!((ipValue >> 24) == 10 || (ipValue >> 20) == 0xac1 || (ipValue >> 16) == 0xc0a8))
                                    continue;
                                char ip[INET_ADDRSTRLEN]{};
                                inet_ntop(AF_INET, address, ip, sizeof(ip));
                                ranked.emplace_back(
                                    adapter->IfType == IF_TYPE_IEEE80211 ? 0
                                    : adapter->FirstGatewayAddress       ? 1
                                                                         : 2,
                                    "ws://" + std::string(ip) + ":" + std::to_string(port) + "/astrophoto");
                            }
                        }
                        std::sort(ranked.begin(), ranked.end());
                        std::vector<std::string> addresses;
                        for (const auto& [rank, address] : ranked) {
                            (void)rank;
                            addresses.push_back(address);
                        }
                        {
                            std::lock_guard lock(mutex);
                            state.lanDiscovery = discovery.start();
                            state.port = port;
                            state.token = key;
                            state.addresses = std::move(addresses);
                            state.running = true;
                            state.error.clear();
                            pairingUsed = false;
                            pairingDeadline = Clock::now() + std::chrono::seconds(120);
                            state.pairingSeconds = 120;
                        }
                        server->start();
                        std::ofstream file(settings);
                        file << Json{{"port", port}}.dump(2);
                        if (!file) log("Warning", "Could not save server port");
                        log("Info", "WebSocket server listening on port " + std::to_string(port));
                    } catch (const std::exception& e) {
                        discovery.stop();
                        if (server) {
                            server->stop();
                            server.reset();
                        }
                        {
                            std::lock_guard lock(mutex);
                            state.running = false;
                            state.lanDiscovery = false;
                            state.token.clear();
                            state.error = e.what();
                        }
                        log("Error", e.what());
                    }
                {
                    std::lock_guard lock(mutex);
                    state.busy = false;
                }
            }
            {
                std::lock_guard lock(mutex);
                state.pairingSeconds =
                    state.running && !pairingUsed
                        ? std::max(0,
                                   int(std::chrono::duration_cast<std::chrono::seconds>(pairingDeadline - Clock::now())
                                           .count()))
                        : 0;
                if (!state.pairingSeconds) state.token.clear();
            }
            if (server) discovery.poll(active, state.host);
            if (server)
                for (const auto& socket : server->getClients()) {
                    using Lan = Client::Lan;
                    std::string reply;
                    bool expired = false, denied = false;
                    {
                        std::lock_guard lock(mutex);
                        auto it = clients.find(socket.get());
                        if (it == clients.end() || it->second->authenticated) continue;
                        auto& c = *it->second;
                        expired = Clock::now() - c.opened > std::chrono::seconds(c.lan == Lan::Pending ? 60 : 8);
                        if (c.lan == Lan::Allow) {
                            try {
                                const auto secret = randomSecret();
                                c.auth = Session(secret);
                                auto challenge = c.auth.challenge(state.host);
                                challenge["wrapped"] = wrapLanSecret(base64Decode(c.modulus), secret);
                                reply = challenge.dump();
                                c.opened = Clock::now();
                                c.lan = Lan::Challenge;
                                expired = false;
                            } catch (...) { c.lan = Lan::Deny; }
                        }
                        denied = c.lan == Lan::Deny;
                    }
                    if (expired || denied) socket->close(1008, denied ? "LAN pairing denied" : "Authentication timeout");
                    else if (!reply.empty()) socket->sendText(reply);
                }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        discovery.stop();
        if (server) server->stop();
        ix::uninitNetSystem();
    }
};
Server::Server(ControlQueue& queue, const Mailbox& mailbox, const std::filesystem::path& settings)
    : impl_(std::make_unique<Impl>(queue, mailbox, settings)) {}
Server::~Server() = default;
void Server::start(int port) {
    if (port < 1024 || port > 65535) return;
    impl_->desired = port;
    ++impl_->generation;
}
void Server::stop() {
    impl_->desired = 0;
    ++impl_->generation;
}
void Server::rotateSecret() {
    ++impl_->generation;
}
void Server::answerLan(const std::string& id, bool allow) {
    std::lock_guard lock(impl_->mutex);
    if (id.empty() || id != impl_->state.lanRequest.id) return;
    for (auto& [socket, c] : impl_->clients)
        if (c->id == id && c->lan == Impl::Client::Lan::Pending) {
            c->lan = allow ? Impl::Client::Lan::Allow : Impl::Client::Lan::Deny;
            c->remember = allow;
        }
    impl_->state.lanRequest = {};
}
void Server::forgetLan() {
    std::lock_guard lock(impl_->mutex);
    impl_->trusted.clear();
    impl_->saveTrust();
    for (auto& [socket, c] : impl_->clients) c->remember = false;
    ++impl_->generation;
}
RemoteStatus Server::status() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->state;
}
}  // namespace astro::remote
