export DEBIAN_FRONTEND=noninteractive; cd /root; mkdir -p src bin log
while fuser /var/lib/dpkg/lock-frontend >/dev/null 2>&1; do sleep 1; done
apt-get install -y -qq ca-certificates gnupg git curl xz-utils >/dev/null 2>&1
curl -s https://apt.llvm.org/llvm-snapshot.gpg.key | gpg --dearmor > /etc/apt/trusted.gpg.d/llvm.gpg
echo 'deb http://apt.llvm.org/noble/ llvm-toolchain-noble-23 main' > /etc/apt/sources.list.d/llvm.list
apt-get update -qq 2>&1 | tail -2
( apt-get install -y -qq clang-23 lld-23 llvm-23-dev llvm-23-tools libclang-23-dev libpolly-23-dev g++-14 gcc-14 mold ninja-build cmake ccache hyperfine time python3 libgflags-dev zlib1g-dev libzstd-dev binutils procps > log/apt 2>&1; echo apt $? ) &
( cd src; git clone -q --depth 1 --recursive https://github.com/tpde2/tpde && git -C tpde log -1 --format='tpde %h' ) &
( cd src; git clone -q --depth 1 -b v10.10.1 https://github.com/facebook/rocksdb 2>/dev/null || git clone -q --depth 1 https://github.com/facebook/rocksdb; git -C rocksdb describe --tags --always; find rocksdb -name '*.cc' | wc -l ) &
( cd src; for r in fmtlib/fmt nlohmann/json leethomason/tinyxml2 google/re2 abseil/abseil-cpp jbeder/yaml-cpp; do git clone -q --depth 1 https://github.com/$r & done; wait; ls ) &
( cd bin; b=https://github.com/rysana-os/ftlc/releases/download/0.4.28; curl -sL -o ftlc $b/ftlc-x64-linux; curl -sL $b/checksums.txt | grep ' ftlc-x64-linux$'; sha256sum ftlc; chmod +x ftlc ) &
wait; ls -la bin; clang++-23 --version | head -1; g++-14 --version | head -1; mold --version; bin/ftlc --version
