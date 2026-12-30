# Vendored loopback speaker

Copy of ESPHome's `loopback` component from esphome#24359 (commit c38ee0d309, merged 2026-12-30), which is not in a
release yet. Differences, all marked `OLSEN`:

- `RING_SIZE` is 262144 instead of 131072, because the Satellite1 plays 32 bit stereo.
- `follow_output_volume` option (default true, as upstream). The Satellite1 sets it to false: the speaker's volume and
  mute are the music's, while announcements have their own level.

When a release has the component, check whether it offers both; if it does, delete this directory.
