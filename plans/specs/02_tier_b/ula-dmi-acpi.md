# Binary Specification: `ula-dmi-acpi` (SMBIOS/DMI, ACPI Tables & GPE Storm Inspector)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-dmi-acpi` |
| **Privilege Tier** | **Tier B — Zero-Root Scoped Capability** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0750` |
| **Cgroup Slice** | `ula-worker.slice` |
| **Status** | Implemented (2026-12-29) |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Reads root-only `0400` SMBIOS/DMI tables (motherboard chipset, BIOS date/revision, DDR2/DDR3/DDR4 DIMM slot population and speeds), ACPI tables (`DSDT`, `FACP`, `MCFG`, `HPET`, `APIC`), `/sys/firmware/acpi/interrupts/*` (detecting ACPI GPE interrupt storms pegging a CPU core at 100% on older boards), and read-only EFI boot variables.

## 3. Privilege & Kernel Self-Confinement Contract

- **Capability**: `cap_dac_read_search=p` (permitted, not effective). Measured on Debian 13: it is enough. `--dmi` and `--acpi-tables` raise it only after Landlock and seccomp are active, copy the tables into memory, and drop it for good before parsing. `--gpe` and `--efi-vars` read world-readable files and drop it first.
- **Startup Self-Confinement**: Calls `prctl(PR_SET_NO_NEW_PRIVS, 1)` on entry.
- **Landlock LSM**: read-only. With the capability: only `/sys/firmware/dmi/tables` and `/sys/firmware/acpi/tables`. Without it: also `/sys/firmware/acpi/interrupts` and `/sys/firmware/efi/efivars`, where variables with mode `0600` stay unreadable because the capability is gone.
- **`seccomp-bpf` Policy**: `openat` without write or create flags only (`open`, `creat`, `openat2` denied); no `execve`, sockets, `ptrace` or administration calls.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-dmi-acpi --dmi [--memory | --bios | --board]
ula-dmi-acpi --acpi-tables [--list | --summary <table-name>]
ula-dmi-acpi --gpe [--storms]
ula-dmi-acpi --efi-vars [--boot-order]
```

- `<table-name>` matches `^[A-Z0-9_]{4}[0-9]{0,3}$` as in sysfs, e.g. `SSDT12` (`FACP`, `DSDT`, `MCFG`, `APIC`, `HPET`, `DMAR`).

## 5. Hardcoded Safety Denylists & Boundaries

- **Serial numbers**: system and board serial numbers and the UUID appear as `[REDACTED_HW_ID]`; those of chassis, CPU and memory modules and all asset tags are not printed. A field that repeats one of them is redacted too.
- **Boot entries**: words that look like a disk serial number or MAC address are redacted from the titles. Optional data of an entry (it can hold a kernel command line) is not shown.
- **Licence data**: `MSDM` (Windows product key) and `SLIC` are listed by name and size only; `--summary` refuses them (exit `3`).
- No table is ever dumped. `DSDT`/`SSDT` byte code is not decoded.
- **No EFI Variable Mutation**: Strictly read-only (Landlock read-only rules; seccomp `openat` only with `O_RDONLY`).

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `BOARD vendor="ASUS" product="P8Z77-V" ...`, `BIOS vendor= version= date= release= uefi=`
  - `MEMORY slots=4 max=32GB ecc=none`, `DIMM slot="DIMM_A1" bank="BANK 0" size=8GB type=DDR4 speed=3200MT/s runs_at=2133MT/s vendor= part=`
  - `ACPI_TABLE FACP size= revision= oem= ... checksum=ok`, plus one decoded line for `FACP`, `MCFG`, `HPET`, `APIC`
  - `ACPI_GPE gpe17=984210_irq rate=48000/s state=enabled (STORM)`; counters are read twice, a second apart, and 1000 per second or more is a storm
  - `EFI_BOOT_ORDER Boot0006,Boot0004`, `EFI_BOOT Boot0006 active=yes kind=disk title= file=`
- **Exit Codes**: `0` OK, `1` table/sysfs entry absent, `2` invalid arguments, `3` blocked write or path escape, `4` firmware sysfs unavailable (e.g., inside unprivileged container).

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux** | `/usr/local/libexec/ula/ula-dmi-acpi` (`cap_dac_read_search=ep` + Landlock RO `/sys/firmware`) |
| **FreeBSD / OpenBSD** | Read-only `kenv smbios.*` + a `doas` rule pinned to `cmd /usr/sbin/acpidump args -t` (exact arguments) |
| **macOS** | As `ula`, no privilege: `ioreg -l` (`IOACPIPlatformDevice`, `AppleSMBIOS`) |
| **Windows** | As `ula`, no privilege: `GetSystemFirmwareTable('RSMB'/'ACPI', ...)` (available to non-administrators) |

## 8. Verification & Security Test Cases

1. `tests/c/dmi_acpi.c`: made-up SMBIOS, ACPI, GPE and boot entry data; every serial number is absent from the output; 20,000 damaged copies.
2. `tests/milestone1_helpers_test.sh`: paths and `MSDM` are refused (exit `3`).
3. In the VM: output compared with `dmidecode`.
