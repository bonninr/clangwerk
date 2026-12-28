# Building Clangwerk

Clangwerk runs on Linux and on macOS with Apple silicon, and on Linux it can build programs for Windows. On Windows, use WSL2. On a Mac with an Intel processor, use a virtual machine. We test on Ubuntu 24.04, a Raspberry Pi 5, Windows 10 and macOS.

| System | Method | State |
|---|---|---|
| Ubuntu 24.04 | Native | Tested |
| Debian 13 | Native | Untested |
| Fedora 42 | Native | Untested |
| Arch Linux | Native | Untested |
| openSUSE Tumbleweed | Native | Untested |
| Ubuntu 22.04, RHEL 9 | Container | Untested |
| Windows 10 | WSL2 | Tested |
| Windows 11 | WSL2 | Untested |
| macOS 26 on Apple silicon | Native, with `macos.sh` | Experimental |
| macOS 15 on Apple silicon | Native, with `macos.sh` | Experimental |
| macOS on Intel | Virtual machine | Untested |
| arm64 Linux | Built on x86-64 Linux | Experimental |
| Programs for Windows | Built on Linux or WSL2 | Experimental |

## Requirements

Most of the memory and disk space goes into building Clang itself. The installed `cwk` needs less.

| | |
|---|---|
| Memory | 16 GB |
| Disk | 5 GB (12 GB with `--pgo`) |
| Compiler | GCC 13 or newer |
| Tools | CMake 3.20, Ninja, Git, Python 3, mold |
| Kernel | Linux 5.4 (6.1 recommended) |

## Build script

`build.sh` downloads LLVM 23.1.8 and TPDE, applies the patches, builds `cwk` and tests it.

| Option | Effect |
|---|---|
| `--prefix DIR` | Install folder (`~/.local`) |
| `--pgo` | 1.4 times faster profile-guided build |
| `--work DIR` | Build folder (`work`) |
| `-j N` | Threads |

`CC` and `CXX` select the compiler. The system Clang stays unchanged.

## Ubuntu and Debian

Both have all the tools in their package archives.

```sh
sudo apt install git cmake ninja-build mold python3 g++
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo
```

## Fedora

The package names differ slightly from Ubuntu.

```sh
sudo dnf install git cmake ninja-build mold python3 gcc-c++
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo
```

## Arch Linux

The `gcc` package includes the C++ compiler.

```sh
sudo pacman -S --needed git cmake ninja mold python gcc
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo
```

## openSUSE

These packages are for Tumbleweed.

```sh
sudo zypper install git cmake ninja mold python3 gcc-c++
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo
```

## Older distributions

Their GCC is too old, so build and run `cwk` in an Ubuntu 24.04 container. The server stops with the container.

```sh
docker run -it --name cwk -v "$PWD":/src -w /src ubuntu:24.04
apt update && apt install -y git cmake ninja-build mold python3 g++
```

Continue with the Ubuntu steps inside the container.

## Windows

Clangwerk runs in WSL2, the Linux subsystem of Windows. Install Ubuntu from PowerShell:

```powershell
wsl --install -d Ubuntu-24.04
```

Continue with the Ubuntu steps in the new window. Keep projects in the Linux file system, since access to `/mnt/c` is slow.

By default the output is a Linux program. For a Windows program, install the MinGW libraries and the LLVM linker:

```sh
sudo apt install g++-mingw-w64-x86-64-posix lld
```

Then add the target to the compiler flags. Windows runs the `.exe` file directly from the WSL2 window.

```sh
cwk -o app.exe -- --target=x86_64-w64-mingw32 -static -std=c++20 src/*.cpp && ./app.exe
```

## arm64 Linux

`cross.sh` builds an arm64 version on an x86-64 Linux machine, which is much faster than building on a small board. It uses the files of an earlier `build.sh` run without `--pgo`.

```sh
sudo apt install g++-14-aarch64-linux-gnu qemu-user-static
./build.sh && ./cross.sh
```

Copy the content of `work-arm64/out` to `/usr/local` on the arm64 machine and install `mold` and `g++` there. The processor needs Armv8.1, which a Raspberry Pi 5 has and a Raspberry Pi 4 does not.

## macOS on Apple silicon

`macos.sh` builds a native version with the Clang of the Xcode command line tools. It takes the options `--prefix`, `--work` and `-j` of `build.sh`.

```sh
xcode-select --install
brew install cmake ninja
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./macos.sh
```

| | On macOS |
|---|---|
| Machine code | LLVM |
| Linker | The one of Xcode |
| Smallest unit after an edit | A file |
| Optimization levels | `-O0`. Builds with `-O2` do not finish yet |
| Output | Programs. Shared libraries are not supported yet |
| Frameworks | `-framework NAME` among the flags, tested on macOS 15 |

## macOS on Intel

Lima runs Ubuntu in a virtual machine.

```sh
brew install lima
limactl start --name=cwk --cpus=8 --memory=16 template://ubuntu-24.04
limactl shell cwk
```

Continue with the Ubuntu steps inside the virtual machine.

## Messages

The build script stops with one of these messages when something is missing:

| Message | Remedy |
|---|---|
| `has no <format>` | Set `CC` and `CXX` to GCC 13 or newer |
| `missing: mold` | Install a [mold release](https://github.com/rui314/mold/releases) |
| `Killed` | Fewer threads (`-j 4`) |
