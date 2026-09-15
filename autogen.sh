#!/bin/sh
# Regenerates the build system. Only needed when building from git.
set -e
mkdir -p build-aux m4
autoreconf --install --force
