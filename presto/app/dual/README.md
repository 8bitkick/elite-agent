# One Elite Agent for BBC Master 128 and Model B

Build from the repository root with Bash, Python 3, patch, Arm GNU 14.2.rel1
on PATH and PICO_SDK_PATH set to Pico SDK 2.2.0.

```sh
presto/app/dual/build.sh
shasum -a 256 presto/app/build/dual/elite-agent.bin
```

The tested `bbc-auto-20261215` package is 748,704 bytes. Its SHA-256 is
`e129c43a9fc657fa3813c8424ca682ad229625eb77129f14431ab2b7df7bf2a3`.
For a new build identity, set ELITE_VERSION before building.

## Installation

Use firmware that supports paired BBC plugins (APP_BBC_PAIR, 0x103).
**Older firmware can erase the current plugin before rejecting the package.**
The original v0.9.9 firmware lacks this support. Finish saving and keep a copy of
any valuable disc image. Upload only `presto/app/build/dual/elite-agent.bin`
in the web plugin panel. The two linked images in its subdirectories have fixed
offsets inside the package and cannot be installed separately. The UF2 and the
game discs are supplied separately. The existing `presto/app/build.sh` command
still produces the standalone Master plugin.

The firmware chooses the image on boot. Switch BBC machines without reinstalling.
The Master uses SRAM. The Model B uses up to 40 KiB of PSRAM for plugin state.
Standard Model B Elite needs no sideways RAM. Solid Elite on Model B needs four
16 KiB sideways RAM banks.

## Startup and verification

The agent recognises supported versions of standard Elite and Solid Elite in
RAM. It waits for the title screen on the Model B and accepts a title or docked
screen on the Master. A stable match for 250 emulated frames (five seconds at
50 Hz) starts the pilot and requests JAMESON. Turbo shortens the real wait.
Loss of recognition, an edition change or reset cancels an unfinished countdown.
Stop holds the agent off through software resets. Start requires a recognised
screen and bypasses the delay. Another game should remain idle indefinitely.

Check `/api/status` for the active machine and agent version and `/api/program`
for the countdown and commander. Test both BBC machines, a non-Elite disc,
Stop during countdown and a cold reload of a saved commander.

The Model B player changes are applied to a temporary copy under the build
directory. The player's coroutine state numbers depend on C source line numbers.
Compare both child binaries after changing the shared sources. The packer checks
each child's identity, CRC, link addresses and entry points before writing the
combined file. Keep the two ELF and map files with the corresponding build.
