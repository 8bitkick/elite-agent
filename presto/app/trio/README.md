# Elite Agent for three Acorn machines

One optional download serves BBC Master, Model B and Acorn A3000 on Pimoroni Presto. The firmware chooses one child at boot. C64 and Spectrum leave the plugin installed and inactive.

## Install

1. Save progress and keep a copy of your previous plugin. Update to [RP2350 8-bit Retro v0.9.12](https://github.com/andriodious/rp2350-8-bit-retro/releases/tag/v0.9.12) or firmware that accepts **0x105** packages and A3000 splash callbacks. Older installers can erase the slot before rejecting this file.
2. On an Acorn machine, open **Plugin → Install plugin** in the Presto web interface and select `elite-agent.bin`. On A3000, wait for the desktop and close any menus first. Leave power connected through the progress display and restart. One installation replaces the single shared slot. Use the same panel for removal.
3. On BBC, load a supported Elite build and allow five seconds for identification and startup. See [BBC compatibility](../dual/README.md). On A3000, start **!Elite** from a writable copy of your disc. The web controls include Classic and Adaptive pilots, turbo and docking music. Back up media before using automatic saving.

## A3000 equipment purchases

This test build adds a fix for missed equipment selections at Leesti and Zaonce. Before confirming a purchase, the pilot checks that Equip Ship is open and that the highlighted row and item details agree. A refused button press or a missed selection that leaves Fuel highlighted can be retried up to twice per order. Once the game input queue accepts confirmation, the pilot checks the installed equipment and the exact change in credits. It stops if the outcome is uncertain.

The BBC payloads are unchanged from R40.5 Splash. The package still reports `bbc-auto-20261215`. Identify this test build by its size of 840,956 bytes and SHA-256 `54229f2145f329f4cb164094a80d016b94b270d77153dc3c825ef291248f5db6`. Local emulator checks passed. Presto verification of the equipment change is pending.

Run the focused regression test from the repository root without a ROM or disc image.

```sh
cc -std=c11 -O2 -Ipresto/app/trio/api tests/a3000_equipment.c -o /tmp/a3000-equipment
/tmp/a3000-equipment
```

## Rebuild and verify

Use Bash, patch, Python 3, Arm GNU 14.2.rel1 on PATH and Pico SDK 2.2.0 at PICO_SDK_PATH. Run from the repository root.

```sh
bash presto/app/trio/build.sh
python3 presto/app/trio/verify.py presto/app/build/trio/elite-agent.bin
```

The wrapper builds the BBC pair locally. It verifies the pinned BBC digest before adding the A3000 payload at offset 0xb7000. A changed compiler or BBC build needs a new layout and identity review. The default single-machine and dual BBC build entry points remain available.

GitHub builds a separate Linux artifact with `--source-rebuild` passed to both commands. Use this mode only for a fresh source build. It checks the linked BBC symbols, memory layout, package and child CRCs, identities, fixed offsets and A3000 digest. Linux produced different BBC bytes from the Mac reference. The default commands require the pinned hashes for this revision. The published R40.5 Splash binary predates the equipment change.

The existing BBC code and splash retain their upstream notices. The A3000 pilot and firmware interface files carry their own notices, including [GPLv3](COPYING). The A3000 child uses the existing Presto splash and synthesises its docking tunes from note data. No ROM, disc image or recorded audio is required for packaging. Keep third-party notices with redistributed components.
