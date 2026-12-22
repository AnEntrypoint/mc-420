FROM ubuntu:24.04@sha256:541f4bc68ba6724c7bbf055e3f8e9fd1be134f690a5521a22e7904249ed82f09
ARG NODE_VERSION=24.24.0
ARG NODE_SHA256_X64=e18f625c59096773a08eabc889e41a9b44a265478ca3ad36441b66f8216dde17
ARG NODE_SHA256_ARM64=1d72b6c0f94bed300f455af7a57c373b1b899cf6768c51176b336a200db5de31
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
 && apt-get install -y --no-install-recommends \
      faust faust-common g++ make cmake ninja-build ccache pkg-config git ca-certificates curl xz-utils \
      clang-20 libclang-rt-20-dev llvm-20 lld-20 \
      valgrind python3 python3-numpy python3-scipy \
      libasound2-dev liblilv-dev lilv-utils lv2-dev zlib1g-dev libudev-dev libboost-dev libsndfile1-dev \
      mtools dosfstools squashfs-tools fdisk e2fsprogs util-linux u-boot-tools gzip file zip unzip bc jq sudo busybox strace bsdextrautils libgl1 libglib2.0-0t64 \
 && rm -rf /var/lib/apt/lists/*
RUN case "$(dpkg --print-architecture)" in \
      amd64) NODE_ARCH=x64; NODE_SHA256=$NODE_SHA256_X64;; \
      arm64) NODE_ARCH=arm64; NODE_SHA256=$NODE_SHA256_ARM64;; \
    esac \
 && curl -fsSL "https://nodejs.org/dist/v$NODE_VERSION/node-v$NODE_VERSION-linux-$NODE_ARCH.tar.xz" -o /tmp/node.tar.xz \
 && echo "$NODE_SHA256  /tmp/node.tar.xz" | sha256sum -c - \
 && tar -xJf /tmp/node.tar.xz -C /usr/local --strip-components=1 --exclude=CHANGELOG.md --exclude=README.md --exclude=LICENSE \
 && rm /tmp/node.tar.xz \
 && ln -s /usr/bin/clang-20 /usr/local/bin/clang \
 && ln -s /usr/bin/clang++-20 /usr/local/bin/clang++ \
 && ln -s /usr/bin/llvm-objdump-20 /usr/local/bin/llvm-objdump \
 && ln -s /usr/bin/llvm-symbolizer-20 /usr/local/bin/llvm-symbolizer \
 && echo 'ALL ALL=(ALL) NOPASSWD: ALL' > /etc/sudoers.d/ci
