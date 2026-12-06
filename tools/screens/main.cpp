// Screen export tool for the base: runs the real GUI code (src/menu.cpp, lib/ui, lib/gfx) on
// the host with stubbed hardware and saves every screen as a PNG plus an index.html contact
// sheet and sheet.png. Usage: screens <output dir> [scale]
// (tools/screens/export.sh builds and runs it).

#include "host.hpp"
#include "menu.hpp"
#include "oled.hpp"
#include "screenshot.hpp"

#include <boot/oled_frame.hpp> // lib/bootloader: the bootloader draws into this frame type
#include <ui/progress.hpp>

#include <stmcpp/systick.hpp>

#include <cstdlib>
#include <cstring>

extern Oled::OledBuffer frameBuffer;

using E = ui::InputEvent;

static shot::Exporter *exporter = nullptr;
static int			   counter	= 0;

// Song codes as the PC player lists them (file stems in midicontrol-sw/songs)
static const char SONGS[] = "401;403;406A;406B;407;512;513;516;517;519;523";

static void snap(const char *name, const char *caption) {
	GUI::renderForce();
	GUI::render();
	char file[64];
	std::snprintf(file, sizeof(file), "%02d_%s", ++counter, name);
	exporter->save(file, caption, 128, 64, [](int x, int y) { return frameBuffer.getPixel(x + 2, y) != 0; });
}

static void key(E event) {
	GUI::keypress(event);
	GUI::render();
}

static void down(int n) {
	for (int i = 0; i < n; i++) key(E::Down);
}

// Lets the GUI run for ms milliseconds (text scrolling); render() advances it by 30 ms
static void run(int ms) {
	for (int t = 0; t < ms; t += 30) {
		stmcpp::systick::ticks_ += 30;
		GUI::render();
	}
}

static void songList(const char *list, bool hasMore) {
	GUI::handleSongListResponse(list, static_cast<uint8_t>(std::strlen(list)), hasMore);
	GUI::render();
}

int main(int argc, char **argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: %s <output dir> [scale]\n", argv[0]);
		return 2;
	}
	shot::Exporter ex(argv[1], argc > 2 ? std::atoi(argv[2]) : 4);
	exporter = &ex;
	stmcpp::systick::ticks_ = 10000; // BLE activity animation idle

	GUI::init();
	GUI::setRequestSongListCallback([](uint16_t) { host::state.requests++; });
	GUI::setPlaySongCallback([](const char *) {});
	GUI::setStopCallback([] {});
	snap("splash", "Splash after power-on: closes by itself after 3 s; once a key was pressed it stays until Enter (Up/Down alone do not close it)");

	key(E::Enter); // the splash timer's Enter (no real key came first, so it closes the splash; P1-8)
	snap("main_play", "Main menu, Prehraj selected");
	key(E::Down);
	snap("main_record", "Main menu, Nahraj selected");
	key(E::Down);
	snap("main_settings", "Main menu, Nastaveni selected");

	key(E::Enter);
	snap("settings_led", "Settings: LED (checkbox)");
	key(E::Down);
	snap("settings_power", "Settings: organ power (checkbox, off)");
	key(E::Enter);
	snap("settings_power_on", "Settings: organ power on");
	key(E::Enter);
	key(E::Down);
	snap("settings_firmware", "Settings: Verze FW");
	key(E::Down);
	snap("settings_display", "Settings: Displej");
	key(E::Down);
	snap("settings_bluetooth", "Settings: Bluetooth");
	key(E::Down);
	snap("settings_pair", "Settings: Sparovat ovladac");
	run(4000);
	snap("settings_pair_scrolled", "Settings: long item scrolled");
	key(E::Down);
	snap("settings_service", "Settings: Servis (submenu)");
	key(E::Down);
	snap("settings_back", "Settings: Zpet (back)");

	// Info screens: back up to Verze FW
	key(E::Up);
	key(E::Up);
	key(E::Up);
	key(E::Up);
	key(E::Up);
	key(E::Enter);
	snap("info_firmware", "Firmware info");
	key(E::Enter);
	key(E::Down);
	key(E::Enter);
	snap("info_display", "Song display info");
	key(E::Enter);
	key(E::Down);
	key(E::Enter);
	snap("info_bluetooth", "Bluetooth info");
	key(E::Enter);
	key(E::Down);
	key(E::Enter);
	snap("pairing_search", "Pairing: searching for the remote");
	GUI::showPairingAwaitingPeer();
	snap("pairing_wait_remote", "Pairing: Ano given on the base, waiting for the remote's answer");
	GUI::showPairingResult("Sparovano", "D88039FA1B2C");
	snap("pairing_done", "Pairing: paired, with the remote's address (closes itself after 5 s)");
	key(E::Enter);
	key(E::Enter);
	GUI::showPairingResult("Ovladac nenalezen");
	snap("pairing_not_found", "Pairing: remote not found (closes itself after 5 s)");
	key(E::Enter);
	key(E::Down);
	key(E::Enter);
	snap("service_midi", "Servis: Ident. MIDI (checkbox)");
	key(E::Down);
	key(E::Enter);
	key(E::Down);
	key(E::Enter);

	// Song list
	key(E::Up);
	key(E::Up);
	key(E::Up);
	key(E::Enter);
	GUI::songListDelayShow();
	snap("songs_loading", "Song list, loading");
	songList(SONGS, false);
	snap("songs_first", "Song list, first entry");
	down(2);
	snap("songs_middle", "Song list, middle");
	down(20);
	snap("songs_last", "Song list, end (Zpet)");
	key(E::Enter);
	key(E::Enter);
	GUI::songListTimeout();
	snap("songs_timeout", "Song list, PC does not answer");
	key(E::Enter);
	key(E::Enter);
	songList("", false);
	snap("songs_empty", "Song list, empty folder");
	key(E::Enter);

	// Playback
	GUI::showStarting("406A");
	snap("now_playing_starting", "Now playing, organ warming up (v3 SIGNAL_STARTING)");
	GUI::showNowPlaying("406A");
	snap("now_playing", "Now playing, no section yet");
	GUI::setNowPlayingAnchor("Sloka 2");
	snap("now_playing_anchor", "Now playing, section from the PC");
	GUI::setNowPlayingAnchor("Sloka 2 +2");
	snap("now_playing_repeats", "Now playing, two repeats of the verse left");
	key(E::Enter);
	snap("now_playing_stopping", "Now playing, OK pressed: stopping");
	GUI::dismissNowPlaying();
	snap("now_playing_stopped", "Now playing, stopped (shown for a moment)");
	stmcpp::systick::ticks_ += 2000;
	GUI::render();

	// C3: Nahraj
	down(20); // the pairing part left Nastaveni open: Zpet to the main menu
	key(E::Enter);
	GUI::setRecordCallback([](bool) {});
	key(E::Up); // the cursor is on Nastaveni; Nahraj is above it
	key(E::Enter);
	snap("record_starting", "Nahraj: RECORD_SONG sent, the PC warms the organ up (Priprava)");
	GUI::recordingSignal(true);
	snap("record_recording", "Recording: state title, Stop button");
	key(E::Enter);
	snap("record_stopping", "Enter pressed: RECORD_SONG [0] sent, waiting for the PC");
	GUI::recordingSignal(false);
	snap("record_idle", "Recording finished: back in the main menu");
	key(E::Enter);
	GUI::recordingFailed(routercore::Failure::Nak, protocol::NakReason::BUSY);
	snap("record_busy", "The PC refused: a song plays or an update runs");
	key(E::Enter);
	key(E::Enter);
	GUI::recordingFailed(routercore::Failure::Nak, protocol::NakReason::UNKNOWN_MSG);
	snap("record_nosupport", "The PC is protocol v1 and cannot record");
	key(E::Enter);

	// Item 12: emergency abort, 5 s or a key, then the main menu
	GUI::abortAll(true);
	snap("abort_organ", "Emergency stop: Nouzove / Preruseno in the big font");
	key(E::Enter);
	// Item 17: error screens (any screen, 5 s or a key)
	GUI::requestFailed(protocol::MsgType::PLAY_SONG, routercore::Failure::Nak, "PC zaneprazdneno");
	snap("error_nak", "Request refused: Chyba + the reason");
	key(E::Enter);
	GUI::requestFailed(protocol::MsgType::PLAY_SONG, routercore::Failure::NoAnswer, "");
	snap("error_timeout", "Request without answer: Bez odpovedi / Zkus znovu");
	key(E::Enter);
	GUI::requestFailed(protocol::MsgType::PLAY_SONG, routercore::Failure::NoAnswer, "");
	snap("error_connlost", "Second timeout within 10 s: Odpojeno / Cekam na PC");
	key(E::Enter);

	GUI::showFwProgress("Prenos do ovladace", 42);
	snap("fw_remote_update", "Remote firmware update relayed");
	GUI::hideFwProgress();

	host::state.pcAlive = false;
	snap("no_pc", "PC not connected: overlay over the main menu");
	key(E::Enter);
	snap("no_pc_settings", "PC not connected: Nastaveni opened from the overlay");
	down(6);
	key(E::Enter);
	snap("no_pc_pairing", "PC not connected: pairing from Nastaveni");
	key(E::Enter);
	key(E::Down);
	key(E::Enter);
	snap("no_pc_back", "PC not connected: Zpet returns to the overlay");
	host::state.pcAlive = true;
	snap("pc_back", "PC connected again: main menu");
	host::state.connected = false;
	snap("status_no_remote", "Main menu, remote not connected");
	host::state.remoteAddr = "";
	snap("main_unpaired", "Main menu, no remote paired yet");
	host::state.pcAlive = false;
	snap("no_pc_unpaired", "PC not connected, no remote paired yet: the overlay carries the hint");

	// Base bootloader screens (not the application GUI): the bootloader renders them with ui::drawProgress into a
	// boot::oled::Frame (lib/bootloader src/oled.cpp, texts in bootloader/src/main.cpp displayInit). Same code, host frame.
	{
		uint8_t			  pixels[boot::oled::Frame::kWidth * boot::oled::Frame::kHeight / 8] = {};
		boot::oled::Frame frame(pixels);
		ui::drawProgress(frame, gfx::text::Font_7x10, boot::oled::Frame::kWidth, "Chybi firmware", "Pripojte PC", 0);
		char file[64];
		std::snprintf(file, sizeof(file), "%02d_%s", ++counter, "bootloader_no_firmware");
		ex.save(file, "Base bootloader, no bootable firmware (blank, damaged or ECC safe mode, BP-12): waits for the PC without timeout",
				128, 64, [&](int x, int y) { return frame.getPixel(x, y) != 0; });
	}

	ex.writeSheet();
	ex.writeIndex("MIDIControl base - screens");
	return 0;
}
