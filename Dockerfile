FROM debian:12

ARG TARGETARCH

ENV DEBIAN_FRONTEND=noninteractive
ENV DEVKITPRO=/opt/devkitpro
ENV DEVKITPPC=${DEVKITPRO}/devkitPPC
ENV PATH=${DEVKITPRO}/tools/bin:${DEVKITPPC}/bin:${PATH}

# Host build utilities for unpacking the devkitPro packages and building Not64
RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates \
        curl \
        make \
        xz-utils \
        zstd \
    && rm -rf /var/lib/apt/lists/*

# The Wii build's pinned toolchain: devkitPPC r47.1 with devkitPro's libogc 2.11.0, libfat and
# zlib (the same as the WiiSXRX fork's). Official devkitPro pacman archives, mirrored on
# wii.leseratte10.de. (The GameCube build, Makefile.menu2_gc, still needs libogc-rice:
# toolchain/setup_libogc_rice.sh.)
RUN set -eux; \
    case "${TARGETARCH:-$(dpkg --print-architecture)}" in \
        arm64) DKP_ARCH="linux_aarch64" ;; \
        amd64) DKP_ARCH="linux_x86_64" ;; \
        *) echo "Unsupported TARGETARCH: ${TARGETARCH}" >&2; exit 1 ;; \
    esac; \
    MIRROR="https://wii.leseratte10.de/devkitPro"; \
    install_pkg() { \
        echo "Installing $1 ..."; \
        curl -fsSL "$1" | tar --zstd -x -C / --exclude='.BUILDINFO' --exclude='.MTREE' --exclude='.PKGINFO'; \
    }; \
    install_pkg "${MIRROR}/devkitPPC/r47%20%282025-05-25%29/devkitPPC-r47.1-1-${DKP_ARCH}.pkg.tar.zst"; \
    install_pkg "${MIRROR}/devkitPPC/devkitppc-rules/devkitppc-rules-1.2.1-1-any.pkg.tar.zst"; \
    install_pkg "${MIRROR}/libogc/libogc_2.11.0%20%282025-05-25%29/libogc-2.11.0-1-any.pkg.tar.zst"; \
    install_pkg "${MIRROR}/libfat/libfat_2.1.0/libfat-ogc-2.1.0-1-any.pkg.tar.zst"; \
    install_pkg "${MIRROR}/portlibs/ppc-zlib-1.3.1-1-any.pkg.tar.zst"; \
    install_pkg "${MIRROR}/other-stuff/gamecube-tools/gamecube-tools-1.0.7-1-${DKP_ARCH}.pkg.tar.zst"; \
    install_pkg "${MIRROR}/other-stuff/general-tools/general-tools-1.4.4-1-${DKP_ARCH}.pkg.tar.zst"

WORKDIR /src
