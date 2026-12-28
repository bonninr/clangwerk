# Building Clangwerk

`cwk` runs on x86-64 Linux. It relies on `fork()`, ELF files, and Linux memory calls. Other systems run it in a Linux environment.

| System | How | State |
|---|---|---|
| Ubuntu 24.04 | native | tested |
| Debian 13 | native | not tested yet |
| Fedora 42 and later | native | not tested yet |
| Arch Linux | native | not tested yet |
| openSUSE Tumbleweed | native | not tested yet |
| Older distributions (Ubuntu 22.04, RHEL 9) | container | not tested yet |
| Windows 10 and 11 | WSL2 | not tested yet |
| macOS on Intel | Linux virtual machine | not tested yet |
| arm64 Linux, macOS on Apple silicon | | in progress |

## What it takes

- 16 GB of memory, 5 GB of disk (12 GB with `--pgo`)
- GCC 13 or newer for the standard library's `<format>`, CMake 3.20, Ninja, Git, Python 3, mold
- Linux 5.4 or newer. From 6.1 on, `cwk` also puts its memory back on huge pages, which makes it faster.

`build.sh` downloads the upstream sources of LLVM 23.1.8 and TPDE at fixed versions, applies `patches/`, and builds everything. It installs `bin/cwk` and `lib/cwk`, which holds the Clang that belongs to it. The Clang of the system stays as it is.

## Ubuntu and Debian

```sh
sudo apt install git cmake ninja-build mold python3 g++
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --prefix ~/.local
```

## Fedora

```sh
sudo dnf install git cmake ninja-build mold python3 gcc-c++
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --prefix ~/.local
```

## Arch Linux

```sh
sudo pacman -S --needed git cmake ninja mold python gcc
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --prefix ~/.local
```

## openSUSE

```sh
sudo zypper install git cmake ninja mold python3 gcc-c++
git clone https://github.com/bonninr/clangwerk && cd clangwerk
./build.sh --prefix ~/.local
```

## Older distributions: container

```sh
docker run -it --name cwk -v "$PWD":/src -w /src ubuntu:24.04
apt update && apt install -y git cmake ninja-build mold python3 g++
```

Then as for Ubuntu. The server of `cwk` lives as long as the container, so keep the container and build in it with `docker exec`.

## Windows: WSL2

In PowerShell:

```powershell
wsl --install -d Ubuntu-24.04
```

Then, in the Ubuntu window, as for Ubuntu. Keep the project inside the Linux file system (`~/project`, not `/mnt/c/...`): reading many small files from a Windows drive is slow. The programs that come out are Linux programs.

## macOS on Intel: virtual machine

```sh
brew install lima
limactl start --name=cwk --cpus=8 --memory=16 template://ubuntu-24.04
limactl shell cwk
```

Then as for Ubuntu, with the project inside the virtual machine.

## The fast build

```sh
./build.sh --pgo --prefix ~/.local
```

This builds Clang three times and takes about four times as long. The last build uses a profile of the first ones at work, so `cwk` runs about 1.4 times faster. All published figures come from such a build.

## If something fails

| Message | Cause |
|---|---|
| `has no <format>` | GCC is older than 13. Install a newer one and set `CC=gcc-14 CXX=g++-14`. |
| `missing: mold` | The distribution has no mold package. Take a release from https://github.com/rui314/mold/releases. |
| The build stops without a message | Usually too little memory. Use `-j 4`. |
