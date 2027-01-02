# System Specification: Export and Import of Rescue Profiles

> **Status**: approved by the operator on 2027-01-02 (§7), built (T63) as `scripts/ula-rescue-profile`.
> **Scope**: make the profile of a [rescue image](deployment_targets.md#22-profiles) from a running system, and load one without building a new image. The [format](../../../docs/getting-started/rescue-image.md#prepare-it-for-your-own-place) stays the one of T62.

## 1. Commands

Both belong to `ula-rescue-profile`, which already checks and loads profiles, so the format stays in one program. The script moves from the image into the ULA package (`/usr/local/sbin/ula-rescue-profile`, `root:root` `0755`), and the image gets it from there.

| Command | Where | Effect |
| :--- | :--- | :--- |
| `sudo ula-rescue-profile export FILE.age` | installed system | Lets the operator choose from a numbered list (§2.1), shows what goes in, asks, then writes the encrypted profile |
| `sudo ula-rescue-profile import FILE.age` | rescue image only | Shows what is in it, asks, then loads it like `unlock` |
| `make iso-debian PROFILE=FILE.age` | build machine | Takes an exported file as well as a folder |

Exit codes are `0..4` as for all ULA programs; `4` if `age` is missing.

**Only the operator runs them.** They need root and a terminal. There is no helper, no Tier C job, no `ulad` request and no line in the prompt, so the assistant can neither start an export nor learn that one exists. `UID ula` has no way to become root, and the script refuses to run without a terminal.

## 2. What is exported

| Part | Default | Source and changes |
| :--- | :--- | :--- |
| `KEYBOARD`, `TIMEZONE` | yes | The console or X11 layout, and the time zone |
| `HOSTNAME` | no | Two computers with one name on a network cause trouble |
| `BACKEND`, `LLM_URL`, `LLM_MODEL` | yes | The model in use (`backend.json`, else `ulad`'s options) |
| Key of that model's provider | suggested in the list | Read from the vault by root. A key given only with `--llm-key` is not there; the export says so |
| Other vault secrets | chosen from the list | Same |
| `config.toml` | yes | With the changes in §2.2 |
| Network connections | chosen from the list | `/etc/NetworkManager/system-connections`, see §2.3 |
| Own certificate authorities | chosen from the list | `/usr/local/share/ca-certificates`, `/etc/ca-certificates/trust-source/anchors` |

**Never exported:** sign-in tokens (`*_oauth_*_token`, `oauth-sessions.json`), because a provider may replace the refresh token on use, which would sign out one of the two systems; the Web UI token; tasks, logs and undo data; SSH keys and the machine ID. Sign-in tokens are not in the list. If the model uses a sign-in or `cli_bridge`, the export says that the rescue system needs an API key instead, and leaves the model out.

Secret bindings are left out too: a connection file already holds its own password.

### 2.1 Choosing from a list

Secrets, networks and certificate authorities are offered as one numbered list, so nobody has to know or type their names:

```text
Secrets (only the names are shown)
   1  openrouter_api_key     key of the AI model in use
   2  office_wifi_psk
   3  backup_password
Networks
   4  Office                 Wi-Fi, with password
   5  Server room            Ethernet
   6  Home                   Wi-Fi, will ask for its password
Which ones? Numbers such as 1 4-5, "all" or "none" [1]:
```

- Only the key of the AI model in use is suggested. Enter takes that one; everything else must be typed. `all` must be written out.
- An unknown number or word asks again and never counts as a choice.
- The list shows names and kinds, never a value, a part of one or its length. `ula secret list` shows the same names to every operator already, so this reveals nothing new.
- Names of networks can come from other people's devices: control characters are replaced before they are printed.
- The preview in §3 repeats the choice by name before anything is written.

### 2.2 `config.toml`

The rescue system must not be less careful than the system the profile comes from. In the exported copy:

- `approval_policy` is the stricter one of the file and the preference set with `ula pref`, which overrides the file.
- `strict_local_llm` is `true` if the file, `ulad`'s options or the saved model choice say so.
- `listen_http` is left at its default (loopback), because nothing protects the console of a rescue system.

The export names each line it changed.

### 2.3 Network connections

- Only Wi-Fi, Ethernet and WireGuard. Anything else is refused by name: bridges and VLANs describe one computer, and the image has no VPN plugins.
- `interface-name`, `mac-address` and `permissions` are removed. The last one limits a connection to users that the rescue system does not have.
- Certificates and keys that a connection names by path are copied to `network/certs/`, and the paths are changed to `/etc/NetworkManager/certs/`. They are listed in the preview. Only regular files up to 64 KiB are accepted.
- A password that is kept in a user's keyring (`*-flags=1`) or never saved (`2`) is not in the file. The export says which connection will ask for it.
- For WireGuard it warns that the same key must not be in use on both computers at once.
- Networks set up with `systemd-networkd`, `wpa_supplicant`, `iwd` or netplan are not exported. If one of them is in use, the export says so.

## 3. Writing the file

1. Collect the parts in a new `0700` folder under `/run` (RAM), deleted on every exit, including signals.
2. Run the same `check` that the build and the image use. A profile that could not be loaded is never written.
3. Show the preview: names only, never a value. Ask; the default is no.
4. Pack the folder straight into `age --passphrase`, which asks for the passphrase on the terminal and offers to make one up.
5. The file is created with the rights of the user who called `sudo`, mode `0600`. An existing file is never replaced.

There is no unencrypted export. Whoever needs one for a server room makes the folder by hand, as before.

`/run` can end up in swap. This adds no new exposure worth a mechanism: the vault and the connection files are on the same computer's disk in plain text already.

## 4. Loading the file

- `import` works only in the rescue image and only if no profile was loaded since the start. On an installed system it would replace working settings; see decision 4.
- ULA mounts nothing for it: the operator mounts the stick (read-only is enough) and names the file.
- `age` authenticates the file before `tar` reads it. After that the steps are those of `unlock`: unpack to RAM, `check`, load, delete.
- The preview names the networks, certificate authorities, secrets, model address and approval policy, and points out a policy other than `tier_c_all`. A profile from someone else can send prompts to their server, so it must be seen before it is loaded.
- `build.sh` asks for the passphrase once to run `check` in RAM, then puts the file into the image unchanged.

## 5. Threats

| Threat | Answer |
| :--- | :--- |
| The stick or file is lost | `age` with scrypt; the strength is the passphrase. The guide already advises a key with a spending limit |
| The assistant starts an export or reads the file | Root and a terminal are needed; the file is `0600` and belongs to the operator; no secret value passes through `ulad`, a log or a task |
| Secrets in program arguments or the environment | Only names are arguments. Values go through files in the `0700` folder and pipes |
| A changed file | Refused by `age` |
| A connection that names a file it should not, such as `/etc/shadow`, as its certificate | The path is in the preview, and the copy only goes into the operator's encrypted file |

What this does change: until now, no ULA command gave a secret out of the vault. Root can read the vault anyway, so nobody gains access, but the exported file is a new copy that stays valid until the key is cancelled.

## 6. Changes and tests

**Changes:** the script, `install.sh` (the Debian and Arch packages use it), the table in `internal/doctor`, `age` as an optional package (`Suggests` / `optdepends`), `build.sh`, the image's file list, the rescue guide and a man page. `check` must also accept `.` and `-` in secret names, which the vault allows and the profile format does not.

**Measured (Debian 13):** `loadkeys` does not know the X11 names of some layouts, so `gb`, `hr`, `si`, `ch`, `br`, `latam` and `jp` are translated; another unknown name gives a warning when the profile is loaded. Without `permissions` and `interface-name`, NetworkManager in the image accepts the connections. `age` writes no file if the terminal closes or the passphrase prompt is interrupted.

The model in use, the name of its key and the approval policy come from the `MODEL` line of `ula status`.

**Tests without root** (made-up system folders, `age` replaced by a stand-in where it is missing):
- Every part lands in the profile, and `check` accepts it.
- No secret value in the preview, in error messages or in any argument list.
- The list: single numbers, ranges, `all`, `none`, Enter, wrong numbers and words. Only what was chosen is in the profile.
- Sign-in tokens are never offered. Other connection types, an existing output file and a missing terminal are refused.
- The stricter policy wins in every combination.
- The folder in `/run` is gone after success, refusal, Ctrl+C and a failing `age`.

**In the VM:** export from an installed system, build an image from the file, import the same file into an image without a profile with `boot-test.py`, a wrong passphrase, a damaged file, and a real connection with a certificate.

## 7. Decisions of the operator

| # | Question | Decision |
| :--- | :--- | :--- |
| 1 | May a root command write vault secrets and network passwords into an encrypted file? | Yes: only on a terminal, with a preview, and never without encryption |
| 2 | What goes in? | Always: basic settings, `config.toml` and the model. Secrets, networks and certificate authorities: chosen by the operator from a numbered list (§2.1; the list for secrets is the operator's wish of 2027-01-02) |
| 3 | `age` as a new optional package for installed systems? | Yes. It is in Debian and Arch, and the image and the build use it already. ULA works without it |
| 4 | Import on installed systems too? | Not now. It would have to replace settings that work, and needs backups and an undo |
