#!/bin/bash

set -e

# Install baseline system utilities and development tools
sudo apt-get update
sudo apt-get install -y build-essential pkg-config gpg wget ca-certificates \
  git-lfs curl ninja-build ccache doxygen graphviz python-is-python3 python3-dev \
  avahi-daemon avahi-utils iproute2 iputils-ping \
  lsb-release net-tools iw iftop htop nvtop patch evtest iwyu

git lfs install

# Install uv (fast Python package and project manager)
# https://docs.astral.sh/uv/getting-started/installation/
curl -LsSf https://astral.sh/uv/install.sh | sh
if [[ -f "${HOME}/.local/bin/env" ]]; then
  source "${HOME}/.local/bin/env"
fi

# Install support libraries for 3D graphics and GUIs
sudo apt-get install -y libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev \
libxi-dev libxss-dev libxtst-dev libxkbcommon-dev libdrm-dev libgbm-dev libgl1-mesa-dev \
libgles2-mesa-dev libegl1-mesa-dev libdbus-1-dev libibus-1.0-dev libudev-dev libthai-dev \
libpipewire-0.3-dev libwayland-dev libdecor-0-dev liburing-dev

# Install shader compiler (GLSL to SPIR-V) for GPU rendering modules
sudo apt-get install -y glslang-tools

# Install libcamera for camera modules
sudo apt-get install -y libcamera-dev libcamera-ipa libcamera-tools
