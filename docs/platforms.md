# Building Clangwerk

Clangwerk runs on x86-64 Linux. On Windows and macOS, use WSL2 or a virtual machine. So far we have only tested Ubuntu 24.04.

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

Their GCC is too old, so build and run `cwk` in an Ubuntu 24.04 container. The server runs as long as the container does.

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

Continue with the Ubuntu steps in the new window. Keep projects in the Linux file system, since access to `/mnt/c` is slow. The output is a Linux program.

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
