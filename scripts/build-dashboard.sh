#!/bin/sh
# Build the operator dashboard (reDEIfabbri/ula-dashboard) and vendor the
# static output into internal/webui/dist, which ulad embeds with go:embed.
#
#   make dashboard                         pinned commit (DASHBOARD_REF) from GitHub
#   make dashboard DASHBOARD_DIR=../ula-dashboard
#                                          a local checkout, as it is (development)
#
# The output is committed, so building and installing ULA never needs Node.js.
# Builds are reproducible: the dashboard takes its SvelteKit version name from
# ULA_DASHBOARD_VERSION, so `make dashboard-check` can compare byte for byte.
set -eu

: "${DASHBOARD_REPO:?}" "${DASHBOARD_REF:?}" "${DASHBOARD_DIST:?}"
DASHBOARD_DIR="${DASHBOARD_DIR:-}"
WORK_DIR="${DASHBOARD_WORK_DIR:-build/ula-dashboard}"

if [ -n "$DASHBOARD_DIR" ]; then
    src="$DASHBOARD_DIR"
    version="$(git -C "$src" rev-parse HEAD)"
    if [ -n "$(git -C "$src" status --porcelain)" ]; then
        version="$version-dirty"
    fi
    # A local checkout may use the dashboard's own install-deps.sh layout
    # (node_modules symlinked for noexec drives); keep it if present.
    [ -e "$src/node_modules" ] || (cd "$src" && npm ci --ignore-scripts --no-audit --no-fund)
else
    src="$WORK_DIR"
    version="$DASHBOARD_REF"
    mkdir -p "$src"
    [ -d "$src/.git" ] || git -C "$src" init -q
    git -C "$src" fetch -q --depth 1 "$DASHBOARD_REPO" "$DASHBOARD_REF"
    git -C "$src" -c advice.detachedHead=false checkout -q --force FETCH_HEAD
    git -C "$src" clean -q -fdx -e node_modules
    (cd "$src" && npm ci --ignore-scripts --no-audit --no-fund)
fi

echo "Building ula-dashboard $version from $src"
(cd "$src" && ULA_DASHBOARD_VERSION="$version" npm run build)

# Precompressed copies are useless over loopback; leave them out of the binary.
mkdir -p "$DASHBOARD_DIST"
rsync -a --delete --exclude '*.gz' --exclude '*.br' "$src/build/" "$DASHBOARD_DIST/"
echo "Vendored ula-dashboard $version into $DASHBOARD_DIST"
