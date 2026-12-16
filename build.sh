#!/usr/bin/env bash
set -euo pipefail

IMAGE_NAME="${NOT64_IMAGE:-not64-devkitpro:latest}"
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

usage() {
    cat <<'EOF'
Usage: ./build.sh [--rebuild-image] [command | make-args...]

Commands:
  wii              Build Not64 for Wii (default)       -> wii64-glN64.dol
  gc               Build Not64 for GameCube            -> cube64-glN64.dol
                   (needs libogc-rice: not in this image)
  clean            Clean Wii and GameCube build outputs
  shell            Open an interactive shell inside the toolchain container
  --rebuild-image  Rebuild the Docker toolchain image before running
  -h, --help       Show this help message

Examples:
  ./build.sh                  # Build Wii (wii64-glN64.dol)
  ./build.sh wii              # Build Wii (wii64-glN64.dol)
  ./build.sh gc               # Build GameCube (cube64-glN64.dol)
  ./build.sh clean            # Clean all object files and outputs
  ./build.sh shell            # Interactive devkitPPC + libogc shell in /src
  ./build.sh --rebuild-image wii
EOF
}

if ! command -v docker >/dev/null 2>&1; then
    echo "Error: docker is not installed or not in PATH." >&2
    exit 1
fi

if ! docker info >/dev/null 2>&1; then
    echo "Error: Docker daemon is not running. Start Docker Desktop and try again." >&2
    exit 1
fi

REBUILD_IMAGE=0
if [[ "${1:-}" == "--rebuild-image" ]]; then
    REBUILD_IMAGE=1
    shift
fi

case "${1:-}" in
    -h|--help)
        usage
        exit 0
        ;;
esac

if [[ "$REBUILD_IMAGE" -eq 1 ]] || ! docker image inspect "$IMAGE_NAME" >/dev/null 2>&1; then
    echo "Building toolchain Docker image (${IMAGE_NAME})..."
    docker build -t "$IMAGE_NAME" "$REPO_ROOT"
fi

CMD="${1:-wii}"
if [[ $# -gt 0 ]]; then
    shift
fi

case "$CMD" in
    shell)
        exec docker run --rm -it \
            -v "${REPO_ROOT}:/src" \
            -w /src \
            "$IMAGE_NAME" \
            /bin/bash
        ;;
    wii|Wii)
        exec docker run --rm \
            -v "${REPO_ROOT}:/src" \
            -w /src \
            "$IMAGE_NAME" \
            bash -c 'make -f Makefile.menu2_wii -j"$(nproc)" "$@"' -- "$@"
        ;;
    gc|GC|cube)
        exec docker run --rm \
            -v "${REPO_ROOT}:/src" \
            -w /src \
            "$IMAGE_NAME" \
            bash -c 'make -f Makefile.menu2_gc -j"$(nproc)" "$@"' -- "$@"
        ;;
    clean)
        exec docker run --rm \
            -v "${REPO_ROOT}:/src" \
            -w /src \
            "$IMAGE_NAME" \
            bash -c 'make -f Makefile.menu2_wii clean && make -f Makefile.menu2_gc clean'
        ;;
    *)
        exec docker run --rm \
            -v "${REPO_ROOT}:/src" \
            -w /src \
            "$IMAGE_NAME" \
            make -f Makefile.menu2_wii "$CMD" "$@"
        ;;
esac
