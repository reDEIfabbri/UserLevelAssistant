# Downloads

The assistant's tools run without network access. When a task needs something from the internet, the daemon downloads it on the assistant's behalf, following rules you set in the `[fetch]` section of `/etc/ula/config.toml`.

There are two ways a download happens:

- **Package installation.** `apt` and `pacman` started by ULA go through a proxy run by the daemon.
- **The `ula-fetch` tool.** The assistant can save a single file (a driver, a tarball) to `/var/lib/ula/workspace/downloads`.

The daemon records the SHA-256, URL, time and task of every `ula-fetch` download in `/var/lib/ula/fetch-ledger.tsv`. When the assistant later asks to install a file, the approval request says whether that exact file was downloaded and from where, or that it was not. See [Approvals and rollback](approvals-and-rollback.md).

Dashboard versions that support it show the downloads and the current `[fetch]` policy, including the mirror hosts found in your package sources. The policy can only be changed in `config.toml`.

## Choosing how open to be

| `mode` | Allowed hosts |
| :--- | :--- |
| `off` | None |
| `allowlist` | Only `allowed_hosts` |
| `sources` (default) | The hosts in your apt sources and pacman mirror list, plus `allowed_hosts` |
| `any` | Any public host |

In every mode, only downloads are possible: uploads (POST, PUT) are refused, redirects are checked again, and URLs containing a stored secret are refused. Addresses on your local network are refused unless you list the host in `allowed_hosts`.

## Examples

**Company mirrors only, HTTPS only:**

```toml
[fetch]
mode = "allowlist"
allowed_hosts = ["mirror.corp.example", "*.pkg.corp.example"]
allowed_ports = [443]
allow_plain_http = false
```

`*.pkg.corp.example` matches every subdomain of `pkg.corp.example`, but not `pkg.corp.example` itself.

**Distribution mirrors plus GitHub releases:**

```toml
[fetch]
mode = "sources"
allowed_hosts = ["github.com", "objects.githubusercontent.com"]
```

If a site redirects to a CDN, the CDN host must be allowed too.

**No downloads at all:**

```toml
[fetch]
mode = "off"
```

Restart the daemon after a change: `sudo systemctl restart ulad`. If the `[fetch]` section is invalid, the daemon refuses to start and logs the reason (`journalctl -u ulad`).

All settings are described in [`ula-config(5)`](../man/ula-config.5.md).
