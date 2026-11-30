---
name: verify-gvfg-frame-hold
description: "Model-check the GVFG capture frame-hold protocol (gvfg_read_channel_frame / gvfg_release_channel_frame against stop, start and signal-change recovery) with TLA+/TLC, and reproduce the stop->start race on real hardware. Use it before and after any change to gvfg_capture.cpp's channel read/release/stop/start, or to GigabyteCaptureSession's wait_frame, release_frame, start_stream, stop_stream, handle_signal_event or restart_stream_after_signal_change."
---

# verify-gvfg-frame-hold (Claude Code entry)

The skill lives in `.agents/skills/verify-gvfg-frame-hold/` at the GVFG_Standalone repository root, so Claude Code
and Codex share one copy. Read `.agents/skills/verify-gvfg-frame-hold/SKILL.md` and follow it. Its scripts are in
that folder. Do not copy them here.
