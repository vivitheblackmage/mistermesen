// test_bsx_rooms.cpp -- the BS-X room index (MnpBsxRoomIndex) and what picking
// a line does in Mesen (MnpBsxPickOf). Built and run by test_bsx_rooms.sh.
#include "Netplay/Mister/MnpBsxNet.h"
#include <cstdio>
#include <string>

static int failures = 0;

static void Check(bool ok, const char* what)
{
	if(!ok) {
		printf("FAIL: %s\n", what);
		failures++;
	}
}

static const char* PickName(MnpBsxPick p)
{
	switch(p) {
		case MnpBsxPick::Nothing: return "Nothing";
		case MnpBsxPick::Host: return "Host";
		case MnpBsxPick::Join: return "Join";
		case MnpBsxPick::Elsewhere: return "Elsewhere";
	}
	return "?";
}

// the line's pick, or "none" when the index has no line for the channel
static std::string PickAt(const MnpBsxRooms& rooms, uint16_t lci)
{
	auto it = rooms.find(lci);
	return it == rooms.end() ? "none" : PickName(MnpBsxPickOf(it->second));
}

static const std::string MD5 = "0f1e2d3c4b5a69788796a5b4c3d2e1f0";

int main()
{
	// an index as the server makes it: a server game, a room, a program (made-up games and ids)
	MnpBsxRooms real = MnpBsxRoomIndex(
		"0141 game NES 00112233445566778899aabbccddeeff Kung_Fu_(Japan)_(Rev_1).nes\n"
		"0148 a1b2c3d4 NES ffeeddccbbaa99887766554433221100 netpong.nes\n"
		"01AC play SNES 0123456789abcdef0123456789abcdef A_Program!_(Part_2_-_JP)\n");
	Check(real.size() == 3, "three lines");
	Check(PickAt(real, 0x141) == "Host", "a server game is hosted");
	Check(PickAt(real, 0x148) == "Join", "a room is joined");
	Check(PickAt(real, 0x1AC) == "Nothing", "a program of the broadcast list is left alone");
	Check(PickAt(real, 0x142) == "none", "a channel without a line");
	Check(PickAt(real, 0x123) == "none", "the town status is no line");
	const MnpBsxRoom& g = real.at(0x141);
	Check(g.id == "game" && g.core == "NES" && g.md5 == "00112233445566778899aabbccddeeff" && g.game == "Kung_Fu_(Japan)_(Rev_1).nes", "the game line's fields");
	Check(real.at(0x148).id == "a1b2c3d4", "the room's id");

	// other cores: only a MiSTer plays them
	MnpBsxRooms other = MnpBsxRoomIndex(
		"0150 a1b2c3d4 GB2P " + MD5 + " Tetris.gb\n"
		"0151 game GB2P " + MD5 + " Tetris.gb\n"
		"0152 0badcafe ao486 " + MD5 + " Doom\n"
		"0153 play GB2P " + MD5 + " x\n"
		"0154 game snes " + MD5 + " F-Zero.sfc\n"
		"0155 0badcafe Snes " + MD5 + " F-Zero.sfc\n");
	Check(PickAt(other, 0x150) == "Elsewhere", "a Game Boy room");
	Check(PickAt(other, 0x151) == "Elsewhere", "a Game Boy server game");
	Check(PickAt(other, 0x152) == "Elsewhere", "an ao486 room");
	Check(PickAt(other, 0x153) == "Nothing", "a program is left alone whatever its core");
	Check(PickAt(other, 0x154) == "Host", "the core's name in any case (game)");
	Check(PickAt(other, 0x155) == "Join", "the core's name in any case (room)");

	// lines that do not fit are skipped, the others kept
	MnpBsxRooms bad = MnpBsxRoomIndex(
		"0000 game NES " + MD5 + " zero.nes\n"            // channel 0
		"4000 game NES " + MD5 + " high.nes\n"            // above the 14 bits
		"01ZZ game NES " + MD5 + " nothex.nes\n"
		"00000161 game NES " + MD5 + " long.nes\n"        // more than 7 characters
		"0162 game NES 0f1e2d3c4b5a69788796a5b4c3d2e1f short.nes\n"
		"0163 game NES 0f1e2d3c4b5a69788796a5b4c3d2e1fg nothex.nes\n"
		"0164 room-1 NES " + MD5 + " id.nes\n"
		"0165 game NES_2 " + MD5 + " core.nes\n"
		"0166 game NES " + MD5 + " a/b.nes\n"
		"0167 game NES " + MD5 + " ..\n"
		"0168 game NES " + MD5 + "\n"                     // no game
		"0169 game " + MD5 + " x.nes\n"                   // no core
		"\n"
		"garbage\n"
		"016A game NES " + MD5 + " " + std::string(400, 'x') + "\n"
		"016B game NES " + MD5 + " ok.nes\r\n"            // CRLF
		"016C\tgame\tNES\t" + MD5 + "\ttabs.nes\n"
		"016D game NES " + MD5 + " Kung Fu.nes\n"         // (a space: the first word, as Main's sscanf)
		"016e game NES " + MD5 + " lower.nes");           // the last line without its newline
	Check(bad.size() == 4, "only the lines that fit");
	Check(PickAt(bad, 0x16B) == "Host" && bad.at(0x16B).game == "ok.nes", "CRLF line");
	Check(PickAt(bad, 0x16C) == "Host" && bad.at(0x16C).game == "tabs.nes", "tabs between the fields");
	Check(PickAt(bad, 0x16D) == "Host" && bad.at(0x16D).game == "Kung", "a space ends the game's name");
	Check(PickAt(bad, 0x16E) == "Host", "lower-case hex, no newline at the end");
	Check(PickAt(bad, 0x161) == "none" && PickAt(bad, 0x0016) == "none", "a channel of 8 characters is not cut to 7");

	// a channel twice: the later line (as Main's map)
	MnpBsxRooms twice = MnpBsxRoomIndex("0170 game NES " + MD5 + " a.nes\n0170 abcd1234 NES " + MD5 + " a.nes\n");
	Check(PickAt(twice, 0x170) == "Join", "the later line for a channel");

	// empty, and at most 255 lines
	Check(MnpBsxRoomIndex("").empty(), "an empty index");
	std::string many;
	char line[96];
	for(int i = 1; i <= 300; i++) {
		snprintf(line, sizeof(line), "%04X game NES %s g%d.nes\n", i, MD5.c_str(), i);
		many += line;
	}
	MnpBsxRooms most = MnpBsxRoomIndex(many);
	Check(most.size() == 255 && most.count(255) && !most.count(256), "at most 255 lines");

	printf(failures ? "%d FAILED\n" : "all passed\n", failures);
	return failures ? 1 : 0;
}
