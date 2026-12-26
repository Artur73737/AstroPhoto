#pragma once
#include <astro/core/remote/model/RemoteState.hpp>
#include <memory>
#include <filesystem>
namespace astro {
class ControlQueue;
class Mailbox;
}
namespace astro::remote {
class Server {
public:
    Server(ControlQueue&, const Mailbox&, const std::filesystem::path& settings);
    ~Server();
    void start(int port);
    void stop();
    void rotateSecret();
    void answerLan(const std::string& id, bool allow);
    void forgetLan();
    RemoteStatus status() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace astro::remote
