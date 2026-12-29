# Vendored voice_assistant — FutureProofHomes

This directory is a **byte-identical copy of upstream ESPHome's `voice_assistant` component**,
pinned to the exact version in `requirements.txt` (currently **2026.12.3**), **except for one
addition**, marked with `// FPH:`.

## The one diff

- `voice_assistant.h`: a public getter, `get_continue_conversation()`, over the existing
  protected `continue_conversation_` member (plus its `// FPH:` comment block).

That flag is Home Assistant's authoritative "a listen window follows this answer" verdict: the
component sets it from the `continue_conversation` argument of `VOICE_ASSISTANT_INTENT_END`
(`voice_assistant.cpp`, `on_event`) and from `msg.start_conversation` on an announce
(`on_announce`), both strictly before `on_end` fires, and consumes it only afterwards (the
`STREAMING_RESPONSE` exit) — so it is valid when an `on_end` automation reads it. The remote sync
guard in `config/common/tts_routing.yaml` gates its silence padding on it, so a routed one-shot
answer no longer pays 0.5–2 s of closed mic and held ducking for a listen window that was never
going to open. Nothing else is changed, deliberately: the vendor exists for this one getter
(matching the `micro_wake_word` vendor's keep-maintenance-minimal rule).

A trailing-"?" text heuristic was considered and rejected in planning: LLM agents continue
conversations without a trailing question mark, a question mark does not guarantee continuation,
and the component truncates TTS text over 500 characters before any trigger sees it — the
false-negative direction resurrects the exact self-transcription bug the guard exists to close.
The flag matches Home Assistant's actual decision by construction.

## Re-syncing on an ESPHome bump

1. Bump `requirements.txt`, rebuild `.venv` (`scripts/setup_build_env.sh`).
2. Re-copy the component:
   `cp -R .venv/lib/python*/site-packages/esphome/components/voice_assistant/ esphome/components/voice_assistant/`
   (then delete `__pycache__`; keep this file).
3. Re-apply the `// FPH:` block in `voice_assistant.h` — `git diff` against the pre-copy state
   shows exactly what to restore; it is the only diff there should be.
4. Re-verify the flag's lifetime in the new upstream: set at `INTENT_END` and `on_announce`,
   reset only in `request_stop()` and per-turn reassignment, consumed after `on_end` — the
   contract `tts_routing.yaml`'s guard depends on.

## Exit plan

PR the getter upstream to esphome/esphome. Once released, delete this directory and the
`voice_assistant` entries in both `external_components` lists (`config/satellite1.yaml` and
`config/common/components.external.yaml`), and the guard keeps working against upstream unchanged.

## OLSEN re-sync (2026-12-04)

momoz/Satellite1-ESPHome `olsen/web-ui-v2` builds with ESPHome 2026.12.0b1 (ESP-IDF 6.1.1), not the 2026.10.2 this was
vendored from. Re-synced by copying `esphome/components/voice_assistant/` from the 2026.12.0b1 package and re-applying
exactly the FPH-marked lines above (diff taken against the 2026.10.2 wheel). Nothing else differs from 2026.12.0b1.

## OLSEN Follow-up Listening (moDev-2026.12.4-8)

A second, Olsen-only addition, every line marked `// OLSEN:` / `OLSEN:` in `voice_assistant.h` and
`voice_assistant.cpp`: a per-device filter on Home Assistant's continue-conversation verdict
(`config/olsen/followup-listening.yaml`, docs/web-ui.md "Follow-up Listening").

- `set_followup_mode()` (0 On, 1 Off, 2 Smart; default Smart), `set_followup_media_busy()`,
  `set_followup_quiet_timeout()` (default 3000 ms), `get_ha_continue_conversation()`,
  `followup_quiet_expired()`.
- `INTENT_END`: `continue_conversation_ = followup_allows_(arg)`, so the FPH getter above now
  returns the effective decision. `on_announce` (`start_conversation`) is unchanged in effect: it
  is honored in every mode and clears the quiet-window state.
- Smart arms a quiet window when the follow-up's microphone reaches `STREAMING_MICROPHONE`
  (`set_state_`); `STT_VAD_START` cancels it; if it fires, `request_stop()` closes the turn and the
  run's trailing error event is swallowed (`followup_quiet_expired_`, cleared by the next
  `request_start` or announce). Timeout id 6.

Re-sync note: after re-copying the component on an ESPHome bump, re-apply both the FPH block and
these OLSEN lines (`git diff` against the pre-copy state shows them), and re-check that
`INTENT_END` still sets the flag before `on_end` and that `STT_VAD_START` is still forwarded.

2026-12-26: re-checked against the ESPHome 2026.12.2 wheel (the version this fork builds with). The non-marked code
is byte-identical to the built-in, including 2026.12's wake word audio; only the marked lines above differ.

2026-12-28: ESPHome 2026.12.3 does not change this component (wheel diff against 2026.12.2 is empty).
Also ported ahead of its release: esphome#24697 (tell Home Assistant when a stop lands while the microphone is
shutting down), marked `OLSEN` in `request_stop()`. Drop the marker once the pinned ESPHome contains it.
