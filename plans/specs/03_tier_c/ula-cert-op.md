# Binary Specification: `ula-cert-op` (Blind TLS, SSH & WireGuard Keypair Generator)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-cert-op` |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:ula` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`; not executable by `UID ula`)* |
| **Cgroup Slice** | Inherits caller's `ula-worker.slice` |
| **Network Egress Policy** | Zero network access (`ula-worker.slice`, no `GID ula-net`) |

## 2. Purpose & Single Responsibility

Generates or installs TLS certificates/private keys, SSH host/service keys, and WireGuard VPN keypairs directly on the root side (`/etc/ssl/private/`, `/etc/wireguard/`, `/etc/ssh/`) with `0600 root:root` permissions—returning **only the public key, public certificate, or SHA-256 fingerprint** so private cryptographic keys never touch `UID ula`, LLM context, or logs.

## 3. Privilege & Self-Confinement Contract

- **Privilege**: Runs with `euid == 0` via `ula-tierc-broker` (root service that accepts jobs only from `UID ulad`, after `ulad`'s approval gate).
- **Cryptographic Memory Handling**: Generates keys directly using OpenSSL / `wg genkey` / native crypto libraries in root memory, writes private keys atomically with `0600 root:root` inside fixed directories, and calls `explicit_bzero` on key buffers before exiting.

## 4. CLI Synopsis, Subcommands & Argument Validation

```text
ula-cert-op wireguard-gen --iface <wg0..wg9>
ula-cert-op tls-selfsigned --name <slug> --cn <hostname> [--days <1..3650>]
ula-cert-op tls-csr --name <slug> --cn <hostname>
ula-cert-op ssh-keygen --name <slug> [--type ed25519|rsa]
ula-cert-op pubinfo --type <wireguard|tls|ssh> --name <slug>
```

- `<slug>` strictly matches `^[a-zA-Z0-9_-]{1,32}$`; target private key paths are hardcoded under `/etc/wireguard/<iface>.key`, `/etc/ssl/private/ula-<slug>.key`, or `/etc/ssh/ula_<slug>_key`.

## 5. Hardcoded Safety Denylists & Boundaries

- **Zero Private Key Output**: Never prints PEM `-----BEGIN ... PRIVATE KEY-----` blocks, WireGuard private keys, passphrases, or key material on stdout or stderr.
- **No Overwrite of Existing Host Identity**: Refuses overwriting existing `/etc/ssh/ssh_host_*_key` or existing production keys unless explicit operator-approved `--rotate` is configured.
- **Layer 5 Snapshot Safety**: Private keys written under `/etc/ssl/private/` and `/etc/wireguard/*.key` are excluded from `/var/lib/ula/config-history.git` by Layer 5 `.gitignore`.

## 6. Output Micro-Grammar, Exit Codes (`0..4`), DLP & `reproduce.sh` Integration

- **Output**:
  - `CERT_OK type=wireguard iface=wg0 pubkey="A1B2C3...=" key_path=/etc/wireguard/wg0.key`
  - `CERT_OK type=tls name=lab cert=/etc/ssl/certs/ula-lab.crt sha256=9f86d0... key_path=/etc/ssl/private/ula-lab.key`
- **Replay Integration**: Emits idempotent `ula-cert-op` generation commands into `reproduce.sh` (regenerating fresh private keys on each fleet machine rather than copying static private keys!).
- **Exit Codes**: `0` OK, `1` crypto generation/write failure, `2` invalid slug/CN/type, `3` attempted read of private key or overwrite of protected host key, `4` crypto library / `wg` missing.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Blind Keygen Mechanism |
| :--- | :--- |
| **Linux / BSD** | `/usr/local/libexec/ula/ula-cert-op` (`0600 root:root` private keys, pubkey/hash stdout only) |
| **macOS** | `launchd` XPC verb `cert-op` storing non-exportable keys in System Keychain |
| **Windows** | `ulad-svc` Named Pipe verb `cert-op` creating non-exportable keys in `Cert:\LocalMachine\My` |

## 8. Verification & Security Test Cases

1. **Zero Private Key Leakage Test**: Run `ula-cert-op wireguard-gen --iface wg0` and `ula-cert-op tls-selfsigned --name lab --cn lab.internal`; verify stdout contains only the WireGuard public key and TLS fingerprint/cert path, while `/etc/wireguard/wg0.key` and `/etc/ssl/private/ula-lab.key` are `0600 root:root` and unreadable as `UID ula`.
2. **Fleet Replay Fresh-Key Test**: Execute generated `reproduce.sh` on a second VM and verify `ula-cert-op` generates a distinct keypair instead of cloning the first host's private key.
