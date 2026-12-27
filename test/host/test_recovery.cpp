// Host tests for logic/recovery: the DIN All Notes Off cleanup sent at every boot.
#include <gtest/gtest.h>
#include "recovery.hpp"

using namespace recovery;

TEST(Recovery, MessageSequence) {
	// All Sound Off (120) and All Notes Off (123) on each of the 16 channels, in channel order
	uint8_t m[3];
	ASSERT_EQ(cleanupMessageCount(), 32u);
	cleanupMessage(0, m);  EXPECT_EQ(m[0], 0xB0); EXPECT_EQ(m[1], 123); EXPECT_EQ(m[2], 0);
	cleanupMessage(1, m);  EXPECT_EQ(m[0], 0xB0); EXPECT_EQ(m[1], 120);
	cleanupMessage(31, m); EXPECT_EQ(m[0], 0xBF); EXPECT_EQ(m[1], 120);
	cleanupMessage(30, m); EXPECT_EQ(m[0], 0xBF); EXPECT_EQ(m[1], 123);
}

// SYS-PC-03 / D1 / D19: cut-off only on the transition PC present -> PC lost
TEST(PcLossGuard, NeverFiresWithoutAPcEverPresent) {
	PcLossGuard g;
	for (int i = 0; i < 5; ++i) EXPECT_FALSE(g.update(false));
}

TEST(PcLossGuard, FiresOnceOnLoss) {
	PcLossGuard g;
	EXPECT_FALSE(g.update(true));
	EXPECT_FALSE(g.update(true));
	EXPECT_TRUE(g.update(false));
	EXPECT_FALSE(g.update(false));
	EXPECT_FALSE(g.update(false));
}

TEST(PcLossGuard, RearmsWhenThePcReturns) {
	PcLossGuard g;
	g.update(true);
	EXPECT_TRUE(g.update(false));
	EXPECT_FALSE(g.update(true));
	EXPECT_TRUE(g.update(false));
}

// SYS-PC-03 (owner 2026-12-26): the organ power goes off at once, after a delay, or not at all
TEST(PcLossPowerOff, DelayZeroSwitchesOffInTheSamePassOnce) {
	PcLossPowerOff p(true, 0);
	EXPECT_FALSE(p.poll(1000, true, true));
	p.onLoss(1000, true);
	EXPECT_TRUE(p.poll(1000, false, true));
	EXPECT_FALSE(p.poll(1001, false, true));
}

TEST(PcLossPowerOff, WaitsForTheDelayThenFiresOnce) {
	PcLossPowerOff p(true, 5000);
	p.onLoss(1000, true);
	EXPECT_FALSE(p.poll(1000, false, true));
	EXPECT_TRUE(p.pending());
	EXPECT_FALSE(p.poll(5999, false, true));
	EXPECT_TRUE(p.poll(6000, false, true));
	EXPECT_FALSE(p.pending());
	EXPECT_FALSE(p.poll(20000, false, true));
}

TEST(PcLossPowerOff, ReturnOfThePcCancels) {
	PcLossPowerOff p(true, 5000);
	p.onLoss(1000, true);
	EXPECT_FALSE(p.poll(5000, true, true));
	EXPECT_FALSE(p.pending());
	EXPECT_FALSE(p.poll(60000, false, true));
	p.onLoss(70000, true); // a second loss gets its own full delay
	EXPECT_FALSE(p.poll(74999, false, true));
	EXPECT_TRUE(p.poll(75000, false, true));
}

TEST(PcLossPowerOff, PcBackInThePassWhereTheDelayEndsWins) {
	PcLossPowerOff p(true, 5000);
	p.onLoss(1000, true);
	EXPECT_FALSE(p.poll(6000, true, true));
}

// D19: switched off and on again by hand while the PC is gone -> manual use, it stays on
TEST(PcLossPowerOff, SwitchedOffByHandCancels) {
	PcLossPowerOff p(true, 5000);
	p.onLoss(1000, true);
	EXPECT_FALSE(p.poll(2000, false, false));
	EXPECT_FALSE(p.poll(60000, false, true));
}

TEST(PcLossPowerOff, SsrOffAtTheLossArmsNothing) {
	PcLossPowerOff p(true, 5000);
	p.onLoss(1000, false);
	EXPECT_FALSE(p.pending());
	EXPECT_FALSE(p.poll(60000, false, true));
}

TEST(PcLossPowerOff, DisabledNeverFires) {
	PcLossPowerOff p(false, 0);
	p.onLoss(1000, true);
	EXPECT_FALSE(p.pending());
	EXPECT_FALSE(p.poll(1000, false, true));
	EXPECT_FALSE(p.poll(7200000, false, true));
}

TEST(PcLossPowerOff, SurvivesTheClockWrap) {
	PcLossPowerOff p(true, 5000);
	p.onLoss(0xFFFFFF00u, true);
	EXPECT_FALSE(p.poll(0xFFFFFFFFu, false, true));
	EXPECT_FALSE(p.poll(4743, false, true));
	EXPECT_TRUE(p.poll(4744, false, true));
}
