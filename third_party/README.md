# Prebuilt head-unit files

Both files come from iDriveDeck and are used under the MIT License, "Copyright (c) 2026 ID6 Apps contributors". The full
text is in [LICENSE](../LICENSE). They were built with the QNX SDK, which this project does not need or include.

| File | Origin | Used for | SHA-256 |
| --- | --- | --- | --- |
| `libMhdMaps.so` | The MHD+ Suite app | iDrive loads it as Hindsight's page. `tools/make_hindsight.py` changes its names first and explains why. | `1b7f08c3558b573799861cdd0b8f2e832e7747758216b2265439da8ed033b6a5` |
| `gaugedeck-fileops` | The v0.8.1 installer payload | Uploads, checks and moves files on the head unit. Its source is `native/fileops.c`. | `4b9bf6267cc581c55480c1917fd735a0f808a1cd4fea1d17a73f9bdbdffc3f58` |

The build stops if either checksum differs.
