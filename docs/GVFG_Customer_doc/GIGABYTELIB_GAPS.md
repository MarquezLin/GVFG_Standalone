# GigabyteLib 1.0.5 integration gaps

Capture, audio, events, signal information, SDI/HDMI input information, HDMI
audio information, chip information, the user LED, copy mode, and zero-copy mode
use the supervisor-provided `GvfgSdk.lib` API directly.

## Action required from the GigabyteLib owner

The following existing GVFG capabilities are still not exposed by the declared
`GvfgSdk.lib 1.0.5` API (first reported against 1.0.2):

| GVFG capability | Current temporary implementation | Requested GigabyteLib API |
|---|---|---|
| Read a diagnostic register | Driver read-register request in `gigabyte_driver_extensions.cpp` | Add a supported diagnostic register-read API |
| Write a diagnostic register | Driver write-register request in `gigabyte_driver_extensions.cpp` | Add a supported diagnostic register-write API |

These are marked `GIGABYTELIB GAP` in source. They intentionally do not use
the removed `giga_ioctl.dll`; the minimal fallback is compiled into `gvfg.dll`.
Since 1.0.2, GigabyteLib supplies `GvfgSetVideoColorDepth()` for YUY2/Y210 selection,
so format switching no longer uses the extension. Once official register functions
exist, replace the remaining two extension calls and delete
`gigabyte_driver_extensions.*`.

The binary also contains a C++-mangled `GvfgGetAVStats` symbol, but the supplied
header declares neither that function nor `GIGA_AV_STATS_INFO`. It cannot be used
safely until its public declaration and structure ABI are supplied.
