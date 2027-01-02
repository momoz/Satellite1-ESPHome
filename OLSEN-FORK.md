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

## moDev-2026.12.4-7 changes (2026-12-04)

Built from `olsen/web-ui-v2` c0d6343 (merged into `olsen/integration` as cffe441), ESPHome 2026.12.0b1.
- Sendspin: vendored ESPHome `sendspin` (`esphome/components/sendspin`, see its OLSEN_VENDOR.md) with `httpd_ctrl_port = 32773`. web_server and Sendspin both used the default ctrl port 32768, so Sendspin never started and the Music Assistant players were unavailable from -5 on. Re-vendor from the wheel when the ESPHome version changes and keep the one-line port change.
- Room tag from the MAC suffix (`rooms_by_mac` in `config/olsen/training-mode.yaml`).
- Upload TX buffer 1 KB so clip headers fit.
- Diagnostics: `Uptime` and `Reset Reason` entities (`config/olsen/diagnostics.yaml`); `/api/status` on :8088 adds `uptime_s` and `reset_reason`.
- Stop word armed for the whole answer (port of Voice PE #664): while thinking and from the first instant of the reply. The stop word never starts a conversation.
- `Timer Ringing` switch exposed, 15-minute auto-stop moved to a restart-mode script (port of Voice PE #677).
- Training Mode keeps its last state across reboots (was forced off). New `Training Auto-Off` number (config, 0-168 h, default 0 = never): when it is N > 0, Training Mode turns itself off N hours after it was turned on, or after the boot that restored it on. Changing the number takes effect right away; the timer is not saved across reboots, so a reboot restarts the count.
- Update feed (section above).
- Still on ESPHome 2026.12.0b1. 2026.12.0 final was not released when -7 was built (PyPI latest stable 2026.11.2); moving to final is a later build.

## moDev-2026.12.4-8 changes (2026-12-04)

Built from `olsen/followup-listening` (merged into `olsen/integration`), ESPHome 2026.12.0b1. Everything in -7 is kept.
- Follow-up Listening select (On / Off / Smart, default Smart, restored at boot), in Home Assistant and on the web UI's Wake Words page. Off never re-opens the mic after an answer; Smart re-opens it only when no media player in the device's HA area is playing, and closes it after 3 s without speech. Explicit `start_conversation` questions are honored in every mode. `config/olsen/followup-listening.yaml`, OLSEN lines in the vendored `voice_assistant` (its FPH_VENDOR.md), docs/web-ui.md "Follow-up Listening".
- The Remote Echo Guard and the area duck hold read the effective follow-up decision.

## Update feed (since moDev-2026.12.4-7)

Each Sat1's firmware `update` entity reads our own manifest, so HA no longer offers FPH firmware to a custom-flashed Sat1.
- Branch: `olsen/update-feed` on momoz (orphan branch: only `manifest.json`, `manifest-beta.json`, `README.md` and `firmware/*.ota.bin`). momoz/Satellite1-ESPHome is public, so the Sat1s fetch it anonymously.
- URLs: `https://raw.githubusercontent.com/momoz/Satellite1-ESPHome/refs/heads/olsen/update-feed/manifest.json` (Beta firmware switch on: `manifest-beta.json`). Checked at boot and every 6 h (`config/satellite1.yaml`).
- Manifest format (ESPHome `update: platform: http_request`): `name`, `version`, `builds[{chipFamily: "ESP32-S3", ota: {path, md5, sha256, summary, release_url}}]`. `path` is relative to the manifest (`firmware/<bin>`); raw.githubusercontent.com serves it with no redirect. HA shows "up to date" when `version` equals the running `moDev-…` version.
- Publish a new build (after it is flashed, or when you want HA to offer it): on a machine that can push to momoz (Mike's Mac, gh logged in as momoz), with the repo checked out at `olsen/integration`:
  `scripts/olsen-publish-feed.sh moDev-YYYY.MM.D-N /path/to/sat1-olsen-training-moDev-YYYY.MM.D-N.ota.bin "one-line summary"`
  It writes both manifests (same build in each), keeps the newest 3 bins, commits and pushes `olsen/update-feed`. Check: `curl -s <manifest URL>` shows the new version, and the bin's md5 matches.
- Publishing a build makes every Sat1 offer it as an update in HA (Install would OTA it from HA). To roll out by hand instead, flash first and publish after, so HA just shows "up to date".

## moDev-2026.12.5-1 and moDev-2026.12.6-1 (2026-12-05 / 2026-12-06)

- **12.5-1** (88bf401, merged into `olsen/integration` with the 12.6 work): state-driven stop word, a full port of Voice PE #664 `update_stop_word`. It was flashed on all five Sat1s on 2026-12-05. The master bedroom Sat1 (192.168.20.23) looked stuck (probably safe mode) after that flash, but it **recovered on its own on 12.5-1**: by 2026-12-06 morning Home Assistant showed it healthy (0 of 60 entities unavailable, uptime about 20 h). No rescue flash was needed.
- **12.6-1** (6f2785f, ESPHome 2026.12.0b1, flash 51.9%, RAM 42.4%): the stock `hey_jarvis` model is replaced by the Olsen-trained "Hey Jarvis" from Tater (Apple Silicon trainer), under the **same model id**, so HA's wake word select, the web UI login flow and the sensitivity select keep working. `okay_nabu` stays as the fallback. Nothing else changed.
  - Model: run `20261205T153923_711372_0000-full`, recall 97.1%, 0.31 false accepts/h on 9.67 h ambient, cutoff 0.95, window 5 (Tater's target was 0.25/h; no setting met it). 193 takes from one speaker. Files: `config/olsen/wake-words/hey_jarvis_olsen.tflite` (sha256 3db50425...1c3a) and `hey_jarvis_olsen.json`. Originals and run metadata: `satellite1-fork-research/models/hey_jarvis_olsen-2026-12-06/` on the box.
  - How it is wired: `config/common/voice_assistant.yaml` has two substitutions, `hey_jarvis_model` (default FPH's stock URL) and `hey_jarvis_cutoffs` (default `247, 235, 212`). `config/olsen/satellite1-training.yaml` sets them to the local manifest `wake-words/hey_jarvis_olsen.json` and `242, 235, 212` (0.95 / 0.92 / 0.83 for Slightly / Moderately / Very). The model is compiled into the firmware (the build resolves the local manifest), so devices need no model download.
  - To swap the model: replace the two files under `config/olsen/wake-words/` (keep the model file name the manifest names), adjust the first cutoff to the new calibrated `probability_cutoff * 255`, rebuild.
  - Known trade-off: Slightly sensitive is now cutoff 0.95 where stock hey_jarvis used 0.97, so it triggers a little more easily, on a different model with its own false-accept profile (0.31/h in Tater's test). Moderately and Very keep stock's 0.92 and 0.83, but with the new model's scores. Watch for TV false wakes, especially in the living room and master bedroom.
  - Flashed on all five Sat1s 2026-12-06 from the Mac (`esphome upload ~/sat1-flash/sat1-upload.yaml --file <ota.bin> --device <ip>`). Rollback image: `sat1-olsen-training-moDev-2026.12.5-1.ota.bin` in `~/sat1-flash` (or 12.4-8 from the feed).

## moDev-2026.12.6-2 (2026-12-06, built from 6fde4cb, flashed on all five Sat1s 9:41–9:47 AM ET)

Fixes the master bedroom Sat1 cutting off its own replies after 12.6-1 (replies ended after about 2 s; most likely the Hey Jarvis model hearing the speaker's own voice, whose persona is also called Jarvis). Branch `olsen/wake-mute-while-speaking`, one file: `config/common/voice_assistant.yaml`.
- **Wake words are ignored while the device speaks.** Inside `micro_wake_word: on_wake_word_detected` the whole existing handler now sits behind one gate. Nothing is disabled or re-enabled: the models keep running and a detection is simply dropped, so there is no state that can get stuck (the verdict is recomputed from live state on every detection).
- **Speaking** = `tts_playing` (from the first instant of a reply until its audio has drained, set in `on_intent_progress`/`on_tts_start`, cleared after `on_end`) OR the media player is ANNOUNCING (tts.speak, routed announcements, any announcement) OR the reply phase before its audio was heard. Substitution `wake_mute_speaking_expr`, used by the gate and by a 100 ms bookkeeping interval (`wake_mute_last_ms`, `wake_mute_since_ms`).
- **Tail:** 1.5 s after playback ends (`wake_mute_tail_ms`).
- **Always passes:** the `stop` model (so "stop" still interrupts) and any detection while a timer is ringing (a wake word still silences the alarm).
- **Failsafe:** if the playback state never clears, suppression stops after 120 s of unbroken "speaking" (`wake_mute_cap_ms`).
- **Behavior change to know:** saying "Hey Jarvis" to interrupt a reply no longer works (it used to stop the answer); say "stop". Music (PLAYING) does not count as speaking. A wake word within 1.5 s of a reply ending is ignored. Ignored detections are logged at INFO as `wake_mute: Ignored wake word ... while speaking`.
- Everything else is unchanged: Olsen model and cutoffs, radar, wake beep, Follow-up Listening, Training Mode, stop-word state machine.


## moDev-2027.1.1-2 (2027-01-01, built from 3efb129, flashed on all five 11:25 to 11:31 PM ET, feed published)

- **Silent replies, second cause.** Office (8:21 PM) and kitchen (10:35 PM) logged "Failed to allocate ring buffer": a reply asked for 250 kB of PSRAM in one piece and there was none. Separate from the 12.31-1 fault.
- **Root cause was ours:** the wake clip recorder kept its last 6 clips (96 kB each, 576 kB) after the Trainer had them. Sent clips are now freed 30 s after capture (Home Assistant's verdict can relabel one for up to 8 s). Clips that have not been sent still stay, at most 6. The page on port 8088 therefore lists only recent or unsent clips.
- **Also:** `persistent_ring_buffer: true` on the announcement source. micro-decoder claims it at construction, so a reply never has to find the memory.
- **Flight recorder:** `psram_largest` (largest free piece of PSRAM) in every reading, in /api/diag and in `sat1-diag status`.
- **Office test:** an announcement during Music Assistant playback and one after it stopped both played; PSRAM 760 kB free or more, largest piece 688 kB or more.
- 2027.1.1-1 was on Office only for a few minutes and reserved the buffer twice. Do not use it.
- **Real wake, Master Bedroom, 2 min after its install:** reply played in full, clip sent and then freed (`clips_stored` back to 0).
- **Open: Game Room crashed during its first start on this build** and rolled back to 12.31-2 by itself; the second install started cleanly. "Unhandled debug exception", core 1, pc 0x4037B911 = `_xt_lowint1` (interrupt entry), which fits the end-of-stack guard (`CONFIG_FREERTOS_WATCHPOINT_END_OF_STACK`): a task's stack nearly full when an interrupt came in. Task unknown (no coredump partition). Not shown to come from this change; the other four started cleanly. Office, Kitchen and Master Bedroom logged "Bootloader too old for OTA rollback", so they have no automatic way back.
- OTA sha256 `e6b79fb098845ed7e03c3fea5b5f4678960f1df675dc0803573cb203e6e9a55f` (`~/sat1-flash/sat1-olsen-training-moDev-2027.1.1-2-3efb129.ota.bin`, with its .elf). Rollback: 12.31-2.

## moDev-2026.12.31-2 (2026-12-31, built from e4f4ec1, flashed on office 2:39 PM and the other four 3:20 PM ET, feed published)

Everything in 12.31-1, plus:
- **Start-up memory dip fixed.** ESPHome starts Bluetooth on every boot by default. It only serves the first Wi-Fi setup, and ran until 5 s after Wi-Fi connected. Now it starts only without saved Wi-Fi (`config/common/wifi_improv.yaml`). Office, allocation trace of the start-up: lowest total free 49.9 kB before, 96.1 kB after. What is left is the update check (about 13 kB).
- **"Lowest Free Internal Memory" was wrong and is corrected.** `heap_caps_get_minimum_free_size()` adds up each region's own lowest point, reached at different times: it said 7.8 kB when the real total was 49.9 kB. It now samples the real total every 250 ms, so a shorter dip can be missed.
- **Changed Wi-Fi details:** after about 90 s offline the speaker's own setup network opens. Bluetooth setup does not (true since 12.30; the note in 12.30-3 that it opens after 90 s offline was wrong for this build).
- **12.31-1 checked on the living room:** 96 min after its first sound an announcement started at once and played in full. The fault's clock starts at the first sound, not at the restart.
- **Test build:** `config/olsen/satellite1-heaptrace.yaml` records every internal allocation of the start-up; read it with `scripts/heap-trace <ip> <elf>`. Never publish it.
- **Looked at and not done:** `execute_from_psram` (code already runs from PSRAM here, and our sound queue is 20 ms / 8 kB, shorter than the Voice PE's new one); Bluetooth events in PSRAM (Bluetooth is off in normal use); fewer Wi-Fi buffers (Mike: no).
- **Office:** "Power on" restart at 3:04 PM again. Adapter or cable suspected.
- OTA sha256 `2a4b8638ce2297672b739fe77b8fa6c17772c21fabf3f3ca9e3fea85f0bdadc4` (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.31-2-e4f4ec1.ota.bin`, with its .elf). Rollback: 12.31-1.

## moDev-2026.12.31-1 (2026-12-31, built from 04e58ce, flashed on all five Sat1s 1:27 PM (office) and 1:29 PM ET, feed published)

Fixes replies that stayed silent for 15 s to 5 min since 12.30-1. Rework of the playback counting, not a removal: the speaker still ignores its own "stop".
- **Cause (from the code and `tests/host`, not reproduced on a device):** the vendored I2S driver counted the silence it plays while idle as played audio. The loopback speaker compares written with played bytes, and after 2^31 bytes (93 min of idle) the difference turned positive and huge: no room, so no sound for up to the next 93 min.
- **Driver:** one record per DMA buffer with its real frames (`played_frames.h`), as ESPHome's own driver does. Silence is never reported; times are moved back over the padding. After a pause or a stall, times can be up to 20 ms early; no frame is lost.
- **Loopback:** `playback_ledger.h` repairs impossible counts at once, and a full history with nothing played for 1 s no longer blocks. "Missed" lines: one a second at most.
- **Mixer:** esphome#24742, retry after a failed buffer allocation. The `speaker_source` half does not apply to our copy and is not in.
- **Memory:** TCP receive window 512000 to 65534 (suspect for the living room's 1.7 kB free on Dec 30, unproven). Web UI switched off on all five in HA: about 8 kB each. It stays off across restarts; turn "Web UI" on when needed.
- **Flight recorder** (`olsen_diag`, `config/olsen/flight-recorder.yaml`): 256 KB in PSRAM, `/api/diag` and `/api/diag/log` on port 8088 (which must stay on for it). HA sensors "Problems Since Restart" and "Last Problem". No spoken text, addresses, passwords or tokens (`log_filter.h`).
- **Collector:** launchd job `com.mjolsen.sat1-diag` on Mike's Mac runs `scripts/sat1-diag run 60`; logs in `~/Library/Logs/sat1/<room>/`, 21 days. `scripts/sat1-diag status | problems | tail <room>`.
- Checked: host tests (`scripts/test-host.sh`); an announcement on the office: 2,304,000 bytes written, 2,304,000 played, 0 missed. The other four: running, memory and counters only.
- **Open:** a real reply past 93 and 186 min of uptime; real music; the start-up memory dip (8 to 10 kB) is unchanged.
- Not done: Voice PE's `execute_from_psram` with smaller DMA buffers, Bluetooth events in PSRAM.
- OTA sha256 `4a426a97188b54826fd23b73566e1f086c7c9c14b05cdeec15bfe754c40e695f` (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.31-1-04e58ce.ota.bin`). Rollback: 12.28-1 (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.28-1-0dda708.ota.bin`), not 12.30-x, which has the fault.

## moDev-2026.12.30-3 (2026-12-30, built from 63614fa, flashed on all five Sat1s 9:03 AM (office), 9:08 AM (kitchen) and 9:10 AM ET, feed published)

Everything in 12.30-1 (the stop word ignores the speaker's own voice) and 12.30-2 (memory sensors), plus less internal memory in use. Settings are in `config/olsen/memory.yaml`.
- **Bluetooth controller code in flash** (`CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY`): static RAM 144,971 to 129,515 bytes, flash 52.2% to 53.3%.
- **Mixer, resampler and clip upload stacks in PSRAM.** The Voice PE does the same with its mixer.
- **No `ble.enable` on a Wi-Fi drop** (FPH #543). Bluetooth setup still opens without saved Wi-Fi details and after 90 s offline.
- **New HA sensors:** Free Internal Memory, Largest Free Internal Block, Lowest Free Internal Memory and Lowest Free Internal Memory At (seconds since the restart).

Free internal memory on the office Sat1 (kB, read every 5 s):

| | 12.30-2 | 12.30-3 |
|---|---|---|
| Idle after a restart | 84 | 107 |
| During an announcement | 60 | 87 |
| Announcement over other audio | 47 | 74 |
| Largest free block | 24 to 31 | 47 |

- **Open: the start-up dip.** Lowest Free Internal Memory is 8 to 11 kB on all five, reached 2 to 9 s after a restart, with or without the savings. The figure adds up each memory region's own lowest point, so it can read lower than the real total ever was. Cause not found. Nothing crashed in seven restarts.
- Checked on the office: "stop" in an announcement at volume 70 and 90 and over other audio does not stop it; Mike's "stop" ends an announcement and a reply; a spoken wake; clips reach the Trainer. The other four: version, settings and memory in HA only.
- Not checked: real music under an announcement, and a Wi-Fi drop.
- OTA sha256 `ebe98b95f7bb3cd2d9a586418af16cc309d23613675a9dd731e8e7adab801f9c` (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.30-3-63614fa.ota.bin`). Rollback: 12.28-1 (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.28-1-0dda708.ota.bin`).
- If more is needed later, each has a cost: Wi-Fi code out of fast memory (Espressif: more than 10 kB and 17 kB, slower Wi-Fi), 10 instead of 16 Wi-Fi receive buffers (about 9.6 kB), wake word task stack in PSRAM (4 kB, may slow detection).

## moDev-2026.12.30-1 (built 2026-12-30 from 27b5a25, office Sat1 only at 8:45 AM ET, feed not published)

Replaced by 12.30-3 the same morning.
- **The stop word ignores this speaker's own voice.** Backport of esphome#24359, merged to ESPHome dev on 2026-12-30 and in no release yet. A `loopback` speaker between the mixer and the I2S speaker keeps a copy of what was played, and a second stop model listens to it. A "stop" from the microphone is dropped only when the same word was just played (250 ms window). Runs only while the stop word is armed. All settings are in `config/olsen/playback-rejection.yaml`; remove its line from `satellite1-training.yaml` to turn it off.
- **Two changes for the Satellite1** (`esphome/components/loopback/OLSEN_VENDOR.md`): a larger history for 32 bit audio, and announcements stay in the comparison when the music is muted or at 0.
- **Lowest Free Internal Memory** sensor in HA (diagnostic). ESPHome's target with this feature is 20 kB or more.
- Checked on the Mac: 41 C++ tests on the 2026.12.3 tree (the upstream tests plus one for the volume option). Not checked: anything on a speaker.
- To test on one speaker first: lowest free memory after several replies, announcements that say "stop" at normal and high volume, a person saying "stop" during a reply, music with an announcement over it, the log for "Missed ... playback reference blocks".
- Built with `~/esphome-venv-2026.12.3` (flash 52.2%, RAM 42.4%). OTA sha256 `d57e40ff83c3e2d7d16cb7f7c9547f8a3245025a566c8991b07e8a8cafa6ad13` (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.30-1-27b5a25.ota.bin`). Rollback: 12.28-1 (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.28-1-0dda708.ota.bin`).
- **Waiting:** when an ESPHome release carries #24359, drop the backport patch and re-sync `micro_wake_word`.

## moDev-2026.12.28-1 (2026-12-28, built from 0dda708, flashed on all five Sat1s 10:42 PM (office) and 10:43-10:46 PM ET, feed published)

- **ESPHome 2026.12.3** (`~/esphome-venv-2026.12.3`; the 2026.12.2 venv stays for rollback builds). It touches none of our ten vendored components. What reaches the Sat1: Wi-Fi roaming compares against the stronger reading of the current access point, and the time zone from HA is applied before the time.
- **Stop during "thinking"** (port of esphome#24697, not in 2026.12.3): a stop that lands while the microphone is shutting down now also tells Home Assistant to drop the request.
- **Session false wakes have their own event name** (`session_false_wake`), so clips caught in a false-wake session are told apart from real refusals.
- **Training Session sensor and Training Stop Session button** (HA). The button ends this speaker's recording session and leaves Training Mode on. Needs trainer 26.12.28-1 or newer; with an older trainer it says "update the trainer to stop sessions from here" (checked on the office speaker).
- Rollout: office first, then kitchen, living room, game room, master bedroom; version, XMOS v1.2.0, wake word, sensitivity, gains and EQ checked in HA. Not tested yet: stopping a real session, and a spoken wake on the new build.
- Built with `~/esphome-venv-2026.12.3` (flash 52.1%, RAM 42.4%). OTA sha256 `d0faedf287d3887abf47247fa98529cda8e09798e1bcdc1ac58dffb1eefe05bd` (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.28-1-0dda708.ota.bin`). Rollback: 12.26-1 (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.26-1-b3b3490.ota.bin`).
- **Upstream check 2026-12-28:** FPH develop/main/staging 0 behind, XMOS v1.2.0 still the latest. FPH PRs #646 and #662 (ESPHome 2026.12 support) cover what this fork already has. Nick's `wake_word_audio` was rebased (079edc1); its only new commit deletes two temp files. Voice PE dev #678/#682/#684 are for its own flash and XMOS chip.
- **Waiting:** esphome#24742 (mixer and speaker_source retry after running out of memory) merged to ESPHome dev today; take it with the release that carries it. FPH issue #540 (wake word dead after Home Assistant drops mid-request, refused as a second client) is still in our `client_subscription()`; a community patch exists (wizodd-tech d24ffba), not taken.

## moDev-2026.12.26-1 (2026-12-26, built from b3b3490, flashed on all five Sat1s 8:39 PM (office) and 8:41-8:45 PM ET, feed published)

- **Synced with FPH `develop`** 07956f3 (PR #618, ESPHome 2026.11 audio DACs). Already covered by our 2026.12 port, so the merge keeps ours; `olsen/integration` is now 0 behind FPH develop/main/staging. FPH's `feature/web_ui_v2` has had nothing new since 2026-11-17 and is fully in.
- **Wake Mic Gain** (HA number, 1-6, default 6 = unchanged; `config/olsen/mic-gain.yaml`). FPH #661: XMOS v1.1.0+ (including the v1.1.0-beta.2 we ran) applies a fixed 10x mic gain, and the wake word source still adds 6x. Training clips follow the same gain and carry `gain=N` in their notes.
- **Voice Mic Gain** (HA number, 1-8, default 1 = unchanged), from FPH PR #660, for request audio that reaches HA too quiet.
- **Sendspin media source task stacks in PSRAM** (port of Voice PE #692).
- **Vendored-copy audit against ESPHome 2026.12.2:** keep all ten. micro_wake_word, mixer, voice_assistant and sendspin are already slim (only FPH/OLSEN-marked lines differ; 2026.12's wake word audio is byte-identical). i2s_audio, speaker_source, fusb302b, ltr_als_ps and tas2780 are FPH forks the config depends on. ethernet is inert in Wi-Fi builds. Three unused Follow-up Listening helpers dropped.
- Rollout: office first (version, XMOS v1.2.0, Wake sound off kept, training on, Wake/Voice Mic Gain 6/1), then kitchen, living room, game room, master bedroom; all checked in HA. Experiment: living room Wake Mic Gain to 2, the other four stay at 6.
- Built with `~/esphome-venv-2026.12.2` (flash 52.1%, RAM 42.4%). OTA sha256 `cedfc5c4bd33a488cb0950b2d7fa086661ac03505f00176f7f4ba3c8203d7408` (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.26-1-b3b3490.ota.bin`). Rollback: 12.22-1 (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.22-1-4567922.ota.bin`).

## moDev-2026.12.22-1 (2026-12-22, built from 4567922, flashed on all five Sat1s 10:52 PM (office) and 11:21-11:24 PM ET, feed published)

Merges FutureProofHomes v0.3.0 (upstream `main` 0c93a41) into `olsen/integration` and builds on ESPHome 2026.12.2.
- **Taken from v0.3.0:** XMOS v1.2.0 stable (the first boot reflashes the XMOS); FPH's speaker EQ (the `satellite1`
  component's `speaker_eq`, an "EQ profile" select in HA: Black crossover after 9/26, Red before, Off by default);
  the XMOS SPI timing fix; delta filters on temperature (0.5 C), humidity (1 point) and light (1 lux), kept after the
  Olsen calibration factor and lux offset.
- **Not taken:** FPH's new network stack (`common/network.yaml`, `w5500_link_monitor`, the reworked `ethernet`
  component, `network_controller`). It changes how Wi-Fi starts at boot and only matters with FPH's PoE board, so we
  keep our own `common/wifi_improv.yaml` + `common/ethernet.yaml` and our `ethernet` component. FPH's files are in the
  tree but not included. FPH's `partitions.csv` is not used either: per FPH #623 it only changes factory images, OTA
  images are unaffected. Our table (app0/app1 7872K, nvs 448K, coredump 64K) is unchanged.
- **Dropped:** our `satellite1_dsp` (web UI Audio > Equalizer page). It speaks the same XMOS EQ resource (231) as FPH's
  `speaker_eq`, so the two would fight on XMOS v1.2.0; it never had an effect on v1.1.0-beta.2. Without `dsp_id` the
  web UI hides the Equalizer page.
- Wake word unchanged from 12.10-1: Hey Jarvis v9, `WakeWordModel("hey_jarvis", ..., 137984, 247, 3, ...)`,
  `note_detection` hook present.
- Built with `~/esphome-venv-2026.12.2` (separate venv; `~/esphome-venv` stays on 2026.12.0b1 for rollback builds).
  Flash 52.1%, RAM 42.4%. OTA sha256 `88bba01e361be4e7501f24d4776ac73ddab7a1cf3dbe1a74f2eccbafb15b0992`.
- Office first: XMOS reflashed to v1.2.0 in ~30 s, EQ profile Off, Hey Jarvis/Slightly, training on; two test wakes reached the Trainer with scores (#2033, #2034). Then kitchen, living room, game room, master bedroom.
- **Checklist used:** office first; check XMOS reflash completes (XMOS firmware sensor shows v1.2.0), audio, wake word,
  training-mode clips with scores reaching the Trainer, then the rest. **Rollback:** 12.10-1 from `~/sat1-flash`.
  Going back also leaves the XMOS on v1.2.0 unless the older image reflashes it (it embeds v1.1.0-beta.2 and
  auto-flashes on boot when it differs).

## moDev-2026.12.10-1 (2026-12-10, built from e8106d9, flashed on all five Sat1s 11:30-11:34 AM ET, feed published)

Swaps in Tater's Hey Jarvis v9. Branch `olsen/hey-jarvis-v9`, merged into `olsen/integration`. Three files: `config/olsen/wake-words/hey_jarvis_olsen.tflite`, `hey_jarvis_olsen.json` (cutoff 0.97, window 3 from Tater's v9 manifest) and `config/olsen/satellite1-training.yaml` (Slightly cutoff 242 -> 247 = 0.97; verified cutoffs 204/191/166 unchanged). Everything from 12.9-1 is kept, including the wake score headers.
- **Model:** Tater run `20261210T142057_650529_0000-full` (v9, Excellent): recall 96.0%, 0.10 false accepts/h, threshold 0.97, window 3. tflite sha256 `4c9683363a392be9d6121a2571cdeeb9c85cff57a94218fb716edba23f2b7ace`.
- **Why v9 over v7:** on the Trainer's 196 held-out house clips (not in any training set), at the 0.80 cutoff the Sat1s use while HA verifies, v9 woke on 97-99 of 126 Hey Jarvis (77-79%) vs v7 65-70 (52-56%); Donna's clips gained the most. Cost: it fired on 16-17 of 70 rejected clips vs v7 13. v8 was worse than v9 on both; v2 fired on 45 of 70.
- Built with `~/esphome-venv` (ESPHome 2026.12.0b1, flash 52.0%, RAM 42.4%). OTA sha256 `1eef580b7e53d4b6ad9c40419f8ce2fc2bb962eb080217ec6952690b6c4c7d54` (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.10-1-e8106d9.ota.bin`).
- Office first (checked: 12.10-1, Hey Jarvis, Slightly, training on), then kitchen, living room, game room, master bedroom.
- **Rollback to v7:** flash 12.9-1 (`226a7fb9...`, `~/sat1-flash/sat1-olsen-training-moDev-2026.12.9-1-13b2cad.ota.bin`) and publish the feed at 12.9-1 again.

## moDev-2026.12.9-1 (2026-12-09, built from 13b2cad, flashed on all five Sat1s 10:43-10:47 AM ET, feed published)

Fixes the wake scores never reaching the Trainer. Branch `olsen/wake-score-header`, merged into `olsen/integration`. One file: `config/olsen/training-mode.yaml`.
- **Cause:** its `esphome: on_boot:` was a single mapping (`priority: 600 / then:`) while `satellite1.base.yaml` uses a list. In the package merge the mapping was dropped, so the hook that calls `note_detection()` was never compiled (`note_detection` did not appear in the generated main.cpp) and every clip went out with a zero cutoff, which suppresses `X-Max-Probability`, `X-Average-Probability` and `X-Probability-Cutoff`. None of 540 clips from Dec 7-9 carried them. Now written as a list item; the generated main.cpp contains the hook and the base on_boot is unchanged.
- **Rule for this fork:** write every `on_boot` / `on_shutdown` as a list item (`- priority: ...`). A single mapping disappears silently when packages merge.
- Model and everything else unchanged from 12.8-1 (Hey Jarvis v7). Built with `~/esphome-venv` (ESPHome 2026.12.0b1, flash 52.0%, RAM 42.4%). OTA sha256 `226a7fb9d30e5cdd743f69a2990d3d881e935ba8220249fcbdd1117619c1268a` (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.9-1-13b2cad.ota.bin`).
- Office first, then kitchen, living room, game room, master bedroom. All came back on 12.9-1, Hey Jarvis, Slightly sensitive.
- **Rollback:** 12.8-1 (`0846035f...`, v7 without scores) or 12.7-1 (`592bf629...`, v2) from `~/sat1-flash`.

## moDev-2026.12.8-1 (2026-12-08, built from f104109, flashed on all five Sat1s 10:24-10:28 PM ET, feed published)

Swaps in Tater's Hey Jarvis v7 model, the first run trained only on hand-confirmed samples. Branch `olsen/hey-jarvis-v7`, merged into `olsen/integration`. Two files: `config/olsen/wake-words/hey_jarvis_olsen.tflite` and a comment in `config/olsen/satellite1-training.yaml`. Same manifest, cutoff 0.95 and window 5 (Tater's v7 manifest matches), so every cutoff table and the Custom level are unchanged. Everything from 12.7-1 is kept.
- **Model:** Tater run `20261209T024929_860443_0000-full` (v7, Good): recall 90.4%, 0.00 false accepts/h, threshold 0.95, window 5. tflite sha256 `b904e46566e24018e4adeb95633e3b18776ab96e1755096163c7b1ebd9ff1f3c`. Trade-off against v2: fewer false wakes, lower recall (v2 95.7%, 0.10/h).
- Built on the Mac with `~/esphome-venv` (ESPHome 2026.12.0b1, flash 52.0%, RAM 42.4%). OTA sha256 `0846035f2394cf552450232fc9bb77a7e34d6a5d135ad0897af2bd33006d75e0` (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.8-1-f104109.ota.bin`).
- Flashed office first (checked: Hey Jarvis, Slightly), then kitchen, living room, game room, master bedroom. All came back on 12.8-1, Hey Jarvis, Slightly sensitive.
- **Rollback to v2:** flash 12.7-1 (`592bf629...`, `~/sat1-flash/sat1-olsen-training-moDev-2026.12.7-1-b3fecbf.ota.bin`) and publish the feed at 12.7-1 again.

## moDev-2026.12.7-1 (2026-12-07, built from b3fecbf, flashed on all five Sat1s 7:09-7:16 PM ET, feed published)

Branch `olsen/verified-cutoff-telemetry`, merged into `olsen/integration`. Built on the Mac with `~/esphome-venv` (ESPHome 2026.12.0b1, flash 52.0%, RAM 42.4%).
- **Cutoffs while Home Assistant verifies (wake word audio).** The stock table (0.50 / 0.40 / 0.30) was written for Voice PE's stock models; with the Olsen model calibrated at 0.95 it passed almost every near-miss to HA. New substitution `hey_jarvis_verified_cutoffs` (default the stock `128, 102, 77`; the Olsen wrapper sets `204, 191, 166` = 0.80 / 0.75 / 0.65). okay_nabu keeps the stock table.
- **Custom keeps its own cutoff while HA verifies.** Before, Custom fell back to 0.50 whenever HA verified, so the Custom slider did nothing day to day.
- **Clip scores and HA verdict.** `olsen_wake_capture` registers a microWakeWord detection callback (training-mode.yaml `on_boot`) and sends `X-Max-Probability`, `X-Average-Probability`, `X-Probability-Cutoff` (0-255) with wake-driven clips, plus `X-HA-Verdict` accepted/rejected (voice_assistant `on_wake_word_detected` while wake word audio is active, and `on_wake_word_rejected`). Trainer 26.12.07-15 stores the verdict.
- **Uploads wait for the voice turn** (idea from Tater Native Firmware issue #25): a 250 ms interval calls `set_voice_busy(va.is_running() || wake_mute_speaking_expr)`; the upload task holds while busy plus 1.5 s, capped at 60 s.
- OTA sha256 `592bf629b307f1128846568b2e30a398f286e963bc418818e2a346019ffe26b0` (`~/sat1-flash/sat1-olsen-training-moDev-2026.12.7-1-b3fecbf.ota.bin`). Rollback: 12.6-4 (`0dec14d7...`) from `~/sat1-flash`.
- Each came back idle, Hey Jarvis, Slightly sensitive. Office was flashed first and checked before the others.

## moDev-2026.12.6-4 (2026-12-06, built from 14c304f, flashed on all five Sat1s, feed published)

Swaps in Tater's Hey Jarvis v2 model. Branch `olsen/hey-jarvis-v2`, merged into `olsen/integration`. Two files: `config/olsen/wake-words/hey_jarvis_olsen.tflite` and a comment in `config/olsen/satellite1-training.yaml`. Same manifest, cutoff 0.95 and window 5, so the 0.95 / 0.92 / 0.83 cutoffs and the Custom level are unchanged. Everything from 12.6-3 is kept.
- **Model:** Tater run `20261206T161234_942561_0000-full` (v2, Excellent): recall 95.7%, 0.10 false accepts/h, threshold 0.95, window 5. tflite sha256 `768260d777dcb1097e3fcbf088f61ed3a49bf594cb29cc0abc65c13c07ce0116`. v1 (run 20261205T153923, in 12.6-1 to 12.6-3) was recall 97.1%, 0.31 false accepts/h, sha256 `3db504253297c1046791a5a8435377e882a6d0a53d92065200116cff70fe1c3a`. Files: `satellite1-fork-research/models/hey_jarvis_olsen-v2-2026-12-06/`.
- OTA sha256 `0dec14d73e5862776c24ee1cef77db4354ecf23488c0a2e28533b7a6ec1ece25` (`sat1-olsen-training-moDev-2026.12.6-4-14c304f.ota.bin`, feed md5 `00c6e844bd19fe4489c079c29d668f78`). Rollback: 12.6-3 (`b2dac3c2...`) or 12.6-2 (`0e6adcd3...`) from `~/sat1-flash`.
- Flashed 2026-12-06 from the Mac: office 1:46 PM ET, kitchen 1:49, living room 1:50, game room 1:52, master bedroom 1:53. Each came back on 12.6-4, still Hey Jarvis and Slightly. Feed published at 12.6-4 afterwards.

## moDev-2026.12.6-3 (2026-12-06, built from f7e6d5b, office Sat1 only at 10:55 AM ET, feed not published)

Adds a programmable stricter sensitivity tier so each room can be tuned without a rebuild. Branch `olsen/custom-sensitivity`, merged into `olsen/integration`. One file: `config/common/voice_assistant.yaml`. Everything else is unchanged: Olsen Hey Jarvis model and the 0.95 / 0.92 / 0.83 cutoffs, ignore-wake-while-speaking (12.6-2), radar, wake beep, Follow-up Listening, Training Mode, stop-word state machine.
- **New select option:** "Custom" is appended to the existing Wake word sensitivity select (after Very). Slightly / Moderately / Very stay 0.95 / 0.92 / 0.83. `initial_option` is still Slightly sensitive and `restore_value` is true, so a flash does not change the current selection (devices on Slightly stay on Slightly).
- **New number entity:** "Wake Word Custom Cutoff", slider 0.90–0.99 in steps of 0.01, default 0.97, `restore_value` true. 0.97 is Tater's next-stricter operating point on the Olsen model (0.187 false accepts/h, 5.12% missed). Changing the number takes effect at once when Custom is selected (no reboot). The number stays visible when another tier is selected; it only applies on Custom.
- **What Custom does:** the same live cutoff is applied to Hey Jarvis and Okay Nabu. While Home Assistant is verifying a detection, Custom uses Slightly's verified cutoff (0.50), not Very's 0.30, because there is no measured verified table for a user-chosen value.
- OTA sha256 `b2dac3c221ccab0fdf1f71db899e654f06fe8b4979886929803d45501a299bc0` (`sat1-olsen-training-moDev-2026.12.6-3-f7e6d5b.ota.bin`). Rollback: 12.6-2, sha256 `0e6adcd37dd9410d39deb77d9077eb9ad4340b6ddee58a9af307d4bfab3d9bfa`.
- Built with ESPHome 2026.12.0b1 (flash 51.9%, RAM 42.4%). The update feed is not published until after a full flash.
- Flashed on the office Sat1 only (192.168.20.135) at 10:55 AM ET 2026-12-06. It came back on moDev-2026.12.6-3, still Slightly sensitive, still Hey Jarvis. The new Custom option and Wake Word Custom Cutoff (0.97) appeared in HA (`number.office_office_smart_speaker_wake_word_custom_cutoff`). The office was not switched to Custom. The other four Sat1s remain on 12.6-2.

## Safety

- Since moDev-2026.12.4-7 the firmware's `update` entity reads the Olsen feed (see Update feed), not FPH's manifest. Older custom builds still read `FutureProofHomes/Documentation` manifest.json / manifest-beta.json; installing an update offered there replaces the custom build with FPH firmware, so press Skip, never Install, on a Sat1 running an older custom build.
- XMOS auto-flash on boot is on (`xmos_auto_flash_on_boot: "true"`). Nick's branch does not change the embedded XMOS version (v1.1.0-beta.2), the same as FPH develop.
- Keep a known-good OTA image (for example FPH v0.2.1 production or v0.2.2-beta.1) before flashing anything custom.
