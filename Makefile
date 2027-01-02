CC       ?= gcc
CFLAGS   := -std=gnu11 -O2 -Wall -Wextra -Werror -Ihelpers/common
LDFLAGS  := -lm -ldl

GO       ?= go
# Reported by ulad at /api/capabilities (e.g. v0.1.0-3-g24697ba-dirty).
ULA_VERSION ?= $(shell git describe --tags --always --dirty 2>/dev/null || echo dev)
BUILD_DIR := build/libexec/ula
GO_BIN_DIR := build/bin
GO_BINS  := $(GO_BIN_DIR)/ulad $(GO_BIN_DIR)/ula $(GO_BIN_DIR)/ula-worker $(GO_BIN_DIR)/ula-tierc-broker
GO_SRCS  := $(shell find cmd internal -type f -name '*.go') $(shell find internal/webui/dist -type f 2>/dev/null) go.mod
SANDBOX_SRC := helpers/common/ula_sandbox.c
SANDBOX_HDR := helpers/common/ula_sandbox.h helpers/common/ula_signatures.h
PKG_SRC := helpers/common/ula_pkg.c helpers/common/ula_sha256.c helpers/common/ula_tool.c
PKG_HDR := helpers/common/ula_pkg.h helpers/common/ula_sha256.h helpers/common/ula_tool.h

TIER_A_BINS := \
	$(BUILD_DIR)/ula-see \
	$(BUILD_DIR)/ula-gui \
	$(BUILD_DIR)/ula-launch \
	$(BUILD_DIR)/ula-doc \
	$(BUILD_DIR)/ula-slice \
	$(BUILD_DIR)/ula-pkg-verify \
	$(BUILD_DIR)/ula-sec-audit \
	$(BUILD_DIR)/ula-stress \
	$(BUILD_DIR)/ula-aur \
	$(BUILD_DIR)/ula-hw-probe \
	$(BUILD_DIR)/ula-fs

TIER_B_BINS := \
	$(BUILD_DIR)/ula-dmesg \
	$(BUILD_DIR)/ula-pci-diag \
	$(BUILD_DIR)/ula-net-diag \
	$(BUILD_DIR)/ula-net-ctl \
	$(BUILD_DIR)/ula-sock-diag \
	$(BUILD_DIR)/ula-smart-diag \
	$(BUILD_DIR)/ula-fs-diag \
	$(BUILD_DIR)/ula-proc-diag \
	$(BUILD_DIR)/ula-dmi-acpi \
	$(BUILD_DIR)/ula-crash-irq-diag \
	$(BUILD_DIR)/ula-power-thermal \
	$(BUILD_DIR)/ula-usb-ctl \
	$(BUILD_DIR)/ula-bt-ctl \
	$(BUILD_DIR)/ula-av-diag \
	$(BUILD_DIR)/ula-input-diag \
	$(BUILD_DIR)/ula-gpu-diag \
	$(BUILD_DIR)/ula-rt-test \
	$(BUILD_DIR)/ula-time-ctl \
	$(BUILD_DIR)/ula-fw-diag \
	$(BUILD_DIR)/ula-journal \
	$(BUILD_DIR)/ula-svc \
	$(BUILD_DIR)/ula-uinput

TIER_C_BINS := \
	$(BUILD_DIR)/ula-etc-snapshot \
	$(BUILD_DIR)/ula-etc-patch \
	$(BUILD_DIR)/ula-pkg-install \
	$(BUILD_DIR)/ula-pkg-local \
	$(BUILD_DIR)/ula-fw-install \
	$(BUILD_DIR)/ula-cert-op \
	$(BUILD_DIR)/ula-fsck \
	$(BUILD_DIR)/ula-kmod \
	$(BUILD_DIR)/ula-mount-ctl \
	$(BUILD_DIR)/ula-recover

ALL_HELPERS := $(TIER_A_BINS) $(TIER_B_BINS) $(TIER_C_BINS)

.PHONY: deb iso-debian arch all build-helpers build-go test-milestone1 test-milestone2 test-security test-poc test-mvp-m1 test-mvp check-portable lint test-race test-sanitize sync watch watch-test docker-up docker-watch clean man man-check docs docs-serve dashboard dashboard-check

all: build-helpers build-go

build-helpers: $(ALL_HELPERS)

$(GO_BIN_DIR):
	mkdir -p $(GO_BIN_DIR)

build-go: $(GO_BINS)

$(GO_BIN_DIR)/ulad: $(GO_SRCS) | $(GO_BIN_DIR)
	CGO_ENABLED=0 $(GO) build -trimpath -ldflags "-X ula/internal/webui.Version=$(ULA_VERSION)" -o $@ ./cmd/ulad

$(GO_BIN_DIR)/ula: $(GO_SRCS) | $(GO_BIN_DIR)
	CGO_ENABLED=0 $(GO) build -trimpath -o $@ ./cmd/ula

$(GO_BIN_DIR)/ula-worker: $(GO_SRCS) | $(GO_BIN_DIR)
	CGO_ENABLED=0 $(GO) build -trimpath -o $@ ./cmd/ula-worker

$(GO_BIN_DIR)/ula-tierc-broker: $(GO_SRCS) | $(GO_BIN_DIR)
	CGO_ENABLED=0 $(GO) build -trimpath -o $@ ./cmd/ula-tierc-broker

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# These run a stock tool (ula_tool.c).
$(BUILD_DIR)/ula-pkg-verify $(BUILD_DIR)/ula-sec-audit $(BUILD_DIR)/ula-stress $(BUILD_DIR)/ula-aur: $(BUILD_DIR)/%: helpers/tier_a/%.c helpers/common/ula_tool.c helpers/common/ula_tool.h $(SANDBOX_SRC) $(SANDBOX_HDR) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $< helpers/common/ula_tool.c $(SANDBOX_SRC) -o $@ $(LDFLAGS)

$(BUILD_DIR)/%: helpers/tier_a/%.c $(SANDBOX_SRC) $(SANDBOX_HDR) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $< $(SANDBOX_SRC) -o $@ $(LDFLAGS)

$(BUILD_DIR)/%: helpers/tier_b/%.c $(SANDBOX_SRC) $(SANDBOX_HDR) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $< $(SANDBOX_SRC) -o $@ $(LDFLAGS)

$(BUILD_DIR)/%: helpers/tier_c/%.c $(SANDBOX_SRC) $(SANDBOX_HDR) $(PKG_SRC) $(PKG_HDR) | $(BUILD_DIR)
	$(CC) $(CFLAGS) $< $(SANDBOX_SRC) $(PKG_SRC) -o $@ $(LDFLAGS)

test-milestone1: build-helpers
	bash ./tests/milestone1_helpers_test.sh

test-milestone2: build-helpers build-go
	CGO_ENABLED=0 $(GO) test -v ./internal/... ./cmd/...
	bash ./tests/milestone2_daemon_test.sh

test-security: build-helpers build-go
	bash ./tests/security_boundary_test.sh

test-poc: test-milestone1 test-milestone2 test-security
	bash ./tests/poc_e2e_test.sh

test-mvp-m1: build-helpers build-go
	CGO_ENABLED=0 $(GO) test -v ./internal/store/... ./internal/auth/... ./internal/webui/...
	bash ./tests/mvp_milestone1_controlplane_test.sh

# Every suite, as in CI. Run it before a pull request.
test-mvp: lint check-portable build-helpers build-go test-race
	CGO_ENABLED=0 $(GO) vet ./...
	CGO_ENABLED=0 $(GO) test ./internal/... ./cmd/...
	bash ./tests/task_board_test.sh
	bash ./tests/milestone1_helpers_test.sh
	bash ./tests/milestone2_daemon_test.sh
	bash ./tests/mvp_milestone1_controlplane_test.sh
	python3 ./tests/eval/evaluation_test.py "$(CURDIR)/$(GO_BIN_DIR)" "$(CURDIR)/$(BUILD_DIR)"
	ASAN_OPTIONS=detect_leaks=0 ULA_TEST_CFLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all" \
		bash ./tests/security_boundary_test.sh
	bash ./tests/mvp_milestone5_packaging_test.sh
	bash ./tests/poc_e2e_test.sh

# Builds the helpers the way Ubuntu's compiler does (buffer checks on) and with
# kernel headers that lack the newest Landlock names. Both broke CI after a
# clean build on a newer system. The result is not installed.
PORTABLE_DIR := build/portable
check-portable:
	mkdir -p $(PORTABLE_DIR)/include/linux
	grep -Ev 'LANDLOCK_ACCESS_FS_IOCTL_DEV|LANDLOCK_ACCESS_NET|LANDLOCK_SCOPE' /usr/include/linux/landlock.h > $(PORTABLE_DIR)/include/linux/landlock.h
	$(MAKE) --no-print-directory -B build-helpers BUILD_DIR=$(PORTABLE_DIR)/bin \
		CFLAGS="$(CFLAGS) -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 -isystem $(PORTABLE_DIR)/include"

# build/ula_<version>_<arch>.deb. It needs at least the C library it was built
# with: build on the oldest system that should run it.
deb: build-helpers build-go
	sh ./packaging/debian/build-deb.sh "$(ULA_VERSION)"

# build/iso/ula-rescue_<version>_amd64.iso. Needs Debian, root and live-build.
# PROFILE=folder builds settings in, encrypted unless UNENCRYPTED=1.
iso-debian: deb
	sudo sh ./deploy/iso/debian-live/build.sh "$$(ls -t build/ula_*_amd64.deb | head -n 1)" build/iso $(if $(PROFILE),"$(PROFILE)" $(if $(UNENCRYPTED),--unencrypted))

# build/ula-<version>-1-<arch>.pkg.tar.zst, from the last commit. Needs makepkg.
# SRCDEST is new each time: makepkg's cached clone would stay on an old commit.
arch:
	@test -z "$$(git status --porcelain --untracked-files=no)" || echo "NOTE: uncommitted changes are not in the package"
	mkdir -p build/arch
	cp packaging/arch/PKGBUILD packaging/arch/ula.install build/arch/
	d="$$(mktemp -d)" && trap 'rm -rf "$${d:?}"' EXIT && cd build/arch && \
		SRCDEST="$$d" ULA_SOURCE="file://$(CURDIR)" PKGDEST="$(CURDIR)/build" makepkg -f -C

sync:
	sh ./scripts/watch-poc.sh --once

watch:
	sh ./scripts/watch-poc.sh

watch-test:
	sh ./scripts/watch-poc.sh --test

docker-up:
	sh ./scripts/watch-poc.sh --once --docker

docker-watch:
	docker compose -f deploy/docker/docker-compose.yml watch

# --- Documentation -------------------------------------------------------
# Manual pages are written in Markdown (docs/man/NAME.SECTION.md) and shared
# with the website; man/NAME.SECTION is generated from them with pandoc and
# committed so that building and installing do not need pandoc.
PANDOC   ?= pandoc
ZENSICAL ?= zensical
MAN_SRCS  := $(wildcard docs/man/*.md)
MAN_PAGES := $(patsubst docs/man/%.md,man/%,$(MAN_SRCS))

man: $(MAN_PAGES)

man/%: docs/man/%.md
	$(PANDOC) --standalone --from markdown-smart --to man --shift-heading-level-by=-1 $< -o $@

# Fails if a man page is stale or does not render cleanly (used in CI).
man-check:
	$(MAKE) --always-make man
	@if [ -n "$$(git status --porcelain -- man/)" ]; then \
		git status --short -- man/; \
		echo "man/ is out of date: run 'make man' and commit the result"; \
		exit 1; \
	fi
	for p in $(MAN_PAGES); do man --warnings -E UTF-8 -l $$p >/dev/null || exit 1; done

# Zensical reads mkdocs.yml. Its strict mode does not check the navigation.
docs:
	python3 scripts/check-docs-nav.py
	$(ZENSICAL) build --strict --clean

docs-serve:
	$(ZENSICAL) serve

# --- Operator dashboard -------------------------------------------------
# The Web UI is reDEIfabbri/ula-dashboard, built from a pinned commit and
# vendored into internal/webui/dist (embedded into ulad). See
# scripts/build-dashboard.sh. To update: bump DASHBOARD_REF, run
# `make dashboard`, and commit internal/webui/dist with the Makefile.
DASHBOARD_REPO ?= https://github.com/reDEIfabbri/ula-dashboard.git
DASHBOARD_REF  ?= aa185780ce62defbd6db7d09f5789636db22bdeb
DASHBOARD_DIR  ?=
DASHBOARD_DIST := internal/webui/dist
export DASHBOARD_REPO DASHBOARD_REF DASHBOARD_DIR DASHBOARD_DIST

dashboard:
	sh ./scripts/build-dashboard.sh

# Fails if internal/webui/dist is not exactly the build of DASHBOARD_REF (CI).
dashboard-check:
	$(MAKE) dashboard DASHBOARD_DIR=
	@if [ -n "$$(git status --porcelain -- $(DASHBOARD_DIST))" ]; then \
		git status --short -- $(DASHBOARD_DIST) | head -20; \
		echo "$(DASHBOARD_DIST) does not match ula-dashboard $(DASHBOARD_REF): run 'make dashboard' and commit the result"; \
		exit 1; \
	fi

clean:
	rm -rf build site

# Shell scripts: ShellCheck (skipped where it is not installed; CI has it), and
# no `| grep -q` in tests, see tests/lib/grepq.sh.
lint:
	@if git grep -nE '\| *grep +-[a-zA-Z]*q' -- 'tests/*.sh' ':!tests/lib/' ':!tests/task_board_test.sh'; then \
		echo "use grepq (tests/lib/grepq.sh) at the end of a pipeline"; exit 1; fi
	@if command -v shellcheck >/dev/null 2>&1; then \
		git grep -lE '^#!.*[/ ](ba|da)?sh$$' -- scripts tests plans deploy packaging | xargs shellcheck -S warning; \
	else echo "lint: shellcheck is not installed, skipped"; fi

# The race detector needs cgo; the binaries we ship do not. -short leaves out a
# test with a time limit that the detector's overhead would break.
test-race:
	CGO_ENABLED=1 $(GO) test -race -short -shuffle=on -count=3 ./internal/... ./cmd/...

# The C tests in tests/c with checks for invalid memory access and undefined
# behaviour. Leaks do not matter: a helper runs once and exits.
test-sanitize: build-helpers build-go
	ASAN_OPTIONS=detect_leaks=0 ULA_TEST_CFLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all" \
		bash ./tests/security_boundary_test.sh
