#include <gtest/gtest.h>

#include <chrono>

#include "kfc/server/disconnect_watch.hpp"

using kfc::model::PieceColor;
using kfc::server::DisconnectWatch;
using std::chrono::milliseconds;

TEST(DisconnectWatchTest, TheSecondDropSurvivesTheFirstPlayerReturning) {
    DisconnectWatch watch(1000);
    std::chrono::steady_clock::time_point start{};

    watch.report_disconnect(PieceColor::White);
    (void)watch.advance(start);
    watch.report_disconnect(PieceColor::Black);
    (void)watch.advance(start + milliseconds(100));
    ASSERT_TRUE(watch.cancel(PieceColor::White));

    EXPECT_TRUE(watch.is_frozen());
    EXPECT_EQ(watch.advance(start + milliseconds(1100)).expired_for, PieceColor::Black);
}

TEST(DisconnectWatchTest, WhoeverDroppedFirstForfeitsFirst) {
    DisconnectWatch watch(1000);
    std::chrono::steady_clock::time_point start{};

    watch.report_disconnect(PieceColor::Black);
    (void)watch.advance(start);
    watch.report_disconnect(PieceColor::White);
    (void)watch.advance(start + milliseconds(500));

    EXPECT_EQ(watch.advance(start + milliseconds(1000)).expired_for, PieceColor::Black);
    EXPECT_FALSE(watch.is_frozen());
}
