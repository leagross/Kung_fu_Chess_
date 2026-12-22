#include "kfc/server/websocket_game_server.hpp"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <ixwebsocket/IXConnectionState.h>
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>
#include <ixwebsocket/IXWebSocketServer.h>

#include "kfc/protocol/file_logger.hpp"
#include "kfc/server/client_ip.hpp"
#include "kfc/server/client_session.hpp"
#include "kfc/server/room_manager.hpp"
#include "kfc/server/session_registry.hpp"

namespace kfc::server {

WebSocketGameServer::WebSocketGameServer(int port, RoomManager& rooms, kfc::database::IUserStore& users,
                                         SessionRegistry& sessions, kfc::protocol::FileLogger& logger,
                                         Metrics* metrics, RateLimiter* auth_limiter, RateLimiter* seat_limiter,
                                         std::unordered_set<std::string> trusted_proxies)
    : port_(port),
      rooms_(rooms),
      users_(users),
      sessions_(sessions),
      logger_(logger),
      metrics_(metrics),
      auth_limiter_(auth_limiter),
      seat_limiter_(seat_limiter),
      trusted_proxies_(std::move(trusted_proxies)) {
    // Windows needs WSAStartup (what this wraps); paired with uninitNetSystem() in the destructor.
    ix::initNetSystem();
    server_ = std::make_unique<ix::WebSocketServer>(port_, "0.0.0.0", kTcpBacklog, kMaxConnections);

    server_->setOnConnectionCallback([this](std::weak_ptr<ix::WebSocket> weak_socket,
                                            std::shared_ptr<ix::ConnectionState> connection_state) {
        auto socket = weak_socket.lock();
        if (!socket) {
            return;
        }

        // Off by default in IXWebSocket; ensures a connection that never logs in is eventually closed.
        socket->setPingInterval(kIdlePingIntervalSecs);

        // weak, not shared: a strong reference would keep a dead socket alive after a room broadcast.
        auto send = [weak_socket](const std::string& text) {
            if (auto live = weak_socket.lock()) {
                live->send(text);
            }
        };
        // Comes back through the Close branch below as an ordinary disconnect.
        auto close_connection = [weak_socket]() {
            if (auto live = weak_socket.lock()) {
                live->close();
            }
        };

        auto session = std::make_shared<ClientSession>(connection_state->getId(), send, close_connection, rooms_,
                                                       users_, sessions_, logger_, metrics_, auth_limiter_,
                                                       connection_state->getRemoteIp(), seat_limiter_);

        std::string peer_ip = connection_state->getRemoteIp();
        socket->setOnMessageCallback([this, session, peer_ip](const ix::WebSocketMessagePtr& msg) {
            switch (msg->type) {
                case ix::WebSocketMessageType::Open: {
                    std::optional<std::string> forwarded_for;
                    auto header = msg->openInfo.headers.find("X-Forwarded-For");
                    if (header != msg->openInfo.headers.end()) {
                        forwarded_for = header->second;
                    }
                    session->set_remote_ip(resolve_client_ip(peer_ip, forwarded_for, trusted_proxies_));
                    session->on_open();
                    return;
                }
                case ix::WebSocketMessageType::Close:
                    session->on_close();
                    return;
                case ix::WebSocketMessageType::Message:
                    session->on_text(msg->str);
                    return;
                default:
                    return;  // Ping/Pong/Error/Fragment: nothing for us to do
            }
        });
    });
}

WebSocketGameServer::~WebSocketGameServer() {
    if (server_) {
        server_->stop();
    }
    ix::uninitNetSystem();
}

bool WebSocketGameServer::listen() {
    std::pair<bool, std::string> result = server_->listen();
    if (!result.first) {
        logger_.log(kfc::protocol::LogLevel::Error,
                    "Failed to listen on port " + std::to_string(port_) + ": " + result.second);
    }
    return result.first;
}

void WebSocketGameServer::start() {
    server_->start();
}

void WebSocketGameServer::wait() {
    server_->wait();
}

void WebSocketGameServer::stop() {
    server_->stop();
}

}  // namespace kfc::server
