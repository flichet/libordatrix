# SPDX-License-Identifier: Apache-2.0
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential \
        git \
        ca-certificates \
        cmake \
        ninja-build \
        pkg-config \
        python3 \
        lua5.4 \
        doxygen \
        graphviz \
        cppcheck \
        clang-18 \
        clang \
        clang-format-18 \
        clang-format \
        clang-tidy-18 \
        clang-tidy \
        lld-18 \
        lld \
        llvm-18 \
        llvm \
        libclang-rt-18-dev \
        gcc-arm-none-eabi \
        libnewlib-arm-none-eabi \
        binutils-arm-none-eabi \
        gcc-aarch64-linux-gnu \
        g++-aarch64-linux-gnu \
        qemu-user \
    && rm -rf /var/lib/apt/lists/*
