# Binary Specification: `ula-dmi-acpi` (SMBIOS/DMI, ACPI Tables & GPE Storm Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-dmi-acpi` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Reads root-only `0400` SMBIOS/DMI tables (motherboard chipset, BIOS date/revision, DDR2/DDR3/DDR4 DIMM slot population and speeds), ACPI tables (`DSDT`, `FACP`, `MCFG`, `HPET`, `APIC`), `/sys/firmware/acpi/interrupts/*` (detecting ACPI GPE interrupt storms pegging a CPU core at 100% on older boards), and read-only EFI boot variables.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_dac_read_search=ep` (drops all other capabilities).
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: Read-only access restricted strictly to `/sys/firmware/dmi`, `/sys/firmware/acpi`, `/sys/devices/virtual/dmi/id`, and, for `--efi-vars`, single-file rules for `BootOrder-*`/`BootCurrent-*`/`Boot####-*` under `/sys/firmware/efi/efivars` (enumerated at runtime). Not the whole `efivars` directory: with `CAP_DAC_READ_SEARCH` that would expose vendor variables that are `0600` for a reason. Landlock denies `/etc/shadow`, `/etc/ula/secrets.vault`, and `/home/*`.
- **`seccomp-bpf` Policy**: Read-only opens (`O_RDONLY`); blocks `O_WRONLY`/`O_RDWR` (blocks `efivarfs` mutations), `execve`, and all network sockets.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-dmi-acpi --dmi [--memory | --bios | --board]
ula-dmi-acpi --acpi-tables [--list | --summary <table-name>]
ula-dmi-acpi --gpe [--storms]
ula-dmi-acpi --efi-vars [--boot-order]
```

- `<table-name>` matches `^[A-Z0-9]{4}$` (`FACP`, `DSDT`, `MCFG`, `APIC`, `HPET`, `DMAR`).

## 5. Hardcoded Safety Denylists & Boundaries

- **Hardware Serial/UUID Scrubbing**: Automatically redacts `product_serial`, `product_uuid`, `board_serial`, and `chassis_serial` before printing stdout so unique host tracking numbers are not leaked.
- **No EFI Variable Mutation**: Strictly read-only (Landlock read-only rules; seccomp `openat` only with `O_RDONLY`).

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `DMI board="ASUS P8Z77-V" bios="2104 (2013-08-13)" dimm=[DIMM_A1:4GB DDR3-1600, DIMM_B1:4GB DDR3-1600]`
  - `ACPI_GPE gpe0x17=984210_irq (STORM)`
- **Exit Codes**: `0` OK, `1` table/sysfs entry absent, `2` invalid arguments, `3` blocked write or path escape, `4` firmware sysfs unavailable (e.g., inside unprivileged container).

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-dmi-acpi` (`cap_dac_read_search=ep` + Landlock RO `/sys/firmware`) |
| **FreeBSD / OpenBSD** | Read-only `kenv smbios.*` + a `doas` rule pinned to `cmd /usr/sbin/acpidump args -t` (exact arguments) |
| **macOS** | As `ula`, no privilege: `ioreg -l` (`IOACPIPlatformDevice`, `AppleSMBIOS`) |
| **Windows** | As `ula`, no privilege: `GetSystemFirmwareTable('RSMB'/'ACPI', ...)` (available to non-administrators) |

## 8. Verification & Security Test Cases

1. **Serial Redaction Test**: Compare raw `/sys/devices/virtual/dmi/id/product_uuid` as root vs. `ula-dmi-acpi --dmi --board`; confirm serial/UUID values are replaced with `[REDACTED_HW_ID]`.
2. **Landlock / Vault Isolation Test**: Verify kernel blocks opening `/etc/ula/secrets.vault` or `/sys/firmware/efi/efivars/*` with `O_WRONLY`.
