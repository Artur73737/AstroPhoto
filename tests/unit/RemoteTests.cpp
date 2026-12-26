#define NOMINMAX
#include <windows.h>
#include <astro/remote/authentication/RemoteAuth.hpp>
#include <astro/remote/media/RemoteMedia.hpp>
#include <astro/remote/gallery/RemoteGallery.hpp>
#include <astro/remote/server/RemoteServer.hpp>
#include <astro/control/queue/ControlQueue.hpp>
#include <ixwebsocket/IXWebSocket.h>
#include <ixwebsocket/IXGetFreePort.h>
#include <gtest/gtest.h>
#include <fstream>
#include <condition_variable>
#include <thread>
using namespace astro::remote;
using namespace std::string_literals;
using Json = nlohmann::json;
namespace {
Json proof(Session& session, const std::string& key, const std::string& name = "Integration client") {
    auto challenge = session.challenge("Computer");
    return {{"type", "authenticate"},
            {"device_name", name},
            {"proof", hmac(key, "auth\n" + challenge.at("nonce").get<std::string>() + "\n" + name)}};
}
Json packet(Session& session, const std::string& key, std::uint64_t sequence, const Json& body) {
    const auto nonce = session.challenge("Computer").at("nonce").get<std::string>();
    const auto payload = base64Encode(seal(sessionEncryptionKey(key, nonce), Channel::Client, sequence, body.dump()));
    return {{"seq", sequence},
            {"payload", payload},
            {"mac", hmac(key, "client\n" + nonce + "\n" + std::to_string(sequence) + "\n" + payload)}};
}
Json decrypt(const Json& wire, const std::string& key, const std::string& nonce, Channel channel = Channel::Server) {
    return Json::parse(open(sessionEncryptionKey(key, nonce), channel, wire.at("seq").get<std::uint64_t>(),
                            base64Decode(wire.at("payload").get<std::string>())));
}
template <class F>
bool eventually(F predicate) {
    for (int i = 0; i < 200; ++i) {
        if (predicate()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}
}  // namespace
TEST(RemoteAuth, Rfc4231HmacVector) {
    EXPECT_EQ(hmac(std::string(20, '\x0b'), "Hi There"),
              "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
}
TEST(RemoteAuth, WrongKeyAndEmptyDeviceRejected) {
    Session s(randomSecret());
    EXPECT_THROW(s.authenticate(proof(s, randomSecret())), std::runtime_error);
    EXPECT_FALSE(s.authenticated());
    EXPECT_THROW(s.authenticate(proof(s, "wrong", "")), std::runtime_error);
}
TEST(RemoteAuth, RejectsReplayTamperingReflectionAndOtherConnection) {
    const auto key = randomSecret();
    Session s(key), other(key);
    s.authenticate(proof(s, key));
    other.authenticate(proof(other, key));
    const auto wire = packet(s, key, 1, {{"tool", "get_state"}});
    EXPECT_EQ(s.receive(wire).at("tool"), "get_state");
    EXPECT_THROW(s.receive(wire), std::runtime_error);
    EXPECT_THROW(other.receive(wire), std::runtime_error);
    auto altered = packet(s, key, 2, {{"tool", "capture_single"}});
    altered["payload"] = "{}";
    EXPECT_THROW(s.receive(altered), std::runtime_error);
    EXPECT_THROW(s.receive(s.send({{"tool", "get_state"}})), std::runtime_error);
}
TEST(RemoteAuth, BinaryFrameSignedWithSameMonotonicSequence) {
    const auto key = randomSecret();
    Session s(key);
    s.authenticate(proof(s, key));
    s.send({{"type", "authenticated"}});
    const std::string jpeg = "\xff\xd8payload\0withnull"s;
    const auto binary = s.sendImage({{"id", 19}, {"mime_type", "image/jpeg"}}, jpeg);
    unsigned length{};
    for (int i = 0; i < 4; ++i)
        length = (length << 8) | static_cast<unsigned char>(binary[i]);
    auto header = Json::parse(binary.substr(4, length));
    EXPECT_EQ(header.at("seq"), 2);
    const auto nonce = s.challenge("Computer").at("nonce").get<std::string>();
    const auto sessionKey = sessionEncryptionKey(key, nonce);
    const auto body = header.at("payload").get<std::string>();
    const auto pixels = binary.substr(4 + length);
    EXPECT_EQ(header.at("mac"), hmac(key, "server-image\n" + nonce + "\n2\n" + body + "\n" + pixels));
    EXPECT_EQ(open(sessionKey, Channel::ServerImagePixels, 2, pixels), jpeg);
    EXPECT_EQ(decrypt(header, key, nonce, Channel::ServerImageHeader).at("id"), 19);
    EXPECT_EQ(pixels.find("payload"), std::string::npos);
    EXPECT_EQ(s.send({{"done", true}}).at("seq"), 3);
}
TEST(RemoteAuth, Base64RoundTripsAllLengths) {
    std::string bytes;
    for (int i = 0; i < 300; ++i) {
        bytes.push_back(static_cast<char>(i * 37));
        EXPECT_EQ(base64Decode(base64Encode(bytes)), bytes);
    }
    EXPECT_EQ(base64Encode("foobar"), "Zm9vYmFy");
    EXPECT_EQ(base64Encode("fo"), "Zm8=");
    EXPECT_THROW(base64Decode("Zm9"), std::runtime_error);
}
TEST(RemoteAuth, AesGcmMatchesNistVectorAndRejectsTampering) {
    // NIST GCM test case 14: 256-bit zero key, zero IV, one zero block.
    const std::string key(32, '\0'), zeros(16, '\0');
    auto sealed = seal(key, static_cast<Channel>(0), 0, zeros);
    // Our AAD differs from the vector, so only the keystream (ciphertext) is compared.
    ASSERT_EQ(sealed.size(), 32u);
    EXPECT_EQ(base64Encode(sealed.substr(0, 16)), "zqdAPU1ga24HTsXTuvOdGA==");
    EXPECT_EQ(open(key, static_cast<Channel>(0), 0, sealed), zeros);
    EXPECT_THROW(open(key, static_cast<Channel>(0), 1, sealed), std::runtime_error);
    EXPECT_THROW(open(key, Channel::Client, 0, sealed), std::runtime_error);
    sealed[3] ^= 1;
    EXPECT_THROW(open(key, static_cast<Channel>(0), 0, sealed), std::runtime_error);
}
TEST(RemoteAuth, PayloadsAreEncryptedOnTheWire) {
    const auto key = randomSecret();
    Session s(key);
    s.authenticate(proof(s, key));
    const auto wire = s.send({{"secret", "M42 orion"}});
    EXPECT_EQ(wire.dump().find("orion"), std::string::npos);
    EXPECT_EQ(decrypt(wire, key, s.challenge("Computer").at("nonce").get<std::string>()).at("secret"), "M42 orion");
}
TEST(RemoteMedia, JpegIsBoundedAndDecodableOffUiThread) {
    astro::PreviewPixels pixels;
    pixels.width = 2200;
    pixels.height = 1200;
    pixels.rgba.resize(std::size_t(pixels.width) * pixels.height * 4, 128);
    const auto jpeg = previewJpeg(std::move(pixels));
    ASSERT_LT(jpeg.size(), 4 * 1024 * 1024u);
    ASSERT_EQ(static_cast<unsigned char>(jpeg[0]), 0xff);
    const auto encoded = cameraJpeg(jpeg);
    ASSERT_FALSE(encoded.empty());
    const auto lower = cameraJpeg(jpeg, {}, 640);
    const auto higher = cameraJpeg(jpeg, {}, 2048);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const auto decoded = astro::decodeImage({encoded.begin(), encoded.end()});
    const auto lowerDecoded = astro::decodeImage({lower.begin(), lower.end()});
    const auto higherDecoded = astro::decodeImage({higher.begin(), higher.end()});
    CoUninitialize();
    EXPECT_EQ(decoded.width, 1024);
    EXPECT_LE(decoded.height, 1024);
    EXPECT_EQ(lowerDecoded.width, 640);
    EXPECT_EQ(lowerDecoded.height, decoded.height * 640 / decoded.width);
    EXPECT_EQ(higherDecoded.width, decoded.width);
    EXPECT_EQ(higherDecoded.height, decoded.height);
}
TEST(RemoteGallery, OnlyListedFilesWithinCurrentOutputFolderCanBeOpened) {
    auto directory = std::filesystem::temp_directory_path() / randomSecret();
    std::filesystem::create_directories(directory);
    struct Cleanup {
        std::filesystem::path p;
        ~Cleanup() { std::filesystem::remove_all(p); }
    } cleanup{directory};
    std::ofstream(directory / "metadata.json") << "{}";
    Gallery gallery;
    EXPECT_TRUE(gallery.list(directory).at("items").empty());
    EXPECT_THROW(gallery.image(directory, "../outside.jpg"), std::runtime_error);
    astro::PreviewPixels pixels;
    pixels.width = 8;
    pixels.height = 8;
    pixels.rgba.resize(8 * 8 * 4, 100);
    auto jpeg = previewJpeg(std::move(pixels));
    std::ofstream file(directory / "capture.jpg", std::ios::binary);
    file.write(jpeg.data(), jpeg.size());
    file.close();
    auto listing = gallery.list(directory);
    ASSERT_EQ(listing.at("items").size(), 1);
    auto id = listing["items"][0]["id"].get<std::string>();
    EXPECT_FALSE(gallery.image(directory, id).empty());
    EXPECT_THROW(gallery.image(directory / "different", id), std::runtime_error);
}
TEST(RemoteMedia, PreservesCameraModulePreviewCropForTenTimesZoom) {
    astro::PreviewPixels pixels;
    pixels.width = 800;
    pixels.height = 600;
    pixels.rgba.resize(800 * 600 * 4, 100);
    auto jpeg = previewJpeg(std::move(pixels));
    astro::LiveFrame frame;
    frame.previewRegion.x = .25;
    frame.previewRegion.y = .25;
    frame.previewRegion.width = .5;
    frame.previewRegion.height = .5;
    const auto cropped = cameraJpeg(jpeg, frame);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto decoded = astro::decodeImage({cropped.begin(), cropped.end()});
    CoUninitialize();
    EXPECT_EQ(decoded.width, 400);
    EXPECT_EQ(decoded.height, 300);
}
TEST(RemoteServer, RealSocketPairingCatalogReplayAndRestart) {
    astro::ControlQueue queue;
    auto settings = std::filesystem::temp_directory_path() / (randomSecret() + ".json");
    astro::Mailbox mailbox;
    Server server(queue, mailbox, settings);
    const int port = ix::getFreePort();
    server.start(port);
    ASSERT_TRUE(eventually([&] { return server.status().running; })) << server.status().error;
    const auto key = server.status().token;
    ix::WebSocket socket;
    socket.disableAutomaticReconnection();
    socket.setExtraHeaders({{"Origin", ""}});
    socket.setUrl("ws://127.0.0.1:" + std::to_string(port) + "/astrophoto");
    std::mutex mutex;
    std::condition_variable changed;
    std::vector<Json> messages;
    std::atomic<bool> closed{};
    socket.setOnMessageCallback([&](const ix::WebSocketMessagePtr& msg) {
        if (msg->type == ix::WebSocketMessageType::Message) {
            std::lock_guard lock(mutex);
            messages.push_back(Json::parse(msg->str));
            changed.notify_all();
        }
        if (msg->type == ix::WebSocketMessageType::Close) closed = true;
    });
    socket.start();
    auto next = [&]() -> Json {
        std::unique_lock lock(mutex);
        if (!changed.wait_for(lock, std::chrono::seconds(5), [&] { return !messages.empty(); })) return Json{};
        auto j = messages.front();
        messages.erase(messages.begin());
        return j;
    };
    auto challenge = next();
    ASSERT_EQ(challenge.value("type", std::string{}), "challenge");
    const auto nonce = challenge.at("nonce").get<std::string>();
    socket.sendText(Json{{"type", "authenticate"},
                         {"device_name", "Socket integration test"},
                         {"proof", hmac(key, "auth\n" + nonce + "\nSocket integration test")}}
                        .dump());
    auto authenticated = next();
    ASSERT_TRUE(authenticated.contains("payload"));
    EXPECT_EQ(challenge.at("version"), kProtocolVersion);
    EXPECT_EQ(decrypt(authenticated, key, nonce).at("type"), "authenticated");
    const auto payload = base64Encode(
        seal(sessionEncryptionKey(key, nonce), Channel::Client, 1, Json{{"id", 1}, {"tool", "tools"}}.dump()));
    const auto request =
        Json{{"seq", 1}, {"payload", payload}, {"mac", hmac(key, "client\n" + nonce + "\n1\n" + payload)}}.dump();
    socket.sendText(request);
    auto response = next();
    ASSERT_TRUE(response.contains("payload"));
    EXPECT_GE(decrypt(response, key, nonce).at("result").size(), 20);
    EXPECT_TRUE(server.status().token.empty());
    ASSERT_EQ(server.status().peers.size(), 1);
    EXPECT_EQ(server.status().peers[0].name, "Socket integration test");
    socket.sendText(request);
    EXPECT_TRUE(eventually([&] { return closed.load(); }));
    socket.stop();
    server.stop();
    ASSERT_TRUE(eventually([&] { return !server.status().running && !server.status().busy; }));
    server.start(port);
    EXPECT_TRUE(eventually([&] { return server.status().running; }));
    EXPECT_NE(server.status().token, key);
    server.stop();
    queue.close();
    std::error_code error;
    std::filesystem::remove(settings, error);
}

TEST(RemoteServer, LanRefusalLeavesQrAvailable) {
    astro::ControlQueue queue;
    astro::Mailbox mailbox;
    auto settings = std::filesystem::temp_directory_path() / (randomSecret() + ".json");
    Server server(queue, mailbox, settings);
    const int port = ix::getFreePort();
    server.start(port);
    ASSERT_TRUE(eventually([&] { return server.status().running; }));
    const auto token = server.status().token;
    std::atomic<bool> closed{};
    ix::WebSocket phone;
    phone.disableAutomaticReconnection();
    phone.setExtraHeaders({{"Origin", ""}});
    phone.setUrl("ws://127.0.0.1:" + std::to_string(port) + "/astrophoto");
    phone.setOnMessageCallback([&](const ix::WebSocketMessagePtr& msg) {
        if (msg->type == ix::WebSocketMessageType::Message)
            phone.sendText(Json{{"type", "lan_pair"}, {"device_name", "Test phone"},
                                {"modulus", base64Encode(std::string(256, '\xff'))}}.dump());
        if (msg->type == ix::WebSocketMessageType::Close) closed = true;
    });
    phone.start();
    ASSERT_TRUE(eventually([&] { return !server.status().lanRequest.id.empty(); }));
    const auto id = server.status().lanRequest.id;
    server.answerLan(id + "-stale", true);
    EXPECT_EQ(server.status().lanRequest.id, id);
    EXPECT_TRUE(server.status().peers.empty());
    server.answerLan(id, false);
    EXPECT_TRUE(eventually([&] { return closed.load(); }));
    EXPECT_EQ(server.status().token, token);
    EXPECT_TRUE(server.status().lanRequest.id.empty());
    EXPECT_TRUE(server.status().peers.empty());
    phone.stop();
    server.stop();
    queue.close();
    std::error_code error;
    std::filesystem::remove(settings, error);
}

// Optional device test. Only a fingerprint verified independently over ADB
// may be approved. No control queue consumer or camera is attached.
TEST(RemoteServer, DISABLED_AndroidLanRoundTrip) {
    auto root = std::filesystem::temp_directory_path() / randomSecret();
    std::filesystem::create_directory(root);
    astro::ControlQueue queue;
    astro::Mailbox mailbox;
    Server server(queue, mailbox, root / "remote.json");
    server.start(47654);
    ASSERT_TRUE(eventually([&] { return server.status().lanDiscovery; }));
    const auto token = server.status().token;
    std::cout << "Waiting for phone" << std::endl;
    auto wait = [&](auto condition) {
        for (int i = 0; i < 450; ++i) {
            if (condition()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return false;
    };
    ASSERT_TRUE(wait([&] { return !server.status().lanRequest.id.empty(); }));
    const auto request = server.status().lanRequest;
    std::cout << "Waiting for independently verified fingerprint" << std::endl;
    std::string fingerprint;
    std::cin >> fingerprint;
    ASSERT_EQ(fingerprint.size(), 12u);
    ASSERT_TRUE(request.name.ends_with("[" + fingerprint + "]"));
    server.answerLan(request.id, true);
    ASSERT_TRUE(wait([&] {
        int authenticated = 0;
        for (const auto& entry : server.status().logs)
            if (entry.message.starts_with("Device authenticated:")) ++authenticated;
        return authenticated >= 2;
    }));
    EXPECT_TRUE(server.status().lanTrusted);
    EXPECT_TRUE(server.status().lanRequest.id.empty());
    EXPECT_EQ(server.status().token, token);
    server.forgetLan();
    EXPECT_FALSE(server.status().lanTrusted);
    server.stop();
    queue.close();
    ASSERT_TRUE(eventually([&] { return !server.status().running; }));
    std::filesystem::remove(root / "remote.json");
    std::filesystem::remove(root / "lan-phones.json");
    std::filesystem::remove(root);
}
