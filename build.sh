#!/bin/sh
# Build salamander_nx.nsp in the AArch32 toolchain container (needs docker and
# libnx32 at ../libnx32/prefix, or DCR_LIBNX32).
exec "$(dirname "$0")/runtime/tools/docker_build.sh" "$@"
