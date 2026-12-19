# Elite Agent R40.5 Splash for three Acorn machines

One optional download serves BBC Master, Model B and Acorn A3000 on Pimoroni Presto. The firmware chooses one child at boot. C64 and Spectrum leave the plugin installed and inactive.

## Install

1. Save progress and keep a copy of your previous plugin. Update to [RP2350 8-bit Retro v0.9.12](https://github.com/andriodious/rp2350-8-bit-retro/releases/tag/v0.9.12) or firmware that accepts **0x105** packages and A3000 splash callbacks. Older installers can erase the slot before rejecting this file.
2. On an Acorn machine, open **Plugin → Install plugin** in the Presto web interface and select `elite-agent.bin`. On A3000, wait for the desktop and close any menus first. Leave power connected through the progress display and restart. One installation replaces the single shared slot. Use the same panel for removal.
3. On BBC, load a supported Elite build and allow five seconds for identification and startup. See [BBC compatibility](../dual/README.md). On A3000, start **!Elite** from a writable copy of your disc. The web controls include Classic and Adaptive pilots, turbo and docking music. Back up media before using automatic saving.

R40.5 keeps the internal BBC version string `bbc-auto-20261215`. Identify this package by its size of 840,724 bytes and SHA-256 `39c7973551e78cd59b9cabd1bede071a9981aae32cc5d2126db06c516e90993f`.

## Rebuild and verify

Use Bash, patch, Python 3, Arm GNU 14.2.rel1 on PATH and Pico SDK 2.2.0 at PICO_SDK_PATH. Run from the repository root.

```sh
bash presto/app/trio/build.sh
python3 presto/app/trio/verify.py presto/app/build/trio/elite-agent.bin
```

The wrapper builds the BBC pair locally. It verifies the pinned BBC digest before adding the A3000 payload at offset 0xb7000. A changed compiler or BBC build needs a new layout and identity review. The default single-machine and dual BBC build entry points remain available.

GitHub builds a separate Linux artifact with `--source-rebuild` passed to both commands. Use this mode only for a fresh source build. It checks the linked BBC symbols, memory layout, package and child CRCs, identities, fixed offsets and A3000 digest. Linux produced different BBC bytes from the Mac reference. The default commands require the tested hashes. Use the release download for the hardware-tested binary.

The existing BBC code and splash retain their upstream notices. The A3000 pilot and firmware interface files carry their own notices, including [GPLv3](COPYING). The A3000 child uses the existing Presto splash and synthesises its docking tunes from note data. No ROM, disc image or recorded audio is required for packaging. Keep third-party notices with redistributed components.
