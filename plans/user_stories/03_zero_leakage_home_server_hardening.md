# User Story 3: Zero-Leakage Home Server Hardening via a Cloud AI

- **Persona**: Privacy-conscious developer / self-hoster configuring WireGuard VPN, HTTPS reverse proxy TLS certificates, and an encrypted PostgreSQL database on a Linux server—while using a remote cloud LLM.
- **Core Capabilities Showcased**: 5-Layer Zero-Secret-Exposure security, `ula-cert-op`, in-memory Aho-Corasick DLP scrubbing, `AF_UNIX` documentation proxy, and strict `UID ulad != UID ula` process isolation.

---

## Plain-English Story (For Everyone)

Sam runs a small home server and wants to set up a private WireGuard VPN, an HTTPS web server with TLS certificates, and a password-protected database. Sam would love an AI to do the complex configuration and firewall wiring—**but refuses to ever send server passwords, database logins, or private encryption keys to a cloud AI on the internet**.

With `ula`, Sam gets full AI automation **with zero trust required**:
1. Sam places the database password in `ula`'s root-only vault (`sudo ula secret set db_admin_pass`), so the AI only knows the label `db_admin_pass` exists.
2. When the server needs new WireGuard and HTTPS encryption keys, `ula` asks a tiny locked root helper (`ula-cert-op`) to generate the keys inside a private root-only folder—and hands the AI **only the safe public address/fingerprint**, never the private key.
3. Even if a malicious webpage or rogue package tried to trick the AI into printing `/etc/shadow`, reading Sam's `~/.ssh` keys, or uploading files to the internet, `ula` physically blocks every escape route: the AI cannot read those folders, cannot inspect the background daemon's memory, cannot open any internet connection from its workspace, and an automatic filter strips any secret pattern before a single byte leaves the machine.

---

## Senior Engineer Technical Trace

### 1. Root-Side Blind Secret & Key Lifecycle
- Sam stores `db_admin_pass` via `ula secret set db_admin_pass`; `ulad` keeps it in `/var/lib/ula/secrets.vault` (`0600 ulad`).
- At service boot, `ulad` (`UID ulad`, `GID ula-net`) loads its vault into the in-memory **Aho-Corasick DLP automaton**; the vault file is `0600 ulad` and never readable by `UID ula`.
- For WireGuard & TLS keypairs, `ula` invokes **Tier C `ula-cert-op`**:
  ```sh
  sudo /usr/local/libexec/ula/ula-cert-op wireguard-gen --iface wg0
  sudo /usr/local/libexec/ula/ula-cert-op tls-selfsigned --cn lab.internal
  ```
  `ula-cert-op` writes private keys (`0600 root:root`) directly under `/etc/wireguard/wg0.key` and `/etc/ssl/private/lab.key`, returning **only** the WireGuard public key and TLS SHA-256 certificate fingerprint on stdout.

### 2. Blind Config Assembly, Sanitized Snapshots & Tier B Socket/Firewall/Journal Verification
- `ula` templates `/etc/postgresql/*/main/pg_setup.sql` or service env files using `{{ULA_SECRET:db_admin_pass}}` and applies them through **Tier C `ula-etc-patch`**.
- `ula-etc-patch` resolves `{{ULA_SECRET:db_admin_pass}}` strictly in memory, writes the target config (`0600 root:root`), commits non-secret config structure via `ula-etc-snapshot` (whose Layer 5 `.gitignore` drops `*.key`, `*.psk`, `/etc/shadow*`, and `/etc/ssl/private/*`), and records **only** the `{{ULA_SECRET:db_admin_pass}}` placeholder in `patches/` and `reproduce.sh`.
- **Zero-Root Service & Network Verification (Tier B)**: `ula` reloads services via `ula-svc reload nginx` and `ula-svc restart postgresql` (protected units like `ulad.service`, `nftables.service`, `sshd.service`, and `polkit.service` remain hard-denied), verifies port ownership via `ula-sock-diag --listen` (`NETLINK_SOCK_DIAG` without `SYS_ptrace`), inspects read-only firewall rules via `ula-fw-diag --nft` (`seccomp`-blocked from modifying `nftables`), and checks service startup logs via `ula-journal --unit nginx --unit postgresql` (DLP-scrubbed and excluding `authpriv`, `sshd`, and human user logs).

### 3. Five Defense-in-Depth Blocks Against Prompt Injection & Exfiltration
1. **No `ptrace` / `/proc/pid/mem`**: AI workers run as `UID ula` (`!= UID ulad`), blocking memory inspection of `ulad`'s DLP automaton or OAuth tokens.
2. **Hard Path Denylist**: Workers and Tier B/C tools block reads/diffs on `/etc/shadow`, `/home/<sam>/.ssh`, `/etc/ssl/private/*`, `/etc/wireguard/*.key`, and `/var/lib/ula-net/*`.
3. **Pre-Flight DLP Scrubber**: Strips any accidental PEM blocks (`-----BEGIN ... PRIVATE KEY-----`), JWTs, crypt hashes, and exact/Base64 vault matches before output reaches `BrainBackend`, `:99`, or `audit.jsonl`.
4. **Zero-Egress Worker Sandbox**: `nftables` filters on `socket cgroupv2 ula-worker.slice` and `skgid != ula-net`, dropping all TCP/UDP egress (even from `UID 0` package hooks). Online Arch/Debian Wiki lookups by `ula-doc` traverse `AF_UNIX /run/ula/doc-proxy.sock` (`GET`/`HEAD` only to whitelisted doc hosts).
5. **Operator Gate**: High-risk changes require `ula approve <task-id>` sent over `/run/ula/operator.sock` (`0660 root:ula-operator`), preventing `UID ula` self-approval.
