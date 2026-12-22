# Linux for make check-linux: what the README asks a developer to install.
FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates g++ gcc git libglib2.0-dev libpng-dev libsdl2-dev libslirp-dev make pkg-config python3 \
    && rm -rf /var/lib/apt/lists/* \
    && git config --system --add safe.directory '*'
