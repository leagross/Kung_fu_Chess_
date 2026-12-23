#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <utility>

#include "kfc/protocol/messages.hpp"
#include "kfc/server/connection_callbacks.hpp"
#include "kfc/server/metrics.hpp"
#include "kfc/server/rate_limiter.hpp"
#include "kfc/server/room_manager.hpp"
#include "kfc/server/session_registry.hpp"

namespace kfc::protocol {
class FileLogger;
}

namespace kfc::database {
class IUserStore;
}

namespace kfc::server {

/// Max inbound WebSocket frames per connection per second; hitting this implies a hostile or looping client.
inline constexpr int kMaxMessagesPerSecond = 50;

/// One connected client. Order enforced: Login, one seating message, then Move/Jump/Resign.
/// Needs no lock -- one thread, in order.
class ClientSession {
public:
    /// auth_limiter shares its budget with the HTTP login/register endpoints; seat_limiter is
    /// a separate budget for Play/CreateRoom/JoinRoom.
    ClientSession(std::string connection_id, SendFn send, CloseFn close, RoomManager& rooms,
                  kfc::database::IUserStore& users, SessionRegistry& sessions,
                  kfc::protocol::FileLogger& logger, Metrics* metrics = nullptr,
                  RateLimiter* auth_limiter = nullptr, std::string remote_ip = {},
                  RateLimiter* seat_limiter = nullptr);

    void on_open();

    /// Replaces the TCP peer address once the upgrade headers reveal the real client behind a trusted proxy.
    void set_remote_ip(std::string remote_ip) { remote_ip_ = std::move(remote_ip); }

    /// Forfeits the game if this client held a seat.
    void on_close();

    /// Refused without parsing if longer than kfc::protocol::kMaxMessageBytes; dropped if it does not decode.
    void on_text(const std::string& text);

    [[nodiscard]] const std::optional<RoomManager::Seat>& seat() const { return seat_; }

    [[nodiscard]] bool authenticated() const { return pending_.has_value() || seat_.has_value(); }

private:
    // Authenticated but not yet seated; held between Login and the Play/CreateRoom/JoinRoom that seats it.
    struct AuthedUser {
        std::string username;
        int rating = 0;
    };

    // Each returns true when it has dealt with the message, so on_text can stop.
    [[nodiscard]] bool handle_login(const kfc::protocol::ClientMessage& message);
    [[nodiscard]] bool handle_seating(const kfc::protocol::ClientMessage& message);
    void handle_gameplay(const kfc::protocol::ClientMessage& message);

    // redirect_url is set instead of failure_reason when the room lives on a different worker (JoinRoom only).
    [[nodiscard]] std::optional<RoomManager::Seat> seat_for(const kfc::protocol::ClientMessage& message,
                                                            const AuthedUser& user, std::string& failure_reason,
                                                            std::string& redirect_url);

    void drop(const std::string& why);

    std::string connection_id_;
    SendFn send_;
    CloseFn close_;
    RoomManager& rooms_;
    kfc::database::IUserStore& users_;
    SessionRegistry& sessions_;
    kfc::protocol::FileLogger& logger_;
    Metrics* metrics_;
    RateLimiter* auth_limiter_;
    std::string remote_ip_;
    RateLimiter* seat_limiter_;

    std::optional<SessionRegistry::Lease> username_lease_;
    std::optional<AuthedUser> pending_;
    std::optional<RoomManager::Seat> seat_;

    // Reset lazily on the first message past its end (see on_text), not by a timer.
    std::chrono::steady_clock::time_point rate_window_start_;
    int messages_in_window_ = 0;
};

}  // namespace kfc::server
