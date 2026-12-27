# Aventra Apps

Apps for BMW iDrive 6 (NBT Evo), installed from a Windows or macOS computer.

| App | What it does | Status |
| --- | --- | --- |
| [Hindsight](docs/hindsight.md) | Opens the car's own backup camera without selecting reverse | Early: camera not confirmed on a car yet |

[Download](https://github.com/onestockf36/aventra-apps/releases) and follow the
[installation steps](docs/hindsight.md#install-and-remove).

Aventra Apps is an independent project. It is not affiliated with or endorsed by BMW, iDriveDeck or any other iDrive app
project. It includes open-source code from iDriveDeck, used under the [MIT License](LICENSE).

## Build

The worker is Hindsight's program on the head unit. It builds without the QNX SDK, using GCC for ARM Linux as a plain
ARM compiler. On Debian or Ubuntu, install Go 1.27 or later and these packages:

```sh
sudo apt install gcc make zip unzip gcc-arm-linux-gnueabi qemu-user python3-pil python3-pyelftools
```

```sh
make test                                # host tests for the worker, app package and installer
make test-arm                            # builds the worker and runs it with qemu-arm
make package FONT=/path/to/font.otf      # rebuilds packages/hindsight.zip
make installer                           # writes the download to dist/
```

The released pictures use Sora SemiBold, from the Debian package `fonts-sora`. The ARM test uses stand-ins for the QNX
libraries. It checks the program and its memory layout, not that QNX or the car accepts it.

| Folder | Contents |
| --- | --- |
| `docs/` | A guide for each app |
| `native/` | The worker, the head-unit file helper and their tests |
| `tools/` | The app's page and pictures, and the package builder |
| `packages/` | The built app, before the installer fits it to the screen |
| `installer/` | The Windows and macOS installer |
| `third_party/` | Two prebuilt head-unit files, with their [origin and checksums](third_party/README.md) |
