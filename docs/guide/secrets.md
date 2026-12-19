# Secrets

Some tasks need a password or key, for example a Wi-Fi passphrase. ULA keeps these in a vault so that the AI never sees them.

## Storing a secret

Read the value from standard input so it does not end up in your shell history:

```bash
read -rs PSK && printf '%s' "$PSK" | ula secret set wifi_psk
unset PSK
```

Names may contain letters, digits, `_`, `.` and `-`.

## Binding a secret to a network

Before the assistant can use a secret, bind it to the configuration file and the Wi-Fi network (SSID) it belongs to:

```bash
ula secret bind wifi_psk NetworkManager/system-connections/Home.nmconnection --ssid 'Home Net'
```

The target is a path under `/etc`, and may be a glob such as `NetworkManager/system-connections/*.nmconnection`. The SSID must match exactly. A secret can have several bindings; remove them with `ula secret unbind wifi_psk [target]`.

For a workplace or university network (WPA-Enterprise / EAP, such as eduroam), also give the domain of the network's login server:

```bash
ula secret bind eap_pw NetworkManager/system-connections/Corp.nmconnection --ssid CorpNet --eap-domain radius.corp.example
```

The assistant can then use the password only in a profile that checks the server's certificate against your system's trusted certificate authorities and pins this domain. Without that check, anyone near you could set up a network with the same name and collect your password. Your IT department can tell you the domain.

Without a binding the secret is never written anywhere. LLM API keys and sign-in tokens (`openai_api_key`, `gemini_api_key`, `openrouter_api_key`, `llm_api_key`, `*_oauth_*_token`) are used by the daemon itself: they cannot be bound, and the assistant is not told they exist. This stops the assistant (or a prompt-injected web page) from putting your Wi-Fi password into a profile for a network it chose, where a rogue access point could capture it.

List and remove secrets with:

```bash
ula secret list        # names and bindings; values are never shown
ula secret rm wifi_psk
```

You can also store and remove secrets on the **Vault & DLP** page of the dashboard. Dashboard versions that support it can also add and remove bindings there; they use the same checks as `ula secret bind`.

## Using a secret in a task

Refer to the secret by its handle:

```bash
ula ask "connect wlan0 to MyNetwork using {{ULA_SECRET:wifi_psk}}"
```

The AI plans with the handle. When the assistant writes the Wi-Fi configuration, the root helper `ula-etc-patch` replaces the handle with the real value in memory and writes the file with mode 0600. The value never passes through the AI, the logs, or the replay script.

Secrets can only be placed as the password value of Wi-Fi configurations (NetworkManager connections and wpa_supplicant), and only into a file and network you bound the secret to. A request to put a secret anywhere else is refused.

## What is protected

- Everything the daemon shows or stores (task output, logs, the Web UI, support bundles) is scrubbed: any stored secret value is replaced by its handle.
- Downloads whose URL contains a secret are refused, so the AI cannot leak one through a web request.
- The worker that runs the AI's tools runs as a separate user that cannot read the vault.

## Keys and certificates

When a task needs a TLS certificate, an SSH key or a WireGuard key, the assistant asks `ula-cert-op` to create it as root. The private key stays in a root-only file (`/etc/ssl/private/ula-<name>.key`, `/etc/ssh/ula_<name>.key` or `/etc/wireguard/<iface>.key`); the assistant only gets the public key, the certificate path and its fingerprint, and refers to the key file by path in configs. These keys are not stored in the vault and are not copied into the `/etc` history. An existing key is never replaced unless the assistant asks to rotate it, which keeps the old one as `*.old-<time>.key`.

## Where the vault is

The vault is `/var/lib/ula/secrets.vault`, owned by the `ulad` user with mode 0600. It is **not encrypted**; it is protected by file permissions and user separation. Anyone with root on the machine can read it. Do not store secrets on a machine whose root account you do not trust.

The LLM API key passed with `ulad --llm-key` and the Web UI token are kept in memory only and are not written to the vault.
