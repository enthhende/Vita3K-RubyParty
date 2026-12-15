<p align="center"><img src="docs/rubyparty-emblem.png" width="320" alt="RubyParty fork emblem"></p>

# Vita3K RubyParty

An **unofficial** fork of [Vita3K](https://github.com/Vita3K/Vita3K) that fixes the problems we hit while playing
Koei Tecmo's **RubyParty** (Neoromance) PS Vita titles. It is not affiliated with the Vita3K team or Koei Tecmo.

> Please report problems with these builds **here**, not on the Vita3K issue tracker.

## What it fixes
| Problem on Vita3K | Fix in this fork |
|---|---|
| With NGS on, the game hangs on its first loading screen (NGS off: no music or voices) | Each NGS rack gets its own backing storage instead of overlapping a guest object |
| Character voices (AAC/SBR) stutter, sound slowed down or cut off | AAC/SBR output is bounded to the caller's buffer and its PCM size reported correctly |
| Save thumbnails are black on macOS and Android | Synced Vulkan surfaces are read back to guest memory even without host memory mapping |
| Background music stops after a while (at the track's loop point) | ATRAC9 bit rate reported in kbps like the real Vita (a general Vita3K bug, reported upstream) |

The NGS and AAC/SBR fixes are on by default. On Android they can be switched off in **Settings › Audio › RubyParty audio fixes**; on macOS, start the app with `VITA3K_PRIVATE_NGS_RACKS=0` or `VITA3K_AAC_SBR_OUTPUT=0`. Keep Vita3K's own *NGS support* setting on.
The tested titles below are shown as *Playable* in the game list of this fork; that label is ours, not Vita3K's compatibility database.

## Tested titles
PCSG00542 Harukanaru Toki no Naka de 6 · PCSG00975 Harukanaru Toki no Naka de 6 Gentou Rondo ·
PCSG00992 Harukanaru Toki no Naka de 3 Ultimate · PCSG01157 Harukanaru Toki no Naka de Ultimate ·
PCSG00774 Kin'iro no Corda 4 · PCSG01124 Kin'iro no Corda 2 ff · PCSG01211 Kin'iro no Corda 3 Full Voice Special ·
PCSG01212 Kin'iro no Corda 3 AnotherSky · PCSG01245 Kin'iro no Corda Octave ·
PCSG00696 Angelique Retour · PCSG00921 Geten no Hana Yume Akari Aizouban

Tested on macOS (Apple silicon) and Android (AYN Thor). Known issue: light crackling in Angelique Retour music on Android.

## Download
See [Releases](../../releases). Each release names the source commit it was built from.
- **Android**: install the APK. It installs next to the official Vita3K (app id `org.vita3k.emulator.rpv`).
- **macOS**: unzip and move to Applications. The app is not notarized: right-click › Open on first launch.

Game files, firmware and keys are not included. Dump them from your own console.

## Credits and license
All emulator work is by the [Vita3K developers](https://github.com/Vita3K/Vita3K/graphs/contributors); this fork only adds the changes listed above.
Licensed under the GNU GPL v2, like Vita3K (see `COPYING.txt`). Vita3K's own README, with build instructions, is kept as [README.Vita3K.md](README.Vita3K.md). Background analysis: [Vita3K#4210](https://github.com/Vita3K/Vita3K/issues/4210).
