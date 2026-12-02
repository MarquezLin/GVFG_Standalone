---
name: verify-gvfg-capture-api
description: "Check the GVFG public capture API contract on a real card: version and clock, struct_size handling on every call, the input video mode against the vendor report, per-frame fields and timestamps, the measured frame rate against the reported rate, GPU convert, release, stop and restart, and, with an operator at the input, events and the event wait handle. Use it after any change to gvfg_capture.h, the extern \"C\" wrappers in gvfg_capture.cpp, or the video mode, event or clock code in GigabyteCaptureSession."
---

# verify-gvfg-capture-api (Claude Code entry)

The skill lives in `.agents/skills/verify-gvfg-capture-api/` at the GVFG_Standalone repository root, so Claude Code
and Codex share one copy. Read `.agents/skills/verify-gvfg-capture-api/SKILL.md` and follow it. Its scripts are in
that folder. Do not copy them here.
