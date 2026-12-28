# Building Clangwerk

`cwk` runs on x86-64 Linux. Windows and macOS need a Linux environment.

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
| Kernel | Linux 5.4, or 6.1 for best speed |

## Build script

`build.sh` downloads LLVM 23.1.8 and TPDE, applies the patches, builds `cwk` and tests it.

| Option | Effect |
|---|---|
| `--prefix DIR` | Install folder, default `~/.local` |
| `--pgo` | Three Clang builds for a profile-guided `cwk`, about 1.4 times faster |
| `--work DIR` | Build folder, default `work` |
| `-j N` | Threads |

`CC` and `CXX` select the compiler. The system Clang stays unchanged.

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

A container provides a newer GCC. The `cwk` server runs as long as the container.

```sh
docker run -it --name cwk -v "$PWD":/src -w /src ubuntu:24.04
apt update && apt install -y git cmake ninja-build mold python3 g++
```

Continue with the Ubuntu steps inside the container.

## Windows

Install Ubuntu from PowerShell.

```powershell
wsl --install -d Ubuntu-24.04
```

Continue with the Ubuntu steps in the new window. Keep projects in the Linux file system, since access to `/mnt/c` is slow. The output is a Linux program.

## macOS on Intel

```sh
brew install lima
limactl start --name=cwk --cpus=8 --memory=16 template://ubuntu-24.04
limactl shell cwk
```

Continue with the Ubuntu steps inside the virtual machine.

## Messages

| Message | Remedy |
|---|---|
| `has no <format>` | Install GCC 13 or newer, then set `CC` and `CXX` |
| `missing: mold` | Install a [mold release](https://github.com/rui314/mold/releases) |
| `Killed` | Use fewer threads, such as `-j 4` |
