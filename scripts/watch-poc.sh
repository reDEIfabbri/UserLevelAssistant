#!/bin/sh
# Automatic change-detection, rebuild, test, and Docker Compose sync watcher for ULA POC.

set -eu

ONCE=0
RUN_TEST=0
RUN_DOCKER=0
INTERVAL=2

while [ "$#" -gt 0 ]; do
    case "$1" in
        --once)
            ONCE=1; shift ;;
        --test)
            RUN_TEST=1; shift ;;
        --docker)
            RUN_DOCKER=1; shift ;;
        --interval)
            INTERVAL="$2"; shift 2 ;;
        -h|--help)
            echo "Usage: watch-poc.sh [--once] [--test] [--docker] [--interval <sec>]"
            exit 0 ;;
        *)
            echo "Unknown option: $1" >&2
            exit 2 ;;
    esac
done

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT_DIR="$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)"
STAMP_FILE="$ROOT_DIR/build/.build.stamp"
DOCKER_STAMP="$ROOT_DIR/build/.docker.stamp"
COMPOSE_FILE="$ROOT_DIR/deploy/docker/docker-compose.yml"

compute_fingerprint() {
    (
        cd "$ROOT_DIR"
        {
            [ -f go.mod ] && echo "go.mod"
            [ -f Makefile ] && echo "Makefile"
            [ -f deploy/docker/Dockerfile ] && echo "deploy/docker/Dockerfile"
            [ -f deploy/docker/docker-compose.yml ] && echo "deploy/docker/docker-compose.yml"
            find cmd internal helpers configs scripts -type f \
                \( -name '*.go' -o -name '*.c' -o -name '*.h' -o -name '*.sh' -o -name '*.py' \
                   -o -name '*.toml' -o -name '*.conf' -o -name '*.sudoers' -o -name '*.polkit' \
                   -o -name '*.udev' -o -name '*.nft' -o -name '*.service' -o -name '*.slice' \
                   -o -name 'ula-x11-session' \) 2>/dev/null
            [ -d man ] && find man -type f -name '*.1' 2>/dev/null || true
        } | LC_ALL=C sort -u | xargs -r sha256sum | sha256sum | awk '{print $1}'
    )
}

run_docker_compose_up() {
    if docker info >/dev/null 2>&1; then
        docker compose -f "$COMPOSE_FILE" up --build -d
    elif [ "$(id -u)" -ne 0 ] && command -v sudo >/dev/null 2>&1; then
        sudo docker compose -f "$COMPOSE_FILE" up --build -d
    else
        docker compose -f "$COMPOSE_FILE" up --build -d
    fi
}

bins_missing() {
    [ ! -f "$ROOT_DIR/build/bin/ulad" ] || \
    [ ! -f "$ROOT_DIR/build/bin/ula" ] || \
    [ ! -f "$ROOT_DIR/build/bin/ula-tierc-broker" ] || \
    [ ! -f "$ROOT_DIR/build/libexec/ula/ula-gui" ] || \
    [ ! -f "$ROOT_DIR/build/libexec/ula/ula-see" ]
}

sync_once() {
    CUR_HASH="$(compute_fingerprint)"
    PREV_HASH=""
    [ -f "$STAMP_FILE" ] && PREV_HASH="$(cat "$STAMP_FILE" 2>/dev/null || true)"

    DID_BUILD=0
    if [ "$CUR_HASH" != "$PREV_HASH" ] || bins_missing; then
        echo "[watch-poc] Change detected (stamp=$CUR_HASH) -> rebuilding POC..."
        mkdir -p "$ROOT_DIR/build"
        make -C "$ROOT_DIR" build-helpers build-go
        printf '%s\n' "$CUR_HASH" > "$STAMP_FILE"
        DID_BUILD=1
        if [ "$RUN_TEST" -eq 1 ]; then
            echo "[watch-poc] Running make test-poc..."
            make -C "$ROOT_DIR" test-poc
        fi
    else
        echo "POC build is up-to-date (stamp=$CUR_HASH)"
    fi

    if [ "$RUN_DOCKER" -eq 1 ]; then
        PREV_DOCKER=""
        [ -f "$DOCKER_STAMP" ] && PREV_DOCKER="$(cat "$DOCKER_STAMP" 2>/dev/null || true)"
        if [ "$DID_BUILD" -eq 1 ] || [ "$CUR_HASH" != "$PREV_DOCKER" ]; then
            echo "[watch-poc] Rebuilding & restarting Docker POC container..."
            run_docker_compose_up
            printf '%s\n' "$CUR_HASH" > "$DOCKER_STAMP"
        else
            echo "Docker POC image is up-to-date (stamp=$CUR_HASH)"
        fi
    fi
}

sync_once
if [ "$ONCE" -eq 1 ]; then
    exit 0
fi

echo "[watch-poc] Watching POC files every ${INTERVAL}s (Ctrl+C to stop)..."
LAST_HASH="$(cat "$STAMP_FILE" 2>/dev/null || true)"
while true; do
    sleep "$INTERVAL"
    CUR_HASH="$(compute_fingerprint)"
    if [ "$CUR_HASH" != "$LAST_HASH" ] || bins_missing; then
        sync_once || echo "[watch-poc] Rebuild failed; keeping watcher alive for next edit..." >&2
        LAST_HASH="$CUR_HASH"
    fi
done
