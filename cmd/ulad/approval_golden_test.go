package main

import (
	"flag"
	"fmt"
	"os"
	"regexp"
	"strings"
	"testing"

	"ula/internal/helpers"
)

var update = flag.Bool("update", false, "rewrite testdata/approvals.golden")

// approvalCalls are the calls whose approval is written down in
// testdata/approvals.golden: every action of every helper that can ask, and
// one call of each other tool.
const approvalCalls = `
ula-see
ula-gui click
ula-launch xterm
ula-doc --man ls
ula-slice x
ula-pkg-verify
ula-sec-audit
ula-stress memory
ula-stress cpu
ula-aur plan hello
ula-aur build hello
ula-hw-probe --kv
ula-fs write
ula-dmesg
ula-pci-diag
ula-net-diag ifaces
ula-net-ctl link
ula-net-ctl wifi-scan
ula-sock-diag
ula-smart-diag
ula-fs-diag
ula-proc-diag
ula-dmi-acpi
ula-crash-irq-diag
ula-power-thermal --governor powersave
ula-usb-ctl reset 1-2
ula-bt-ctl reset hci0
ula-av-diag snd
ula-input-diag
ula-gpu-diag
ula-rt-test
ula-time-ctl --rtc-status
ula-time-ctl --step-to-floor
ula-fw-diag
ula-journal
ula-svc restart x
ula-uinput
ula-fetch https://example.com/x x
ula-etc-snapshot commit
ula-etc-snapshot rollback
ula-etc-patch
ula-etc-patch --diff
ula-etc-patch --grub-rebuild
ula-pkg-install
ula-pkg-install check -- jq
ula-pkg-install update
ula-pkg-install update --dry-run
ula-pkg-install install -- jq
ula-pkg-install install --dry-run -- jq
ula-pkg-install install -- jq --dry-run
ula-pkg-local
ula-pkg-local inspect x
ula-pkg-local install x
ula-pkg-local remove x
ula-fw-install
ula-fw-install inspect x
ula-fw-install install x
ula-fw-install remove x
ula-cert-op
ula-cert-op pubinfo
ula-cert-op wireguard-gen
ula-cert-op tls-selfsigned
ula-cert-op tls-csr
ula-cert-op ssh-keygen
ula-fsck
ula-fsck check /dev/sdb1
ula-fsck repair /dev/sdb1
ula-fsck repair --dry-run /dev/sdb1
ula-kmod
ula-kmod load x
ula-kmod load --dry-run x
ula-kmod unload x
ula-kmod reload x
ula-mount-ctl
ula-mount-ctl list
ula-mount-ctl mount /dev/sdb1 stick
ula-mount-ctl mount --dry-run /dev/sdb1 stick
ula-mount-ctl umount stick
ula-recover
ula-recover image /dev/sdb old
ula-recover image --dry-run /dev/sdb old
ula-recover image /dev/sdb old --dry-run
ula-recover retry /dev/sdb old
ula-recover partitions old
ula-recover files old
ula-recover files --types jpg old
ula-recover files --dry-run old
ula-recover status
ula-recover stop old
`

// A change in this file is a change in what the operator is asked about: it
// must be visible in the review. After an intended change:
//
//	go test ./cmd/ulad -run TestApprovalGolden -update
func TestApprovalGolden(t *testing.T) {
	policies := []string{"tier_c_all", "tier_c_pkg", "auto"}
	var b strings.Builder
	fmt.Fprintf(&b, "%-50s", "# call")
	for _, p := range policies {
		fmt.Fprintf(&b, " %-10s", p)
	}
	b.WriteString("\n")
	seen := map[string]bool{}
	for _, call := range strings.Split(strings.TrimSpace(approvalCalls), "\n") {
		f := strings.Fields(call)
		seen[f[0]] = true
		fmt.Fprintf(&b, "%-50s", call)
		for _, p := range policies {
			d := &Daemon{prefs: map[string]string{"approval_policy": p}}
			why := d.approvalReason(f[0], f[1:], false)
			if why == "" {
				why = "-"
			}
			fmt.Fprintf(&b, " %-10s", why)
		}
		b.WriteString("\n")
	}
	got := regexp.MustCompile(` +\n`).ReplaceAllString(b.String(), "\n")
	for _, h := range helpers.All() {
		if !seen[h.Name] {
			t.Errorf("%s: add its actions to approvalCalls", h.Name)
		}
	}
	const file = "testdata/approvals.golden"
	if *update {
		if err := os.WriteFile(file, []byte(got), 0o644); err != nil {
			t.Fatal(err)
		}
	}
	want, err := os.ReadFile(file)
	if err != nil {
		t.Fatal(err)
	}
	if got != string(want) {
		t.Errorf("approvals changed; if intended, run with -update and review the difference.\ngot:\n%s\nwant:\n%s", got, want)
	}
}
