#include "main.hpp"
#include "oled.hpp"
#include "base.hpp"
#include "scheduler.hpp"
#include "menu.hpp"
#include "midi.hpp"
#include "led.hpp"
#include "bluetooth.hpp"
#include "display.hpp"
#include "usb.hpp"
#include "debug.hpp"
#include "settings.hpp"
#include "router.hpp"
#include "fault.hpp"
#include "wdg.hpp"
#include "logic/recovery.hpp"

#include <cstring>

#include <stm32g431xx.h>
#include <core_cm4.h>
#include <cmsis_compiler.h>

#include <tusb.h>
#include <tinyusb/src/class/midi/midi_device.h>
#include <tinyusb/src/class/midi/midi.h>
#include <tinyusb/src/class/cdc/cdc_device.h>

#include "protocol/types.hpp"
#include "protocol/constants.hpp"
#include "protocol/pairing.hpp"
#include "ram.hpp"
#include "logic/stale_link.hpp"
#include "looptime.hpp"

#include <gfx/text.hpp>
#include <gfx/icon.hpp>

using namespace stmcpp::units;

// Auto-reconnect state (non-blocking: commands are executed by the state machine in Bluetooth::process)
static bool _reconnectNeeded = true;
static duration _lastReconnectAttempt = 0_ms;
static constexpr duration RECONNECT_INTERVAL = 5000_ms;
// After %CONNECT% from auto-reconnect: secure (B) only after %STREAM_OPEN%
static bool _secureOnStreamOpen = false;
// The address from the last %CONNECT% belongs to the stored remote (outside pairing) or to the pairing address (CONNECTING).
// Only then does %SECURED%/%BONDED% make the peer accepted (Bluetooth::setPeerAccepted) and its frames get executed.
static bool _peerAddrMatched = false;
// Pairing: one more connection attempt after a drop. The first connection after the base lost its bond (self-heal U,Z, new base)
// while the remote still holds the old one ends in %CONNECT%%DISCONNECT%; the next attempt bonds (bench 2026-10-25).
static uint8_t _pairAddrType = 0;
static bool _pairRetried = false;

// Without a stored remote (new base, upgrade from settings v1) it connects to nothing (no "C" every 5 s)
static bool remoteKnown() { return settings::remoteAddr()[0] != '\0'; }

// ── Pairing with the remote (started by the menu "Sparovat ovladac" → Bluetooth::startPairing) ──
// SCANNING:   advertisement named REMOTE_NAME → X, C,<type>,<address>, CONNECTING (other devices are ignored)
// CONNECTING: %CONNECT% → BONDING, B after %STREAM_OPEN% (no OLED prompt, the user started the pairing)
// BONDING:    %SECURED% / %BONDED% → DONE
// PAIRING_TIMEOUT in any unfinished state, a second disconnect (the first one connects again) or %ERR_SEC% → FAILED.
// Auto-reconnect does not run during pairing.
static void bleStopAdvertising();
static protocol::pairing::Session s_pair; // handshake state, see "Pairing handshake" below
static void pairingFinished(bool ok, Bluetooth::PairingState failedIn) {
	using PS = Bluetooth::PairingState;
	Bluetooth::setPairingState(ok ? PS::DONE : PS::FAILED);
	if (ok) {
		Debug::log(Debug::Level::INFO, "ble", "pairing done, remote %s", Bluetooth::pendingConnectAddr());
		// A link that was created together with a new bond over the remote's Coded advertising goes silent after a few seconds
		// (bench 2026-11-07: module link up, no frames either way; legacy advertising and every later reconnect are fine). Dropping
		// it once and reconnecting with the stored bond is the path that is known to work, and proves the bond at the same time.
		if (Bluetooth::isConnected() && !Bluetooth::queueCommand("K,1")) Debug::log(Debug::Level::WARNING, "ble", "K,1 not queued");
		_reconnectNeeded = true;
		_lastReconnectAttempt = stmcpp::systick::getDuration();
		// Store the remote's address permanently in the settings: only with it is the link secured after %CONNECT% (even after a base reset)
		if (strcmp(settings::remoteAddr(), Bluetooth::pendingConnectAddr()) != 0) {
			settings::setRemoteAddr(Bluetooth::pendingConnectAddr());
			settings::save();
		}
		GUI::showPairingResult("Sparovano", settings::remoteAddr());
	} else {
		Debug::log(Debug::Level::WARNING, "ble", "pairing failed in state %u", static_cast<unsigned>(failedIn));
		_reconnectNeeded = true;
		_lastReconnectAttempt = stmcpp::systick::getDuration();
		GUI::showPairingResult(failedIn == PS::SCANNING ? "Ovladac nenalezen" : "Parovani selhalo");
	}
}

static void pairingTimeout() {
	using PS = Bluetooth::PairingState;
	PS state = Bluetooth::pairingState();
	if (!Bluetooth::isPairing() || Bluetooth::pairingElapsed() < Bluetooth::PAIRING_TIMEOUT) return;
	if (s_pair.active()) return; // the handshake has its own timeouts (5 s reply, 30 s decision)
	// Clean up depending on where the state machine got stuck: X = end scan, Z = cancel connection attempt, K,1 = disconnect
	bool queued = true;
	if (state == PS::SCANNING) queued &= Bluetooth::stopScan();
	if (state == PS::CONNECTING) queued &= Bluetooth::queueCommand("Z");
	if (Bluetooth::isConnected() || state == PS::BONDING) queued &= Bluetooth::queueCommand("K,1");
	if (!queued) Debug::log(Debug::Level::WARNING, "ble", "pairing: cleanup not queued");
	Debug::log(Debug::Level::WARNING, "ble", "pairing timeout (state %u)", static_cast<unsigned>(state));
	pairingFinished(false, state);
}

// ── Pairing handshake (D3, 2026-11-24, protocol/pairing.hpp) ──
// A remote that secured inside a user-started pairing is only "pending": just PAIR_* frames pass (Bluetooth::setPairPending). The bond
// (settings remote address, peer accepted) is stored only after the remote answered our protocol AND the user pressed Ano here and on the
// remote with the same code. Ne, timeout or a silent peer: K,1 + the asking remote's bond only (LB, U,<slot>) and nothing is
// stored; the bond of the stored remote and of other devices stays (owner 2026-12-06, was U,Z = every bond).
// Bonded reconnects (no pairing in progress) skip all of this.
// Outbox: sendProtocolPacket refuses a frame while the BLE engine is busy (base: not idle right after %SECURED%; remote: not
// in data mode yet). A frame sent once and dropped stalled the handshake until the 5 s reply timeout (bench 2026-11-24), so
// PAIR_* frames wait here in order and are retried every loop pass while the session runs.
static constexpr uint8_t PAIR_OUTBOX = 2;
static protocol::Packet s_out[PAIR_OUTBOX];
static uint8_t s_outN = 0;
static void pairFlush() {
	while (s_outN > 0 && Bluetooth::sendProtocolPacket(s_out[0])) {
		for (uint8_t i = 1; i < s_outN; ++i) s_out[i - 1] = s_out[i];
		--s_outN;
	}
}

static void pairSend(protocol::MsgType type, const uint8_t *payload, size_t len) {
	protocol::Packet pkt{};
	pkt.source = protocol::ADDR_BASE;
	pkt.dest = protocol::ADDR_REMOTE;
	pkt.packetId = 0;
	pkt.msgType = type;
	std::memcpy(pkt.payload, payload, len);
	pkt.payloadLen = static_cast<uint8_t>(len);
	if (s_outN < PAIR_OUTBOX) s_out[s_outN++] = pkt;
	pairFlush();
}

// A failed handshake forgets only the remote that asked (the address of the pairing connectTo). The stored remote asking again
// keeps its bond: settings still name it, and its next reconnect must not need a fresh bond (as the remote keeps its base).
static void unbondAsking() {
	const char *mac = Bluetooth::pendingConnectAddr();
	if (!mac[0] || strcasecmp(mac, settings::remoteAddr()) == 0) return;
	if (!Bluetooth::queueUnbond(mac)) Debug::log(Debug::Level::WARNING, "ble", "unbond not queued");
}

static void pairStep(protocol::pairing::Step step) {
	using protocol::pairing::Step;
	using PS = Bluetooth::PairingState;
	uint8_t buf[protocol::pairing::CONFIRM_SIZE];
	switch (step) {
		case Step::SHOW:
			GUI::showPairingConfirm(s_pair.code());
			break;
		case Step::SUCCESS:
			Bluetooth::setPairPending(false);
			Bluetooth::setBonded(true);
			Bluetooth::setPeerAccepted();
			// Long range: ask for Coded PHY S8 on this link (not remembered by the module, so on every connection)
			if (!Bluetooth::requestCodedPhy()) Debug::log(Debug::Level::DEBUG, "ble", "coded PHY request not queued");
			pairingFinished(true, PS::BONDING);
			break;
		case Step::FAIL: {
			const auto why = s_pair.fail();
			if (s_pair.notifyPeer()) pairSend(protocol::MsgType::PAIR_CONFIRM, buf, s_pair.confirm(false, buf));
			Debug::log(Debug::Level::WARNING, "ble", "pairing handshake failed (%u)", static_cast<unsigned>(why));
			GUI::closePairingConfirm();
			Bluetooth::setPairPending(false);
			Bluetooth::setBonded(false);
			if (Bluetooth::isConnected() && !Bluetooth::queueCommand("K,1")) Debug::log(Debug::Level::WARNING, "ble", "K,1 not queued");
			unbondAsking();
			pairingFinished(false, PS::BONDING);
			using F = protocol::pairing::Fail;
			if (why == F::REJECTED_LOCAL || why == F::REJECTED_PEER) GUI::showPairingResult("Zamitnuto");
			break;
		}
		default:
			break;
	}
}

static void pairStart() {
	uint8_t nonce[protocol::pairing::NONCE_LEN];
	protocol::pairing::makeNonce(stmcpp::systick::getTicks(), *reinterpret_cast<const volatile uint32_t *>(UID_BASE) ^ *reinterpret_cast<const volatile uint32_t *>(UID_BASE + 4), nonce);
	s_outN = 0;
	s_pair.start(protocol::pairing::Role::INITIATOR, nonce, stmcpp::systick::getTicks());
	Bluetooth::setPairPending(true);
	uint8_t buf[protocol::pairing::CONFIRM_SIZE];
	pairSend(protocol::MsgType::PAIR_REQ, buf, s_pair.hello(buf));
}

static void pairAnswer(bool accept) {
	if (s_pair.state() != protocol::pairing::State::CONFIRM) return;
	uint8_t buf[protocol::pairing::CONFIRM_SIZE];
	protocol::pairing::Step step = s_pair.onLocal(accept);
	if (accept) pairSend(protocol::MsgType::PAIR_CONFIRM, buf, s_pair.confirm(true, buf));
	if (accept && step == protocol::pairing::Step::NONE) GUI::showPairingAwaitingPeer(); // the remote still has to answer
	pairStep(step);
}

static void pairProcess() {
	pairFlush(); // also lets a final PAIR_CONFIRM(no) out after FAIL; pairStart() clears leftovers
	if (!s_pair.active()) return;
	protocol::Packet pkt;
	while (Bluetooth::getPairPacket(pkt)) {
		pairStep(s_pair.onFrame(static_cast<uint8_t>(pkt.msgType), pkt.payload, pkt.payloadLen, stmcpp::systick::getTicks()));
		if (!s_pair.active()) return;
	}
	pairStep(s_pair.poll(stmcpp::systick::getTicks()));
}

// The link ended during the handshake: nothing was stored, the module may still hold the bond
static bool pairLinkDown() {
	s_outN = 0; // a leftover frame must not reach the next link
	if (!s_pair.active()) return false;
	s_pair.reset();
	GUI::closePairingConfirm();
	Bluetooth::setPairPending(false);
	unbondAsking();
	pairingFinished(false, Bluetooth::PairingState::BONDING);
	return true;
}

extern stmcpp::scheduler::Scheduler oledSleepScheduler;
extern stmcpp::scheduler::Scheduler keypressScheduler;
extern stmcpp::scheduler::Scheduler guiRenderScheduler;
extern stmcpp::scheduler::Scheduler songListTimeoutScheduler;
extern stmcpp::scheduler::Scheduler songListDelayScheduler;
[[noreturn]] void signalError(uint16_t code);

// RN4870 state (spec R21): failure = one ERROR record without a reset, running without BLE, next attempt after BLE_RETRY_INTERVAL.
// The restart is non-blocking (Bluetooth::restart() driven from Bluetooth::process()), the main loop does not idle for a second.
static constexpr duration BLE_RETRY_INTERVAL = 60000_ms;
enum class BleState : uint8_t { CONFIGURING, READY, DOWN, RESTARTING };
static BleState _bleState = BleState::DOWN;
static bool _bleWasDown = false; // after an outage: report the return
static bool _bleErrorRecorded = false; // ERROR record only once
static duration _bleRetryAt = 0_ms;
static void bleFailed(uint16_t code, const char *what);
static void bleBootStart();
static void bleProcess();

// A link without an accepted peer (re-review I-1): outside pairing it must not hang forever (frames are dropped, the PC gets
// NAK UNREACHABLE, the remote does not disconnect by itself). SECURE_KICK_TIMEOUT after %CONNECT%/%STREAM_OPEN% without acceptance → for the address
// of the stored remote B once more, after another timeout K,1 (then auto-reconnect in 5 s). A foreign address never gets B, only K,1.
// Pairing has its own 15 s timeout. Non-blocking: checked from the main loop (secureWatchdog), one W line per intervention.
static constexpr duration SECURE_KICK_TIMEOUT = 3000_ms;
enum class SecureWatch : uint8_t { IDLE, WAIT_SECURE, WAIT_RETRY };
static SecureWatch _secureWatch = SecureWatch::IDLE;
static duration _secureWatchSince = 0_ms;

// %CONNECT% / %STREAM_OPEN%: restart the countdown from this event (B is sent only after STREAM_OPEN)
static void secureWatchArm() {
	_secureWatch = SecureWatch::WAIT_SECURE;
	_secureWatchSince = stmcpp::systick::getDuration();
}

static void secureWatchdog() {
	if (_bleState != BleState::READY || Bluetooth::isPairing() || !Bluetooth::isConnected() || Bluetooth::isPeerAccepted()) {
		_secureWatch = SecureWatch::IDLE;
		return;
	}
	duration now = stmcpp::systick::getDuration();
	if (_secureWatch == SecureWatch::IDLE) {
		// A link without acceptance that did not start with an event (e.g. after a failed pairing) → watch it too
		_secureWatch = SecureWatch::WAIT_SECURE;
		_secureWatchSince = now;
		return;
	}
	if ((now - _secureWatchSince) <= SECURE_KICK_TIMEOUT) return;
	_secureWatchSince = now;
	if (_secureWatch == SecureWatch::WAIT_SECURE && _peerAddrMatched && Bluetooth::isStreamOpen()) {
		_secureWatch = SecureWatch::WAIT_RETRY;
		Bluetooth::linkStats().onSecureRetry();
		if (Bluetooth::queueCommand("B")) {
			Debug::log(Debug::Level::WARNING, "ble", "link not secured in 3 s, B again");
			return;
		}
		// B was not sent → disconnect right away (auto-reconnect will try again)
		Debug::log(Debug::Level::WARNING, "ble", "link not secured, B not queued, K,1");
	} else {
		_secureWatch = SecureWatch::WAIT_RETRY;
		Bluetooth::linkStats().onSecureRetry();
		Debug::log(Debug::Level::WARNING, "ble", "link not accepted, K,1");
	}
	// On failure (or when %DISCONNECT% does not arrive) K,1 is tried again after the next timeout
	if (!Bluetooth::queueCommand("K,1")) Debug::log(Debug::Level::WARNING, "ble", "K,1 not queued");
}

// BE-1 / SYS-LINK-01: an accepted link with no frame from the remote for 10 s (it answers every KEEPALIVE, 2 s) is a zombie:
// K,1 (auto-reconnect follows in 5 s); still connected 5 s later → module restart via RST (the module may be wedged).
// Before this the base only marked the remote "not alive" and the link stayed up for good (audit step 3, be1.md).
// Off while a remote firmware update runs (transfer, then the install shown for 10 s): the remote copies its image for
// ~13 s in its bootloader and may send nothing; the guard restarts its 10 s count when the update screen closes.
// Kick and restart counts are kept in RAM for the bench (read by probe like the test key mailbox, no wire change).
static stalelink::Guard _staleLink;
extern "C" {
	[[gnu::used]] volatile uint32_t mcStaleKicks = 0;
	[[gnu::used]] volatile uint32_t mcStaleRestarts = 0;
}

static void staleLinkWatchdog() {
	const bool active = _bleState == BleState::READY && !Bluetooth::isPairing() && Bluetooth::isConnected() && Bluetooth::isPeerAccepted()
						&& !router::remoteFwBusy();
	uint32_t lastRx = 0;
	const bool rxSeen = router::remoteRx(lastRx);
	switch (_staleLink.update(active, rxSeen, lastRx, router::clockMs())) {
		case stalelink::Action::NONE: break;
		case stalelink::Action::KICK:
			mcStaleKicks = mcStaleKicks + 1;
			Debug::log(Debug::Level::WARNING, "ble", "no frame from remote for 10 s, K,1");
			if (!Bluetooth::queueCommand("K,1")) Debug::log(Debug::Level::WARNING, "ble", "K,1 not queued");
			break;
		case stalelink::Action::RESTART:
			mcStaleRestarts = mcStaleRestarts + 1;
			Debug::log(Debug::Level::WARNING, "ble", "link still up 5 s after K,1, module restart");
			Bluetooth::setUp(false);
			Bluetooth::setConnected(false);
			Bluetooth::setBonded(false);
			_secureOnStreamOpen = false;
			_peerAddrMatched = false;
			_reconnectNeeded = true;
			Bluetooth::restart();
			_bleState = BleState::RESTARTING;
			break;
	}
}

// Test key mailbox (audit step 3, harness input layer; shipped in the release image). A probe writes one word
// 0xA5 << 24 | seq << 8 | event (event = ui::InputEvent: 0 Up, 1 Down, 4 Enter, the encoder's three inputs) with a
// non-halting memory write; the loop clears it, presses the key like the encoder does, and echoes the word to the ack word.
// The harness waits for the ack before the next key. Anything else is cleared and acked with the top byte 0xEE (rejected).
// .bss, not no-init: a reset clears both words, so a stale command never fires after a reboot.
extern "C" {
	[[gnu::used]] volatile uint32_t mcTestKey = 0;
	[[gnu::used]] volatile uint32_t mcTestKeyAck = 0;
}

static void testKeyPoll() {
	const uint32_t word = mcTestKey;
	if (word == 0) return;
	mcTestKey = 0;
	const uint8_t ev = static_cast<uint8_t>(word);
	const bool ok = (word >> 24) == 0xA5u && (ev == static_cast<uint8_t>(ui::InputEvent::Up) || ev == static_cast<uint8_t>(ui::InputEvent::Down)
												|| ev == static_cast<uint8_t>(ui::InputEvent::Enter));
	if (ok) GUI::keypress(static_cast<ui::InputEvent>(ev));
	mcTestKeyAck = ok ? word : ((word & 0x00FFFFFFu) | 0xEE000000u);
}

// Main-loop timing counters (inc/looptime.hpp); read by probe, cleared by writing 1 to mcLoopReset
namespace looptime {
	volatile Stats stats = {};
	volatile uint32_t reset = 0;
	volatile uint32_t usbIrqStamp = 0;
}
extern "C" {
	[[gnu::used]] volatile uint32_t *const mcLoopStats = reinterpret_cast<volatile uint32_t *>(&looptime::stats);
}

extern Oled::OledBuffer frameBuffer;

static uint8_t ledSubCounter = 0;

stmcpp::scheduler::Scheduler ledScheduler(50_ms, [](){
	LED::updateStatus();
	LED::update();

	// Send the display state every 500 ms (every 10th tick)
	if (++ledSubCounter >= 10) {
		ledSubCounter = 0;
		display::sendState();
	}
}, true, false);

// Callback: the OLED menu requests the song list from the PC (with an offset for pagination).
// The Base is just another requester: it sends dest=PC, SONG_LIST_RESP comes back to the Base.
static void onRequestSongList(uint16_t offset) {
	protocol::Packet pkt = {};
	pkt.dest = protocol::ADDR_PC;
	pkt.msgType = protocol::MsgType::GET_SONG_LIST;
	pkt.payload[0] = static_cast<uint8_t>(offset & 0xFF);
	pkt.payloadLen = 1;
	if (offset >= 256) { // A9: u16 LE, 2 bytes only when needed (a v1 PC still serves the first 256 songs)
		pkt.payload[1] = static_cast<uint8_t>(offset >> 8);
		pkt.payloadLen = 2;
	}
	router::sendReliable(pkt);
}

// Callback: the user selected a song from the list → PLAY_SONG to the PC (ASCII code without a terminator).
// The "Prehravani" screen is opened only by SIGNAL_PLAYING from the PC.
static void onPlaySongSelected(const char* songName) {
	protocol::Packet pkt = {};
	pkt.dest = protocol::ADDR_PC;
	pkt.msgType = protocol::MsgType::PLAY_SONG;
	uint8_t len = 0;
	while (songName[len] && len < protocol::MAX_SONG_CODE_LEN) {
		pkt.payload[len] = static_cast<uint8_t>(songName[len]);
		len++;
	}
	pkt.payloadLen = len;
	router::sendReliable(pkt);
}

// Callback: the user pressed the encoder on "Now Playing" → STOP_SONG to the PC.
// The Remote learns about the stop from the PC (SIGNAL_STOPPED).
static void onUserStopPlayback() {
	protocol::Packet stopPkt = {};
	stopPkt.dest = protocol::ADDR_PC;
	stopPkt.msgType = protocol::MsgType::STOP_SONG;
	stopPkt.payloadLen = 0;
	router::sendReliable(stopPkt);
}

// Callback: "Pridat sloku" on "Now Playing" (C4) -> REPLAY_ANCHOR to the PC (no payload). A NAK (NOT_PLAYING, BUSY) is ignored.
static void onAddVerse() {
	protocol::Packet pkt = {};
	pkt.dest = protocol::ADDR_PC;
	pkt.msgType = protocol::MsgType::REPLAY_ANCHOR;
	pkt.payloadLen = 0;
	router::sendReliable(pkt);
}

// Callback: the "Nahraj" item (A7) -> RECORD_SONG to the PC, [0x01] start / [0x00] stop. Only the base starts recordings.
static void onRecordRequest(bool start) {
	protocol::Packet pkt = {};
	pkt.dest = protocol::ADDR_PC;
	pkt.msgType = protocol::MsgType::RECORD_SONG;
	pkt.payload[0] = start ? 0x01 : 0x00;
	pkt.payloadLen = 1;
	router::sendReliable(pkt);
}

// One-shot scheduler: auto-dismiss the splash screen after 3 seconds (not if the user pressed a key meanwhile, P1-8)
stmcpp::scheduler::Scheduler splashDismissScheduler(3000_ms, [](){
	GUI::splashAutoDismiss();
}, false, false);

extern "C" void SystemInit(void) {

	// The application is linked at 0x08008000 (the first 32K hold the USB
	// bootloader). Relocate the vector table accordingly.
	SCB->VTOR = 0x08008000;

	// Enable the FPU if needed
	#if (__FPU_PRESENT == 1) && (__FPU_USED == 1)
		stmcpp::reg::set(std::ref(SCB->CPACR), (3UL << 20U) | (3UL << 22U));
    #endif

	//Initialize io and other stuff related to the base
	base::initClock();
	


}

// SysTick: tick + loop watchdog. The naked wrapper passes the frame of the interrupted context (stack according to EXC_RETURN bit 2)
// and EXC_RETURN; SysTick_C returns via bx lr = EXC_RETURN (the wrapper does not change lr).
extern "C" [[gnu::used, gnu::externally_visible]] void SysTick_C(const uint32_t *frame, uint32_t excReturn) {
	stmcpp::systick::increment();
	wdg::onTick(frame, excReturn);
}

extern "C" [[gnu::naked]] void SysTick_Handler(void) {
	__asm volatile("tst lr, #4\n\t"
				   "ite eq\n\t"
				   "mrseq r0, msp\n\t"
				   "mrsne r0, psp\n\t"
				   "mov r1, lr\n\t"
				   "b SysTick_C\n\t");
}


#include "boot/persist.hpp"

extern "C" int main(void) {
	// Stack high-water mark (TL-1): paint the free RAM first, while the stack is shallow
	ram::paintStack();
	stmcpp::systick::enable(144_MHz, 1_ms);

	// Log in no-init RAM: verify the header (valid → keep the log from before the reset). Default level I.
	Debug::init();
	fault::init();

	// IWDG (~2 s) + loop watchdog (1000 ms) right after the clocks, before the blocking peripheral initialization
	wdg::start();

	// Initial log lines: firmware, revision, reset cause (this clears RCC->CSR), saved fault record.
	// Before peripheral initialization: an initialization failure (signalError) is thus logged and recorded.
	Debug::banner();

	// Load the settings from flash (before LED and GUI)
	settings::init();

	//Initialize the OLED
	Oled::init();
	GUI::init();
	GUI::setStopCallback(onUserStopPlayback);
	GUI::setAddVerseCallback(onAddVerse);
	GUI::setRecordCallback(onRecordRequest);
	GUI::setRequestSongListCallback(onRequestSongList);
	GUI::setPlaySongCallback(onPlaySongSelected);
	GUI::setPairAnswerHandler(pairAnswer); // D3: Ano / Ne on the pairing code (missing until the bench run 2026-11-24: the base answer was lost)

	// Splash straight to the display (before the blocking BLE initialization); the 3 s are counted from when it is shown
	GUI::render();
	Oled::flush(500);
	splashDismissScheduler.start();
	midi::init();
	// The SSR (organ power) pin is an output driven low from the static initialisation, so the organ's current source is off
	// after every reset; every boot also silences notes the organ may still hold (C1, Q2-30; before the PC can send anything)
	Debug::log(Debug::Level::INFO, "sys", "boot: All Notes Off sent");
	midi::sendStuckNoteCleanup();

	LED::init();
	ledScheduler.start(); // Start the LED scheduler

	//Initialize bluetooth
	// An RN4870 failure is not fatal (spec R21): the base keeps running without BLE and retries init after 60 s
	bleBootStart();
	
	//Initialize LED display
	display::init();

	NVIC_EnableIRQ(USB_LP_IRQn);
	NVIC_EnableIRQ(USB_HP_IRQn);

	// CRS: HSI48 trimming from USB SOF (CR/CFGR registers, CRS clock enabled in base::initClock).
	// Note: USB runs from PLLQ (HSE 48 MHz), so HSI48 is only a backup.
	CRS->CFGR = (CRS->CFGR & ~CRS_CFGR_SYNCSRC) | (0b10 << CRS_CFGR_SYNCSRC_Pos);
	CRS->CR |= CRS_CR_AUTOTRIMEN;
	CRS->CR |= CRS_CR_CEN;

	usb::init();

	// The RN4870 configuration is only queued; Bluetooth::process() carries it out without blocking the loop

	uint8_t packet[4];

	looptime::enable();
	looptime::Pass lt;
	bool repairBudgetCleared = false;

	while (1) {

		lt.begin();

		// Loop watchdog + IWDG: one kick per pass
		wdg::kick();

		// Test fault injection (tools/basetest/test_fault.py): one read and compare per pass
		if (uint8_t inject = fault::testInject; inject != 0) {
			fault::testInject = 0;
			if (inject == 1) (void)*reinterpret_cast<volatile uint32_t *>(0xFFFFFFF0); // BusFault (precise, BFAR)
			else if (inject == 2) fault::testSpin();                                    // loop stall
			else if (inject == 3) fault::testSpinNoIrq();                               // IWDG
		}

		// ECC repair budget (C9): 10 s of healthy loop passes forgive the earlier repairs (one-shot, then never again)
		if (!repairBudgetCleared && stmcpp::systick::getTicks() >= 10000) {
			repairBudgetCleared = true;
			boot::persist::clearRepairs();
		}

		// Test key mailbox: one read and compare per pass
		testKeyPoll();

		tud_task();
		lt.lap(looptime::S_TUD);

		// USB → DIN (organ)
		while (tud_midi_available() && tud_midi_packet_read(&packet[0])) {
			const uint32_t t0 = lt.beforeSend();
			midi::send(packet);
			lt.afterSend(t0);
			LED::notifyActivity(LED::PIXEL_USB);
			LED::notifyActivity(LED::PIXEL_MIDIB);
		}
		lt.lap(looptime::S_USB_DIN);

		// DIN → USB and the SysEx echo of the display (TinyUSB only from the main loop)
		midi::process();
		lt.lap(looptime::S_MIDI);

		// Display: at most one frame at a time
		display::process();
		lt.lap(looptime::S_DISPLAY);

		// BLE: receive, command mode state machine
		Bluetooth::process();
		lt.lap(looptime::S_BLE);

		// Packet routing PC ↔ Remote, ACK/retry, keepalive, CDC sending
		router::process();
		lt.lap(looptime::S_ROUTER);

		// Log → CDC 1 (only with the port open), commands from the log port
		Debug::process();
		lt.lap(looptime::S_DEBUG);

		keypressScheduler.dispatch();
		guiRenderScheduler.dispatch();
		oledSleepScheduler.dispatch();
		Oled::process();
		splashDismissScheduler.dispatch();
		ledScheduler.dispatch();
		songListTimeoutScheduler.dispatch();
		songListDelayScheduler.dispatch();
		lt.lap(looptime::S_SCHED);

		pairingTimeout();
		pairProcess();

		bleProcess();
		lt.lap(looptime::S_BLEPROC);

		// A link without an accepted peer outside pairing: B once more, then K,1
		secureWatchdog();

		// An accepted link that carries nothing (BE-1): K,1, then module restart
		staleLinkWatchdog();

		// Auto-reconnect to the bonded Remote device (non-blocking); not during pairing and not without a stored remote
		if (_bleState == BleState::READY && _reconnectNeeded && remoteKnown() && !Bluetooth::isPairing() && !Bluetooth::isConnected() && Bluetooth::isIdle()
			&& (stmcpp::systick::getDuration() - _lastReconnectAttempt) > RECONNECT_INTERVAL) {
			_lastReconnectAttempt = stmcpp::systick::getDuration();
			Debug::log(Debug::Level::DEBUG, "ble", "reconnect attempt");
			Bluetooth::reconnect(settings::remoteAddr());
		}

		while (Bluetooth::isCommandAvailable()) {
			std::unique_ptr<Bluetooth::Command> command = Bluetooth::getCommand();
			if (!command) break;

			using PS = Bluetooth::PairingState;
			PS pairing = Bluetooth::pairingState();

			switch (command->getType()) {
				case Bluetooth::Command::Type::ADV_CONNECTABLE:
					if (pairing == PS::SCANNING) {
						auto *adv = static_cast<Bluetooth::AdvConnectableCommand *>(command.get());
						if (adv->getName() == Bluetooth::REMOTE_NAME) {
							Debug::log(Debug::Level::INFO, "ble", "pairing: remote found %s", adv->getAddr().c_str());
							_pairAddrType = static_cast<uint8_t>(adv->getConnected());
							_pairRetried = false;
							if (Bluetooth::stopScan() && Bluetooth::connectTo(_pairAddrType, adv->getAddr().c_str())) {
								Bluetooth::setPairingState(PS::CONNECTING);
							} else {
								// Command queue full: X/C were not sent, do not wait 15 s for the timeout
								Debug::log(Debug::Level::WARNING, "ble", "pairing: command queue full");
								Bluetooth::stopScan();
								pairingFinished(false, pairing);
							}
						}
					}
					break;

				case Bluetooth::Command::Type::CONN_PARAM: {
					const linkstats::ConnParams &p = Bluetooth::linkStats().params;
					Debug::log(Debug::Level::INFO, "ble", "conn params: interval %u.%02u ms, latency %u, timeout %u ms", static_cast<unsigned>(p.interval * 125 / 100),
							   static_cast<unsigned>(p.interval * 125 % 100), static_cast<unsigned>(p.latency), static_cast<unsigned>(p.timeout * 10));
					break;
				}

				case Bluetooth::Command::Type::PHY_UPDATED:
					Debug::log(Debug::Level::INFO, "ble", "phy tx %u rx %u (1 = 1M, 2 = 2M, 3 = coded)", static_cast<unsigned>(Bluetooth::linkStats().phyTx),
							   static_cast<unsigned>(Bluetooth::linkStats().phyRx));
					break;

				case Bluetooth::Command::Type::ERR_PHYUPDATE:
					Debug::log(Debug::Level::WARNING, "ble", "phy update refused");
					break;

				case Bluetooth::Command::Type::BONDED:
				case Bluetooth::Command::Type::SECURED:
					Debug::log(Debug::Level::INFO, "ble", "%s", command->getType() == Bluetooth::Command::Type::BONDED ? "bonded" : "secured");
					// Frames are executed only from a secured link with the correct address (stored remote / pairing)
					if (_peerAddrMatched && pairing == PS::BONDING) {
						// D3: secured is not enough, the handshake decides (a duplicate BONDED/SECURED does not restart it)
						if (!s_pair.active()) pairStart();
					} else if (_peerAddrMatched && !Bluetooth::isPairing()) {
						Bluetooth::setBonded(true);
						Bluetooth::setPeerAccepted();
						// Long range: ask for Coded PHY S8 on this link (not remembered by the module, so on every connection)
						if (!Bluetooth::requestCodedPhy()) Debug::log(Debug::Level::DEBUG, "ble", "coded PHY request not queued");
					} else {
						Debug::log(Debug::Level::WARNING, "ble", "secured link from unexpected peer, K,1");
						if (Bluetooth::isConnected() && !Bluetooth::queueCommand("K,1")) Debug::log(Debug::Level::WARNING, "ble", "K,1 not queued");
						if (pairing == PS::BONDING) pairingFinished(false, pairing);
					}
					break;

				case Bluetooth::Command::Type::ERR_SEC:
					Debug::log(Debug::Level::WARNING, "ble", "ERR_SEC");
					if (pairing == PS::BONDING) {
						s_pair.reset();
						Bluetooth::setPairPending(false);
						if (!Bluetooth::queueCommand("K,1")) Debug::log(Debug::Level::WARNING, "ble", "K,1 not queued");
						pairingFinished(false, pairing);
					} else if (!Bluetooth::isPairing() && Bluetooth::isConnected()) {
						// Securing failed (the peer does not have our key, e.g. a spoofed address) → disconnect
						if (!Bluetooth::queueCommand("K,1")) Debug::log(Debug::Level::WARNING, "ble", "K,1 not queued");
					}
					break;

				case Bluetooth::Command::Type::CONNECT: {
					// %CONNECT,<address type 0/1>,<MAC>% — the first parameter is the address type, not the connection state
					const std::string &addr = static_cast<Bluetooth::ConnectCommand *>(command.get())->getAddr();
					Debug::log(Debug::Level::INFO, "ble", "connect %s", addr.c_str());
					// New connection: nothing from the previous one applies (peer acceptance, frame queue, B after STREAM_OPEN)
					_secureOnStreamOpen = false;
					_peerAddrMatched = false;
					Bluetooth::resetPeer();
					Bluetooth::linkStats().onConnect();
					Bluetooth::setConnected(true);
					Bluetooth::setBonded(false);
					_reconnectNeeded = false;
					secureWatchArm();
					if (pairing == PS::SCANNING) {
						// Nobody should connect to us while scanning (we are still looking for the remote) → disconnect, the scan keeps running
						Debug::log(Debug::Level::WARNING, "ble", "pairing: unexpected connect %s, K,1", addr.c_str());
						if (!Bluetooth::queueCommand("K,1")) Debug::log(Debug::Level::WARNING, "ble", "K,1 not queued");
					} else if (pairing == PS::CONNECTING) {
						if (addr == Bluetooth::pendingConnectAddr()) {
							_peerAddrMatched = true;
							// The user started pairing from the menu → secure and store the bond (no OLED prompt). B only after
							// %STREAM_OPEN%, as on reconnect: B right after %CONNECT% made the link drop in most pairings (bench 2026-10-25)
							_secureOnStreamOpen = true;
							Bluetooth::setPairingState(PS::BONDING);
						} else {
							// Someone else connected while waiting for the remote → disconnect, pairing failed
							Debug::log(Debug::Level::WARNING, "ble", "pairing: foreign connect %s", addr.c_str());
							Bluetooth::queueCommand("K,1");
							pairingFinished(false, pairing);
						}
					} else if (!Bluetooth::isPairing()) {
						const char *remote = settings::remoteAddr();
						if (remote[0] != '\0' && addr == remote) {
							_peerAddrMatched = true;
							// Paired remote (typically our auto-reconnect "C"). The link does not secure itself
							// (DS50002466, command B: after losing the link B is needed again; on the bench without B there was no
							// %SECURED% and the Remote showed the "Sparovat?" prompt). B only after %STREAM_OPEN%: B right after
							// %CONNECT% ended in %DISCONNECT% on the bench.
							_secureOnStreamOpen = true;
						} else {
							// Foreign device (phone, PC): a bond is created only by pairing from the menu → disconnect, no B
							Debug::log(Debug::Level::WARNING, "ble", "unknown device %s, K,1", addr.c_str());
							if (!Bluetooth::queueCommand("K,1")) Debug::log(Debug::Level::WARNING, "ble", "K,1 not queued");
						}
					}
					GUI::renderForce();
					break;
				}

				case Bluetooth::Command::Type::STREAM_OPEN:
					Debug::log(Debug::Level::INFO, "ble", "stream open");
					Bluetooth::linkStats().onStreamOpen(stmcpp::systick::getTicks());
					Bluetooth::setConnected(true);
					Bluetooth::setStreamOpen(true);
					secureWatchArm();
					if (_secureOnStreamOpen) {
						// B with the stored key → %SECURED% within ~0.2 s, no OLED prompt
						_secureOnStreamOpen = false;
						if (!Bluetooth::queueCommand("B")) {
							if (pairing == PS::BONDING) {
								Debug::log(Debug::Level::WARNING, "ble", "pairing: B not queued");
								Bluetooth::queueCommand("K,1");
								pairingFinished(false, pairing);
							} else {
								Debug::log(Debug::Level::WARNING, "ble", "B not queued, retry in 3 s");
							}
						}
					}
					break;

				case Bluetooth::Command::Type::DISCONNECT:
				case Bluetooth::Command::Type::ERR_CONN:
					// RNBD350 bench 2026-11-07: when the peer vanishes (remote module reset or powered off) the module reports
					// %ERR_CONN% and never %DISCONNECT%; without this the base stayed "connected" with a dead link forever.
					// ERR_CONN while not connected is just a failed/cancelled connection attempt (Z, C timeout).
					if (command->getType() == Bluetooth::Command::Type::ERR_CONN && !Bluetooth::isConnected()) {
						Debug::log(Debug::Level::DEBUG, "ble", "connect attempt failed");
						break;
					}
					{
						Bluetooth::linkGone();
						linkstats::Stats &ls = Bluetooth::linkStats();
						bool errConn = command->getType() == Bluetooth::Command::Type::ERR_CONN;
						int rssi = ls.rssiNow(stmcpp::systick::getTicks());
						// FAULTS 2.2: right after a base boot the remote is still restarting its advertising after losing the old
						// link, the first CE ends in %CONNECT% + %ERR_CONN% before STREAM_OPEN and the module connects again
						// by itself. A link that never opened its stream is a failed setup, not a loss (not counted).
						bool lost = ls.onLost(errConn, stmcpp::systick::getTicks());
						const char *what = !lost ? "connect failed during setup" : errConn ? "link lost (ERR_CONN)" : "disconnect";
						Debug::log(Debug::Level::INFO, "ble", "%s, last rssi %d dBm, conn %u/%u/%u", what, rssi,
								   static_cast<unsigned>(ls.params.interval), static_cast<unsigned>(ls.params.latency),
								   static_cast<unsigned>(ls.params.timeout));
						// D3 bench 2026-12-05: after a rejected pairing the remote module wiped its bond but ours kept it; every
						// reconnect to the stored remote then dropped ~120 ms after %CONNECT%, forever. With both bond tables empty
						// the next reconnect bonds again (Just Works) and the remote accepts its stored base.
						if (!lost && _peerAddrMatched && !Bluetooth::isPairing() && ls.staleBondSuspected()) {
							ls.clearSetupFails();
							if (Bluetooth::queueCommand("U,Z")) {
								Debug::log(Debug::Level::WARNING, "ble", "%u setup failures in a row: stale bond, unbonding",
										   static_cast<unsigned>(linkstats::Stats::STALE_BOND_SETUP_FAILS));
							}
						}
					}
					_secureOnStreamOpen = false;
					_peerAddrMatched = false;
					Bluetooth::setConnected(false);
					_reconnectNeeded = true;
					if (_bleState == BleState::READY) bleStopAdvertising();
					if (pairLinkDown()) {
						// handshake interrupted: failed, no retry
					} else if (pairing == PS::CONNECTING || pairing == PS::BONDING) {
						if (!_pairRetried && Bluetooth::connectTo(_pairAddrType, Bluetooth::pendingConnectAddr())) {
							_pairRetried = true;
							Debug::log(Debug::Level::INFO, "ble", "pairing: link dropped, connecting again");
							Bluetooth::setPairingState(PS::CONNECTING);
						} else {
							pairingFinished(false, pairing);
						}
					}
					GUI::renderForce();
					break;

				case Bluetooth::Command::Type::REBOOT:
					{
						uint32_t since = 0;
						if (Bluetooth::noteReboot(since)) {
							// Not after our own R,1 / RST: brown-out or reset of the module itself (it would otherwise look like a lost link)
							Debug::log(Debug::Level::WARNING, "ble", "module reboot (unexpected), %lu ms since the last one", static_cast<unsigned long>(since));
						} else {
							Debug::log(Debug::Level::WARNING, "ble", "module reboot");
						}
					}
					_secureOnStreamOpen = false;
					_peerAddrMatched = false;
					Bluetooth::setConnected(false);
					Bluetooth::setBonded(false);
					_reconnectNeeded = true;
					if (_bleState == BleState::READY) bleStopAdvertising();
					s_pair.reset();
					GUI::closePairingConfirm();
					if (Bluetooth::isPairing()) pairingFinished(false, pairing);
					break;

				default:
					// Other status messages only into the debug log (never into the CDC — it carries the protocol)
					Debug::log(Debug::Level::DEBUG, "ble", "status type %u", static_cast<unsigned>(command->getType()));
					break;
			}
		}
		lt.lap(looptime::S_REST);
	}

}

static void bleFailed(uint16_t code, const char *what) {
	_bleState = BleState::DOWN;
	_bleWasDown = true;
	_bleRetryAt = stmcpp::systick::getDuration();
	Bluetooth::setUp(false);
	// Dead module: the link is void (otherwise the router would "forward" into the dead module and STATUS_RESP would report ble=1)
	Bluetooth::setConnected(false);
	Bluetooth::setBonded(false);
	_secureOnStreamOpen = false;
	_peerAddrMatched = false;
	_reconnectNeeded = true;
	if (!_bleErrorRecorded) {
		_bleErrorRecorded = true;
		Debug::log(Debug::Level::ERROR, "ble", "RN4870 %s failed, running without BLE, retry every 60 s", what);
		fault::recordNonFatal(code, reinterpret_cast<uint32_t>(__builtin_return_address(0)));
	} else {
		Debug::log(Debug::Level::WARNING, "ble", "RN4870 %s failed again", what);
	}
}

// Start at boot (before USB): blocking init, then the configuration goes into the state machine
// No %REBOOT% after the RST pulse: configure anyway. A module whose RST line is broken (bad joint) still works over UART,
// and the Bluetooth info page tells the two faults apart ("Modul: OK, bez RST" vs "neodpovida" / "mlci").
static void bleBootStart() {
	if (Bluetooth::init()) Debug::log(Debug::Level::WARNING, "ble", "no %%REBOOT%% after reset, configuring anyway");
	if (Bluetooth::configure()) {
		bleFailed(Bluetooth::resetConfirmed() ? fault::ERR_BLE_CONFIGURE : fault::ERR_BLE_INIT, Bluetooth::resetConfirmed() ? "configure" : "init");
		return;
	}
	_bleState = BleState::CONFIGURING;
}

// Configuration failed: "init" when the reset did not bring a %REBOOT% either (module silent), else "configure"
static void bleConfigFailed() {
	if (Bluetooth::resetConfirmed()) bleFailed(fault::ERR_BLE_CONFIGURE, "configure");
	else bleFailed(fault::ERR_BLE_INIT, "init");
}

// D3 audit B1: the base is a central, it must never be a connectable peripheral (a phone could otherwise connect to it)
static void bleStopAdvertising() {
	if (!Bluetooth::queueCommand("Y")) Debug::log(Debug::Level::DEBUG, "ble", "Y not queued");
}

// Once per pass through the loop; nothing blocks
static void bleProcess() {
	using RS = Bluetooth::RestartState;
	using CS = Bluetooth::ConfigState;
	switch (_bleState) {
		case BleState::CONFIGURING:
			if (Bluetooth::configState() == CS::DONE) {
				_bleState = BleState::READY;
				Bluetooth::setUp(true);
				bleStopAdvertising();
				if (_bleWasDown) Debug::log(Debug::Level::INFO, "ble", "RN4870 init ok after retry");
				_bleWasDown = false;
			} else if (Bluetooth::configState() == CS::FAILED) {
				bleConfigFailed();
			}
			break;
		case BleState::READY:
			if (Bluetooth::wedged()) bleFailed(fault::ERR_BLE_INIT, "not responding");
			break;
		case BleState::DOWN:
			if (!Bluetooth::isPairing() && (stmcpp::systick::getDuration() - _bleRetryAt) > BLE_RETRY_INTERVAL) {
				Bluetooth::restart();
				_bleState = BleState::RESTARTING;
			}
			break;
		case BleState::RESTARTING:
			if (Bluetooth::restartState() == RS::SUCCEEDED) {
				Bluetooth::restartAck();
				if (Bluetooth::configure()) bleFailed(fault::ERR_BLE_CONFIGURE, "configure");
				else _bleState = BleState::CONFIGURING;
			} else if (Bluetooth::restartState() == RS::FAILED) {
				// No %REBOOT%: configure anyway (see bleBootStart)
				Bluetooth::restartAck();
				if (Bluetooth::configure()) bleFailed(fault::ERR_BLE_INIT, "init");
				else _bleState = BleState::CONFIGURING;
			}
			break;
	}
}

// Wait with watchdog kicking (signalError: the blinking lasts longer than the loop watchdog)
static void waitKicking(uint32_t ms) {
	uint32_t start = stmcpp::systick::getTicks();
	while (stmcpp::systick::getTicks() - start < ms) wdg::kick();
}

// Unrecoverable error: ERROR record with a code (+ log line), ~3 s of red blinking, then reset (with a probe bkpt)
[[gnu::noinline]] void signalError(uint16_t code) {
	uint32_t caller = reinterpret_cast<uint32_t>(__builtin_return_address(0));
	Debug::log(Debug::Level::ERROR, "sys", "error %u, reset in 3 s", static_cast<unsigned>(code));
	// Pseudo-frame: r0 = code, lr = pc = call site
	const uint32_t frame[8] = {code, 0, 0, 0, 0, caller, caller, 0x01000000};
	fault::record(fault::Kind::ERROR, frame, 0, code);
	for (int i = 0; i < 3; ++i) {
		LED::frontStrip.setColor(LED::Color(255, 0, 0, 0.5));
		LED::update();
		waitKicking(500);
		LED::frontStrip.setColor(LED::Color(0, 0, 0, 0.0));
		LED::update();
		waitKicking(500);
	}
	fault::finish();
}

void stmcpp::error::globalFaultHandler(std::uint32_t hash, std::uint32_t code) {
	// Error reported by the stmcpp library: r0 = module hash, r1 = error code, lr = pc = call site
	uint32_t caller = reinterpret_cast<uint32_t>(__builtin_return_address(0));
	const uint32_t frame[8] = {hash, code, 0, 0, 0, caller, caller, 0x01000000};
	fault::capture(fault::Kind::ERROR, frame, 0, static_cast<uint16_t>(fault::ERR_STMCPP | (code & 0x7FFF)));
}

// HardFault/MemManage/BusFault/UsageFault/NMI: naked stubs in fault.cpp → fault::capture
