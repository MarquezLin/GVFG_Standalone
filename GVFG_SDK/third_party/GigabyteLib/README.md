# GigabyteLib dependency

This directory contains the supervisor-provided static MSVC library used by the
GVFG backend.

- Upstream version macro: `GVFG_SDK_VER 1.0.5`
- Library: `GvfgSdk.lib`
- SHA-256: `065745F64D2085C8AD153BE2FB0C368342172FEBF3153693828CB52B14D7A439`

`GvfgSdk.lib` is linked into `gvfg.dll`; it is not distributed as a separate
customer runtime dependency. The supplied package did not contain source,
symbols, or a license file. Replace the library and headers together when a new
upstream build is delivered, and update the checksum above.
