---
name: verify-gvfg-capture-api
description: "Check the GVFG public capture API contract on a real card: version and clock, struct_size handling on every call, the input video mode against the vendor report, per-frame fields and timestamps, the measured frame rate against the reported rate, GPU convert, release, stop and restart, and, with an operator at the input, events and the event wait handle. Use it after any change to gvfg_capture.h, the extern \"C\" wrappers in gvfg_capture.cpp, or the video mode, event or clock code in GigabyteCaptureSession."
---

# Verify the GVFG capture API on hardware

The test is one C++ program, `scripts/capture_api_hw_test.cpp`. It calls only the public API, plus
`gvfg_debug_read_channel_frame_profiled`, which the srcroot Viewer uses. It takes expected values from outside the
SDK: the vendor's HDMI name strings, the SDI fps text, the SDI column in `docs/GVFG_CUSTOMER_API.md`,
`QueryPerformanceCounter`, and the frames themselves. A wrong SDK mapping therefore fails the test.

## What each phase checks

| Phase | Checks |
| --- | --- |
| A | `gvfg_get_api_version` and `gvfg_get_version` match the header. `gvfg_get_clock_ns` matches the QPC formula and `std::chrono::steady_clock`. A value that is not a live handle returns `GVFG_EINVAL`: the address of the handle variable, a destroyed handle, and a second destroy. `gvfg_destroy(NULL)` returns `GVFG_OK`. These checks need no card. Enumeration rejects a small `struct_size` and steps through entries by the caller's `struct_size`. |
| B | Every query gets three calls. A `struct_size` one byte short returns `GVFG_EINVAL` and writes nothing. A larger `struct_size` gets `sizeof(T)` bytes written, `struct_size` set to `sizeof(T)`, and the extra bytes untouched. An exact `struct_size` returns the same status as the larger one. The video mode before start matches the signal status and the HDMI or SDI report. |
| C | Start, then three 15 s windows of reads. Every frame has the right `struct_size`, size, rate and scan, a timestamp on the SDK clock, and a `frame_id` one above the last. The running mode equals the mode before start. A small read returns `GVFG_EINVAL` and takes no frame. A small release returns `GVFG_EINVAL`, and the real release then succeeds. Audio frames, when they arrive, have the right size, format, timestamps and ids. GPU convert rejects a small source or output and converts a held frame. The measured rate is within 0.2% of the reported rate. `delivered_frames` equals the frames read. No event arrives. Stop, then start again, and 60 frames arrive with ids from 1. |
| D | An operator unplugs and replugs the input. Each event has the right sizes, a timestamp on the SDK clock, and a `last_frame_id` no higher than the last frame read. UNPLUG carries a disconnected mode. PLUGIN carries a complete mode that `gvfg_get_channel_video_mode` and later frames match. The wait handle is signaled while events are queued and reset once they are drained. A small poll returns `GVFG_EINVAL` and leaves the event queued. Frames resume after the replug. |

The 0.2% rate margin admits HDMI's integer rate for a 1000/1001 source, such as 59.94 Hz reported as `60/1`.
It fails a field rate reported for frames, which is off by 2x.

## Run it

Close every program that holds the card: `qt6_viewer`, `GVFG_CardTest` and `gvfg_qt_preview`. The script exits 2
when one of them is running. Do not touch the input during phases A to C, because an event there fails phase C.

From the repository root, run phases A to C. They take about 1 minute:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .agents\skills\verify-gvfg-capture-api\scripts\capture-api-hw-test.ps1
```

Run phase D on its own. When the program prints `READY`, unplug the input, wait about 5 s, and plug it back in:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .agents\skills\verify-gvfg-capture-api\scripts\capture-api-hw-test.ps1 -EventSeconds 300
```

Phase D stops early after it sees an unplug, a plug-in and a format change. Otherwise it runs for the full time.
To test a format change, switch the source to another resolution or refresh rate during the window.

Add `-GvfgBuildDir <dir>` to test another build. The default is `GVFG_SDK\build_release`. The script compiles with
MSVC x64 into `%TEMP%\gvfg-capture-api-test-<build dir name>` and puts the build's `bin` first on `PATH`.

Codex runs it the same way, outside its sandbox, because it needs the card and the MSVC toolchain.

## Read the result

| Exit | Meaning |
| --- | --- |
| 0 | Every check passed. |
| 1 | A check failed. Each `FAIL` line names the source line, the condition and the values. |
| 2 | Not verifiable here: no card, no signal on channel 0, another program holds the card, or no unplug and replug in phase D. |
| 3 | The SDK build is missing files, or the program did not compile. |

Report exit 2 as not verified, never as a pass. Some checks run only when their input exists. Audio checks run only
when audio frames arrive. The `audio:` line shows whether HDMI audio was present. HDMI checks run only on an HDMI
input, and SDI checks run only on an SDI input. Name the checks that did not run.

## Results on the dev PC

On 2026-12-02 the card was a GIGABYTE HDMI VFG100 WDF with driver 13.43.13.884 and GigabyteLib 1.0.5. The input
was HDMI 1920x1080 at 60 Hz, YUV 4:4:4, BT.709 limited range, 10-bit, with no audio.

- Phases A to C passed about 29,000 checks, with 0 failures. The stable windows measured 59.999 to 60.000 Hz. The
  first window measured 59.98 to 60.02 Hz because frames arrive in a burst at start.
- Phase D passed 164,620 checks. Source changes arrived as UNPLUG followed by PLUGIN, never as FORMAT_CHANGED.
- A later run of phases A to C, with 12-bit input and HDMI audio at 48 kHz, 16-bit and 2 channels, passed
  51,382 checks with 0 failures. The audio checks ran on 4,513 blocks.
- No SDI input has run the SDI checks yet.

## Keep it in step

- Add a new public structure or query to phase B with `sized_query`.
- Add a new `gvfg_frame_t` or `gvfg_event_t` field to the checks in `read_checked` or phase D.
- Update the SDI and HDMI expectations in phase B when the field-source table in `docs/GVFG_CUSTOMER_API.md` changes.

The read, release, stop and start race is out of scope here. The `verify-gvfg-frame-hold` skill in
`.agents/skills/verify-gvfg-frame-hold/` covers it.
