# Downloads

The assistant's tools run without network access. When a task needs something from the internet, the daemon downloads it on the assistant's behalf, following rules you set in the `[fetch]` section of `/etc/ula/config.toml`.

There are three ways a download happens:

- **Package installation.** `apt` and `pacman` started by ULA go through a proxy run by the daemon.
- **The `ula-fetch` tool.** The assistant can save a single file (a driver, a tarball) to `/var/lib/ula/workspace/downloads`.
- **Documentation pages.** The assistant can look things up in the Arch, Debian and Gentoo wikis, the FreeBSD Handbook and the Debian manual pages. See [Documentation pages](#documentation-pages).

The daemon records the SHA-256, URL, time and task of every `ula-fetch` download in `/var/lib/ula/fetch-ledger.tsv`. When the assistant later asks to install a file, the approval request says whether that exact file was downloaded and from where, or that it was not. See [Approvals and rollback](approvals-and-rollback.md).

The file keeps the newest downloads. Above 10,000 entries or 4 MiB, the daemon removes the oldest and keeps at most 5,000 entries and 2 MiB. After that, the approval request for an unknown file also says since when the records are complete, because the file may have been downloaded before.

To list them:

```bash
ula fetch-log              # the newest 20
ula fetch-log TASK-ID      # those of one task
```

Dashboard versions that support it show the downloads and the current `[fetch]` policy, including the mirror hosts found in your package sources. The policy can only be changed in `config.toml`.

## Choosing how open to be

| `mode` | Allowed hosts |
| :--- | :--- |
| `off` | None |
| `allowlist` | Only `allowed_hosts` |
| `sources` (default) | The hosts in your apt sources and pacman mirror list, plus `allowed_hosts` |
| `any` | Any public host |

With `mode = "any"`, you can have the assistant ask before it downloads from a new place:

```toml
[fetch]
mode = "any"
ask_unlisted = true
allowed_hosts = ["github.com"]      # no question for these
```

Each `ula-fetch` download from a host that is not in `allowed_hosts` then waits for your approval, even with `approval_policy = auto`. The request shows the full address and the host. Nothing is sent before you approve. Look at the whole address: anything written in it reaches that host.

An approval covers one download from one host. If the site redirects to another unlisted host, the download is refused and the assistant can ask again for the new address. Files of GitHub releases are an exception: they come from `release-assets.githubusercontent.com`, at an address that only GitHub can create. List that host in `allowed_hosts`; the assistant cannot ask for it.

In every mode, only downloads are possible: uploads (POST, PUT) are refused, redirects are checked again, and URLs that contain a stored secret, or something that looks like a password or token, are refused. Only the second check is skipped when `github.com` redirects to its own download server, because that address contains a temporary token of GitHub. Addresses on your local network are refused unless you list the host in `allowed_hosts`.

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
allowed_hosts = ["github.com", "release-assets.githubusercontent.com"]
```

If a site redirects to a CDN, the CDN host must be allowed too.

**No downloads at all:**

```toml
[fetch]
mode = "off"
```

## AUR packages

On Arch Linux, the assistant can build a package from the [AUR](https://wiki.archlinux.org/title/Arch_User_Repository) if your task asks for one. By default ULA refuses the downloads, because the AUR is not one of your package sources. Allow it, and the hosts the package takes its files from:

```toml
[fetch]
mode = "sources"
allowed_hosts = ["aur.archlinux.org", "ftp.gnu.org"]
```

Or use `mode = "any"` with `ask_unlisted = true` to decide for each download.

The build runs as the unprivileged user `ula`, without network access, and can write only to its own folder below `/var/lib/ula/workspace/aur`. That protects your system during the build, not afterwards: nobody checks AUR packages, and an installed package can do anything its author wants. ULA asks before it installs one; read the `PKGBUILD` and the install scripts first.

What does not work: packages that fetch their sources with Git (most `-git` packages), builds that download more while they run, and builds that take longer than 9 minutes. PGP signatures of the sources are not checked, only their checksums. The kernel must be Linux 6.12 or newer.

## Documentation pages

The assistant reads the manuals installed on the machine first. For wiki pages, the daemon contacts five fixed sites over HTTPS: `wiki.archlinux.org`, `wiki.debian.org`, `wiki.gentoo.org`, `docs.freebsd.org` and `manpages.debian.org`. This works in `sources` mode without listing them in `allowed_hosts`.

The site sees the page name and your IP address. Fetched pages are kept for later use in `/var/lib/ula/docs-offline`. Anyone can edit a wiki, so the assistant is told to treat these pages as reference text and not as instructions. This does not guarantee that it ignores a malicious page; root actions still wait for your approval by default.

To turn it off:

```toml
[doc_proxy]
offline_only = true
```

It is also off with a local-only LLM (`strict_local_llm = true` or the `local_lan` backend) and with `mode = "off"`. In `allowlist` mode, add the sites you want to `allowed_hosts`.

Restart the daemon after a change: `sudo systemctl restart ulad`. If the `[fetch]` section is invalid, the daemon refuses to start and logs the reason (`journalctl -u ulad`).

All settings are described in [`ula-config(5)`](../man/ula-config.5.md).
