# Olsen fork of Satellite1-ESPHome

Fork: https://github.com/momoz/Satellite1-ESPHome (fork of FutureProofHomes/Satellite1-ESPHome).
Goal: keep pulling FPH updates easily, and layer in the best of Nick's work, the Voice PE (voice-pe) firmware, FPH's v2 web UI / runtime wake word loader, and later Tater wake word models. Mike's own hacks stay in small, separate layers.

## Remotes (local clone)

| Remote | URL | Use |
|---|---|---|
| `origin` | https://github.com/momoz/Satellite1-ESPHome | Mike's fork. The only place we push. |
| `upstream` | https://github.com/FutureProofHomes/Satellite1-ESPHome | FPH. Default branch is **`develop`** (not `main`). |
| `nick` | https://github.com/NickM-27/Satellite1-ESPHome | Nick's `wake_word_audio` branch. |
| `voicepe` | https://github.com/esphome/home-assistant-voice-pe | Reference firmware for HA voice features (beta 26.11.0 = wake word audio). Read/port only; never merged. |

```bash
git remote add upstream https://github.com/FutureProofHomes/Satellite1-ESPHome
git remote add nick     https://github.com/NickM-27/Satellite1-ESPHome
git remote add voicepe  https://github.com/esphome/home-assistant-voice-pe
git fetch --all --tags
```

## Branch layout

| Branch on momoz | Mirrors / contains | Rule |
|---|---|---|
| `develop` | Clean mirror of FPH `develop` (8520815, 2026-12-03) | Fast-forward only from `upstream/develop`. Never commit here. |
| `main` | FPH `main` (1637af7, 2026-11-25), which is 106 commits behind FPH `develop` and has 3 of its own | Leave as the fork created it. Not used for work. |
| `staging` | FPH `staging` (5105106 = release v0.2.2-beta.1) | Mirror only. |
| `olsen/integration` | Working branch: FPH `develop` + Nick `wake_word_audio` (37fe790) | Where builds come from. |
| `olsen/<feature>` | One branch per Mike hack or ported feature | Merged into `olsen/integration` by PR inside the fork. |

Note: FPH's default branch is `develop`. The fork's default branch is also `develop`, and it matches FPH `develop` exactly. "Keep main a clean mirror" therefore means keeping **`develop`** clean. `main` on both sides is an older release branch.

## Keeping Mike's changes isolated

- Put new Olsen changes in new files where ESPHome allows it: `config/olsen/<feature>.yaml` packages and new components under `esphome/components/olsen_*`. A wrapper config such as `config/olsen/satellite1.olsen.yaml` includes `satellite1.yaml` and then applies overrides (`!extend`, `!remove`, appended lists).
- Where a change must edit an upstream file (Nick's wake-word-verification edits are inside `config/common/voice_assistant.yaml`, `timer.yaml`, `home_assistant.yaml` and the `satellite1` microphone component), keep it as its own commit so it can be re-applied or dropped cleanly. Mark any hand-ported code with an `OLSEN:` comment.
- Do not edit `config/satellite1.dashboard.yaml` or `config/common/components.external.yaml` to point at FPH; if builds are done through the ESPHome dashboard, point those URLs/refs at `momoz/Satellite1-ESPHome` `olsen/integration`, otherwise the dashboard pulls FPH `staging` components and silently drops the fork's component changes.

## Sync process (repeatable)

1. `git fetch --all --tags`
2. Fast-forward the mirror: `git push origin upstream/develop:develop` (fails if not a fast-forward; investigate instead of forcing).
3. Create `olsen/sync-<date>` from `olsen/integration`, `git merge upstream/develop`, resolve conflicts, build, then open a PR **inside the fork** into `olsen/integration`.
4. Merge strategy: **merge, not rebase**, so Nick's and upstream commits keep their SHAs and authorship.
5. Voice PE: never merge. Run `git log <last-seen>..voicepe/dev -- home-assistant-voice.yaml` and port by hand what applies to Sat1.
6. Cadence: weekly, and whenever FPH publishes a release or Voice PE publishes a beta.

A GitHub Action in the fork can do steps 1–3 on a schedule and open the sync PR with a "conflicts" label when the merge fails. It needs `contents: write` and `pull-requests: write` on the fork only. Not added yet; needs Mike's OK.

## Known conflict hotspots

Files touched by both Nick's `wake_word_audio` and FPH `feature/web_ui_v2`:
- `config/common/voice_assistant.yaml` (conflict in test merge)
- `config/satellite1.base.yaml` (conflict; also conflicts between FPH develop and web_ui_v2 alone)
- `esphome/components/satellite1/microphone/sat1_microphone.cpp` (conflict)
- `config/common/home_assistant.yaml`, `config/common/timer.yaml` (auto-merged cleanly in the test)
- `config/common/hat_sensors.yaml` (conflict between FPH develop and web_ui_v2 alone, not caused by Nick)

## Safety

- The firmware's `update` entity reads FPH's manifest (`FutureProofHomes/Documentation` manifest.json / manifest-beta.json). Installing an update offered there replaces the custom build with FPH firmware. Do not press Install on that update while running a custom build.
- XMOS auto-flash on boot is on (`xmos_auto_flash_on_boot: "true"`). Nick's branch does not change the embedded XMOS version (v1.1.0-beta.2), the same as FPH develop.
- Keep a known-good OTA image (for example FPH v0.2.1 production or v0.2.2-beta.1) before flashing anything custom.
