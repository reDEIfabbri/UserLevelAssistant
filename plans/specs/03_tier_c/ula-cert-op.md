# Binary Specification: `ula-cert-op` (Root-Side TLS, SSH & WireGuard Key Generator)

## 1. Binary Metadata

| Attribute | Value |
| :--- | :--- |
| **Binary Path** | `/usr/local/libexec/ula/ula-cert-op` |
| **Privilege Tier** | **Tier C — Narrow Single-Purpose `UID 0` Helper** |
| **Owner : Group** | `root:root` |
| **Mode & POSIX ACL** | `0700 root:root` *(executed only by `ula-tierc-broker` on behalf of `ulad`; not executable by `UID ula`)* |
| **Network Egress Policy** | None needed |
| **Tools** | `openssl` (TLS and WireGuard X25519 keys), `ssh-keygen` (SSH). `wg` is not needed |
| **Status** | Implemented (Milestone 2) |

## 2. Purpose & Single Responsibility

Generates TLS keys with a self-signed certificate or a CSR, SSH keys and WireGuard keypairs on the root side. It prints **only public material**: the public key, certificate path and SHA-256 fingerprint, or the CSR. Private keys never reach `UID ula`, the LLM context, task logs or `config-history.git`. The AI then wires the files into configs (for example with `ula-etc-patch`) by path, never by content.

## 3. Security Model

- **Fixed paths**. Names are validated, ULA-prefixed and cannot leave these files:

  | Type | Private key (`0600`) | Public files (`0644`) |
  | :--- | :--- | :--- |
  | WireGuard | `/etc/wireguard/<iface>.key` (dir `0700`) | `/etc/wireguard/<iface>.pub` |
  | TLS | `/etc/ssl/private/ula-<name>.key` (dir `0700`) | `/etc/ssl/certs/ula-<name>.crt` or `.csr` |
  | SSH | `/etc/ssh/ula_<name>.key` | `/etc/ssh/ula_<name>.key.pub` |

  System host keys (`/etc/ssh/ssh_host_*`) and every other file are unreachable by construction. The earlier draft named SSH keys `ula_<name>_key`, which the `/etc` snapshot did not exclude. The `.key` suffix matches its `*.key` exclusion, alongside `ssl/private/*` and `wireguard/*.key`.
- **No overwrite**: an existing key is refused (exit `3`). `--rotate` first renames the key and its public files to `<stem>.old-<UTC time>.<ext>` (the old key stays `0600` and excluded), then generates a new one. A symlink at any target path is refused.
- **Nothing private on stdout or stderr**:
  - generation tools run with stdout and stderr sent to `/dev/null`; only fingerprint commands (`openssl x509 -fingerprint`, `ssh-keygen -l`) are read;
  - every line the helper prints is assembled in a buffer and checked before release. Output containing `PRIVATE KEY`, or the WireGuard private key just generated, is withheld (exit `1`);
  - the WireGuard private key buffers are cleared with `explicit_bzero`;
  - the process runs with `umask 077`, so any file a tool creates is private until the helper makes the public ones `0644`.
- **No injection into the certificate subject**: `--cn` must be a DNS name (optionally `*.`-prefixed: letters, digits, `.`, `-`), so it cannot add `/O=`, `,` or extra SAN entries to `-subj` / `subjectAltName`.
- **WireGuard without `wg`**: `openssl genpkey -algorithm X25519` produces the same key as `wg genkey`. The raw 32 bytes (the end of the PKCS#8 and SPKI DER encodings) are base64-encoded in `wg` format, and the test suite checks that the pair matches.
- **Approval**: key generation follows `approval_policy` (`tier_c_all` asks). `pubinfo` is read-only and never asks.

## 4. CLI Synopsis & Argument Validation

```text
ula-cert-op wireguard-gen --iface <iface> [--rotate]
ula-cert-op tls-selfsigned --name <slug> --cn <hostname> [--days <1..3650>] [--rotate]
ula-cert-op tls-csr --name <slug> --cn <hostname> [--rotate]
ula-cert-op ssh-keygen --name <slug> [--type ed25519|rsa] [--rotate]
ula-cert-op pubinfo --type wireguard|tls|ssh --name <slug-or-iface>
```

- `<slug>` matches `^[A-Za-z0-9_-]{1,32}$`; `<iface>` matches `^[A-Za-z0-9_-]{1,15}$`.
- TLS keys are EC P-256 (`prime256v1`). The certificate has `CN=<hostname>` and `subjectAltName=DNS:<hostname>`, and is valid for 365 days by default.
- SSH keys are `ed25519` by default; `rsa` means 3072 bits. They have no passphrase (they are used by services) and the comment `ula-<slug>`.

## 5. Output Micro-Grammar & Exit Codes

```text
CERT_OK type=wireguard iface=<i> pubkey=<base64> key_path=<...>.key pub_path=<...>.pub
HINT use it from /etc/wireguard/<i>.conf without copying it: PostUp = wg set %i private-key /etc/wireguard/<i>.key
CERT_OK type=tls name=<n> cn=<cn> days=<d> cert=<...>.crt sha256=<AA:BB:...> key_path=<...>.key
CERT_OK type=tls-csr name=<n> cn=<cn> csr=<...>.csr key_path=<...>.key
-----BEGIN CERTIFICATE REQUEST----- ... (the public CSR)
CERT_OK type=ssh name=<n> key_type=ed25519|rsa fingerprint="<ssh-keygen -l>" key_path=<...> pub_path=<...>
PUBKEY <public key line>
CERT_INFO type=<t> name=<n> key_present=yes|no ...   (pubinfo, followed by PUBKEY lines for wireguard/ssh)
```

| Exit | Meaning |
| :--- | :--- |
| `0` | Generated / reported |
| `1` | Generation or write failed, or output withheld because it contained private material |
| `2` | Invalid subcommand, slug, interface, CN, days or key type |
| `3` | Key exists (no `--rotate`) or a target path is a symlink |
| `4` | `openssl` / `ssh-keygen` missing, or not run as root without the test override |

## 6. `ulad` Integration & Replay

- `pubinfo` needs no approval; the other subcommands follow `approval_policy`.
- `reproduce.sh` replays the recorded command, so another machine generates **its own** keys instead of copying this host's. On the same host, a replay without `--rotate` stops at exit `3` and keeps the existing key.
- `ula rollback` does not delete generated keys: config changes made with them are rolled back, and an unused key is harmless. Remove one by hand if needed.

## 7. Cross-Platform PAL Mapping

| OS | Equivalent Mechanism |
| :--- | :--- |
| **Linux / BSD** | `ula-cert-op` via `ula-tierc-broker` (`0600 root:root` private keys, public material on stdout only) |
| **macOS** | `launchd` broker verb `cert-op` storing non-exportable keys in the System Keychain |
| **Windows** | `ulad-svc` Named Pipe verb `cert-op` creating non-exportable keys in `Cert:\LocalMachine\My` |

## 8. Verification (`tests/milestone1_helpers_test.sh`, `tests/milestone2_daemon_test.sh`)

Unprivileged test mode: `ULA_TEST_CERT_ETC` stands in for `/etc`. The broker drops every `ULA_TEST_*` variable, and the helper ignores it as root.

1. The output of all four generators contains no `PRIVATE KEY`, no WireGuard private key, and no line of the TLS or SSH private keys. It does contain the CSR and the SSH public key.
2. Private keys are `0600`, `ssl/private` is `0700`, public files are `0644` and `ssl/certs` is `0755`.
3. The WireGuard public key equals the X25519 public key derived from the stored private key (44-character `wg` format).
4. The TLS certificate carries `DNS:<cn>`, and the printed fingerprint matches `openssl x509 -fingerprint -sha256`.
5. Re-generating an existing key exits `3`. `--rotate` makes a new key and keeps `wg0.old-<time>.key` (`0600`). A symlinked key path exits `3`.
6. Exit `2` for:
   - `/O=` or `,` in the CN
   - `../` in a name
   - `--days 9999`
   - `--type dsa`
   - a `/` in the interface
7. `pubinfo` reports public facts only.
8. `ulad` demo flow (`generate wireguard key`):
   - generation waits for approval; `pubinfo` does not;
   - the private key is `0600` and appears nowhere in the task directory, `ulad`'s log or its state directory.
