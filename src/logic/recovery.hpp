#pragma once
// Stuck-note recovery: the DIN cleanup sent at every boot (C1). Hardware independent;
// host tests in test/host/test_recovery.cpp.
#include <cstdint>

namespace recovery {
	// DIN cleanup (every boot): All Notes Off (CC 123) then All Sound Off (CC 120) for each channel. Index 0..count-1.
	unsigned cleanupMessageCount();
	void	 cleanupMessage(unsigned index, uint8_t (&out)[3]);

	// SYS-PC-03 (D1, D19): fires once on the transition PC present -> PC lost. Never fires while no PC was ever
	// present (manual use keeps the organ powered); re-arms when the PC comes back.
	class PcLossGuard {
	  public:
		bool update(bool present) {
			bool lost = _wasPresent && !present;
			_wasPresent = present;
			return lost;
		}

	  private:
		bool _wasPresent = false;
	};

	// SYS-PC-03 (owner 2026-12-26): when the organ power (SSR) goes off after a PC loss. All Notes Off is not part of
	// this, it always goes out at once. `enabled` and `delayMs` are build options (CMake PC_LOSS_SSR_OFF,
	// PC_LOSS_SSR_OFF_DELAY_S). onLoss() on the PcLossGuard edge, then poll() on every pass, the same one included
	// (delay 0 = off at once). The switch-off is dropped when the PC is back, and when the SSR is seen off: somebody
	// who then switches it on by hand with no PC keeps it on (D19).
	class PcLossPowerOff {
	  public:
		constexpr PcLossPowerOff(bool enabled, uint32_t delayMs) : _delayMs(delayMs), _enabled(enabled) {}

		void onLoss(uint32_t nowMs, bool ssrOn) {
			_since = nowMs;
			_pending = _enabled && ssrOn;
		}

		// true once, when the SSR must go off now
		bool poll(uint32_t nowMs, bool pcPresent, bool ssrOn) {
			if (!_pending) return false;
			if (pcPresent || !ssrOn) {
				_pending = false;
				return false;
			}
			if (nowMs - _since < _delayMs) return false;
			_pending = false;
			return true;
		}

		bool pending() const { return _pending; }

	  private:
		uint32_t _since = 0;
		uint32_t _delayMs;
		bool	 _enabled;
		bool	 _pending = false;
	};
}
