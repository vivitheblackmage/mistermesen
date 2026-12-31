# Mesen netplay with MiSTer

Play NES and SNES games online between a PC running Mesen and a [MiSTer FPGA](https://github.com/MiSTer-devel/Wiki_MiSTer/wiki),
or between two PCs. It uses the same netplay protocol and lobby server as
[NES netplay for MiSTer](https://github.com/vivitheblackmage/misternetplay), so a
Mesen player can host a room that MiSTer players join, and the other way round.

Both sides run the same game in lockstep: only the controller input is sent,
with a small fixed input delay (4 frames by default). With a lobby server,
players need no port forwarding: the host's game shows up as a room, the
others pick it, and the two computers connect directly to each other when
possible, otherwise through the server.

With a netplay-server, Mesen's Satellaview (BS-X) also gets the server's
broadcast, as a MiSTer does: the BS-X town, its rooms and games, which start
netplay, and the live and real-time channels its programs use. The Zelda world
of NES netplay for MiSTer's Zelda pack runs in Mesen too, together with players
on a MiSTer: open the pack's `BS-X-Zelda.sfc`.

This is an unofficial modification. It is not part of, or endorsed by, Mesen,
MesenCE or MiSTer-devel.

## Where the emulator comes from

| Part | Upstream repository | Base | Our changes |
| --- | --- | --- | --- |
| Emulator | [github.com/nesdev-org/MesenCE](https://github.com/nesdev-org/MesenCE) | release `2.2.1` (`20ba206`) | [`patches/`](patches) |

Mesen was written by Sour. MesenCE is its community-maintained continuation by
the nesdev-org contributors, and all credit for the emulator goes to them. This
repository holds only our changes, as patches on top of that exact upstream
version. `./setup.sh` clones MesenCE and applies them.

What the patches add:

- `Core/Netplay/Mister/`: the netplay engine, speaking the MiSTer netplay
  protocol (direct IP, or a netplay-server lobby with hole punching and relay),
  for NES and for SNES. In an SNES session Mesen runs as the MiSTer's SNES core
  does where it matters for the two to stay in step, and checks each frame's
  CRC against the other side's.
- The Satellaview client: the server's broadcast for Mesen's BS-X, its fast,
  live and real-time channels, and the town's rooms and games.
- A **Net Play → MiSTer netplay...** window: server, key, player name, delay,
  room list, Host, Join, direct IP.
- `Utilities/Timer`: the frame limiter measures time with a monotonic clock
  (the system clock can jump, which stalled emulation for seconds).

## Tested

- Mesen (Linux) ↔ MiSTer through the lobby server, with a direct connection.
- Mesen ↔ Mesen, direct IP and through the lobby server (direct and relayed):
  identical inputs and identical CPU RAM on every frame for over 1000 frames,
  at a steady 60 fps (`tools/test_pair.sh`).
- SNES: Mesen ↔ Mesen with identical inputs and RAM; Mesen against the MiSTer's
  SNES core in simulation with the same frame CRC (Pocky & Rocky to frame
  21,000, `tools/test_snes_crc.sh`); played against a MiSTer with the SNES core.
- Satellaview: against a netplay-server, headless (`tools/test_bsx_*.sh`): the
  broadcast, also a week of it with its 1 MB programs, the town's rooms and
  games starting netplay, and the real-time channels.

## What you need

| | Needed |
| --- | --- |
| Windows | Windows 10/11 64-bit. Download `mesen-netplay-<version>-windows-x64.zip` from the releases: self-contained, no .NET install needed. |
| Linux | x86-64 with SDL2 (`sudo apt install libsdl2-2.0-0`). Download `mesen-netplay-<version>-linux-x64.zip` from the releases (native AoT build, no .NET needed), or build it yourself, see below. |
| MiSTer | NES netplay for MiSTer v0.1.1 or later on the MiSTer side; for SNES, its SNES netplay core. |
| Game | The same ROM file as the other player (same md5). A lobby server can hand out games it is allowed to share; Mesen then downloads the room's game by itself. |
| Server (optional) | The [netplay-server](https://github.com/vivitheblackmage/misternetplay-server) of NES netplay for MiSTer, on a PC or Raspberry Pi, with port 7845 (UDP and TCP) forwarded to it. |
| Satellaview (optional) | Your own BS-X BIOS dump, and a server with its broadcast on. The window's box "Satellaview: the BS-X town from this server" is on by default. |

## Playing

1. Start Mesen and open **Net Play → MiSTer netplay...**
2. The first time, fill in **Server and player**: the server's address
   (`host:7845`), its key and your name. Optionally a **game folder** where
   Mesen looks for games. The settings are saved and the section folds away.
3. **Join:** pick a room in the list (it refreshes by itself) and click **Join**
   or double-click it. You do not need to load the game first: Mesen uses the
   loaded game, the server's copy (downloaded to `NetplayGames`), one of your
   recent games or the game folder, all checked by md5, and asks you for the
   file only if it finds none.
   **Host:** click **Host a game** and pick the loaded game, one of the
   server's games, a recent game, or a file.
4. The status bar at the top shows what is happening, for example
   `Playing - playing with MiSTer-1a2b (delay 4, direct)`. **Stop** ends it.

Without a server, use **Direct IP**: the host clicks Host (and forwards UDP
port 7845 to the PC), the other player types the host's address and clicks Join.

**Choosing the delay:** a frame is about 16.7 ms. Each player's input travels
one way to the other, and a delay of D frames leaves D - 1 frames for that.
So D = 1 + (half the ping + some jitter) / 16.7, rounded up; at least 2. About
20 ms ping: 2. 60 ms: 3, or 4 for safety. Through the relay, the trip goes via
the server. The window's margin shows how much is left: near 0 means raise it.

Player 1 is the host. Use Mesen's player 1 controller settings; the input of
the other side goes to player 2.

## Troubleshooting

| What you see | What to do |
| --- | --- |
| `Different ROM file` | both players need the exact same file (same md5) |
| `Different save (.sav) file` | the game has battery saves and they differ; use the same `.sav` on both sides or none |
| `cannot reach server` / `no answer from the server` | wrong address, or the server is not running or not forwarded |
| `wrong key` | the key must be the one in the server's `netplay-server.ini` |
| `need the game` in the room list | load the same game file first (the server does not have it) |

Not supported yet: rollback, spectators, more than two players, FDS, NSF, Vs.
System. NES has no per-frame checksum between the two sides yet, so a desync
would show on screen, not as a message. SNES sessions compare each frame's CRC
and end the session on a desync.

## Building

Linux (Ubuntu 24.04):

```sh
sudo apt install -y git clang make zip libsdl2-dev dotnet-sdk-8.0
./setup.sh
cd MesenCE && make -j"$(nproc)"
# run: MesenCE/bin/linux-x64/Release/Mesen
```

Windows: after `./setup.sh` (or `git clone` of MesenCE at `20ba206` and
`git am patches/*.patch`), build as MesenCE describes in its `COMPILING.md`
(Visual Studio with the C++ tools and the .NET 8 SDK). With Visual Studio 2026,
add `-p:PlatformToolset=v145` to the MSBuild command.

Tests: `tools/test_pair.sh <folder>` runs two headless Mesens against each
other and compares their inputs and memory on every frame.

## Licence

GPL-3.0, as MesenCE (see `LICENSE`). Only put games on a server that you are
allowed to share.

## Updates

- **v0.3: the whole broadcast, and the Zelda world at full pace.** Mesen takes
  a netplay-server's broadcast of up to 17 MB, so also a week of it with its
  1 MB programs; before, 4 MB, without the largest ones. A program's live
  channels come as fast on either of the Satellaview's two streams: in the
  Zelda pack's world there is a new packet for every frame (41 to 60 of 60
  before).
- **v0.2: SNES and Satellaview.** SNES netplay with a MiSTer running the SNES
  netplay core, or with another Mesen, with a per-frame CRC check. The window
  lists NES and SNES rooms and games. Mesen's BS-X gets a netplay-server's
  broadcast: the town, the player's name, the rooms and games that start
  netplay from the town, and the live and real-time channels (over UDP, as a
  MiSTer).
- **Ping and margin in the window:** round trip to the server and to the other
  player (direct connection), how many frames early the other player's input
  arrives (out of delay - 1), and how often the game had to wait.
- **Clearer netplay window:** a status bar, the room list refreshes by itself,
  and Join and Host find and load the game by themselves (loaded game, server,
  recent games, game folder, or a file you pick), so it no longer has to be
  loaded by hand on both sides first.
- **Player 2's controller always reaches the game.** Mesen has no controller on
  port 2 by default, so when Mesen was player 2, its own input never reached the
  game in Mesen while the MiSTer applied it; the two games drifted apart once
  player 2's input mattered (Gun.Smoke co-op, after about 30 seconds). During a
  session, ports 1 and 2 are now standard controllers, the expansion port and
  Mesen's automatic input configuration are off, and the settings are restored
  afterwards. `tools/test_pair.sh` now checks that player 2's controller is read
  on every frame.
- **A second Join or Host no longer ends the running session** (a double click
  used to make the other player see you leave).
- **Windows build** with Visual Studio (socket code moved to
  `Utilities/UdpSocket`, sources added to the Visual Studio projects).
- **Steady frame pacing:** Mesen's frame limiter uses a monotonic clock; the
  system clock can jump and stalled emulation for seconds.
- **First version:** lockstep netplay with fixed input delay, the netplay-server
  lobby with hole punching and relay fallback, direct IP, and downloading a
  room's game from the server.
