# Building Clangwerk

`cwk` needs x86-64 Linux. It uses `fork()`, ELF files and Linux memory calls.
Windows and macOS run it inside a Linux system.

| System | Method | State |
|---|---|---|
| Ubuntu 24.04 | Native | Tested |
| Debian 13 | Native | Untested |
| Fedora 42 | Native | Untested |
| Arch Linux | Native | Untested |
| openSUSE Tumbleweed | Native | Untested |
| Ubuntu 22.04, RHEL 9 | Container | Untested |
| Windows 10 and 11 | WSL2 | Untested |
| macOS on Intel | Virtual machine | Untested |
| arm64 Linux, macOS on Apple silicon | | In development |

## Requirements

| | |
|---|---|
| Memory | 16 GB |
| Disk | 5 GB, 12 GB with `--pgo` |
| Compiler | GCC 13 or newer |
| Tools | CMake 3.20, Ninja, Git, Python 3, mold |
| Kernel | Linux 5.4; from 6.1 on `cwk` restores large pages |

## Build script

`build.sh` downloads LLVM 23.1.8 and TPDE at fixed versions, applies `patches/`,
builds `cwk` and compiles a test program with it.

| Option | Effect |
|---|---|
| `--prefix DIR` | Install folder, `~/.local` by default; receives `bin/cwk` and `lib/cwk` |
| `--pgo` | Builds Clang three times, the last time with a profile and ThinLTO; `cwk` then takes 3.3 s where it took 4.7 s |
| `--work DIR` | Folder for sources and builds, `work` by default |
| `-j N` | Number of threads |

`CC` and `CXX` choose the compiler. The system's own Clang stays as it is.

## Ubuntu and Debian

```sh
sudo apt install git cmake ninja-build mold python3 g++
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo
```

## Fedora

```sh
sudo dnf install git cmake ninja-build mold python3 gcc-c++
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo
```

## Arch Linux

```sh
sudo pacman -S --needed git cmake ninja mold python gcc
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo
```

## openSUSE

```sh
sudo zypper install git cmake ninja mold python3 gcc-c++
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --pgo
```

## Older distributions

A container brings a newer GCC. The `cwk` server lives as long as the container.

```sh
docker run -it --name cwk -v "$PWD":/src -w /src ubuntu:24.04
apt update && apt install -y git cmake ninja-build mold python3 g++
```

The Ubuntu steps follow inside the container.

## Windows

WSL2 runs Ubuntu inside Windows. In PowerShell:

```powershell
wsl --install -d Ubuntu-24.04
```

The Ubuntu steps follow in the new window. Projects belong in the Linux file
system (`~/project`), because access to `/mnt/c` is slow. The programs run on
Linux.

## macOS on Intel

```sh
brew install lima
limactl start --name=cwk --cpus=8 --memory=16 template://ubuntu-24.04
limactl shell cwk
```

The Ubuntu steps follow inside the virtual machine.

## Messages

| Message | Remedy |
|---|---|
| `has no <format>` | Install GCC 13 or newer and set `CC=gcc-14 CXX=g++-14` |
| `missing: mold` | Install mold, or a release from https://github.com/rui314/mold/releases |
| `Killed` during the build | Lower the number of threads, for example `-j 4` |
