# GigabyteLib dependency

This directory contains the supervisor-provided static MSVC library used by the
GVFG backend.

- Upstream version macro: `GVFG_SDK_VER 1.0.4`
- Library: `GvfgSdk.lib`
- SHA-256: `0BE490FB11C4509716B1281F4EE6E5D5793FB6938C432D2A5619088F26F720BF`

`GvfgSdk.lib` is linked into `gvfg.dll`; it is not distributed as a separate
customer runtime dependency. The supplied package did not contain source,
symbols, or a license file. Replace the library and headers together when a new
upstream build is delivered, and update the checksum above.
