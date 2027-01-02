#!/usr/bin/env python3
"""Runs scripts/ula-rescue-profile on a folder with made-up system files.

Called by mvp_milestone5_packaging_test.sh. "ula" and "age" are stand-ins, so
it needs neither root nor an installation; "age" only marks the file.
"""
import io
import os
import pty
import select
import subprocess
import sys
import tarfile
import tempfile

SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts", "ula-rescue-profile")
MODEL = "provider=openrouter model=~vendor/best url=https://openrouter.ai/api/v1 key=openrouter_api_key strict_local=false"
SECRETS = {"openrouter_api_key": "sk-AAAA=1", "office.wifi-psk": "BBBB $x `y`", "backup_password": "CCCC",
           "openai_oauth_refresh_token": "DDDD"}
FAILED = 0


def check(name, ok, detail=""):
    global FAILED
    FAILED += not ok
    print(f"  [PASS] {name}" if ok else f"  [FAIL] {name} -- {detail}")


class System:
    def __init__(self, work):
        self.root = tempfile.mkdtemp(dir=work)
        self.bin = os.path.join(self.root, "bin")
        self.out = os.path.join(self.root, "out.age")
        self.model(MODEL + " approval_policy=tier_c_pkg")
        self.put("bin/age", '#!/bin/sh\nif [ "$1" = --decrypt ]; then head -n 1 "$2" | grep -qx FAKE || { echo "age: error" >&2; exit 1; }; '
                 'tail -n +2 "$2"; else [ ! -e "$0.fail" ] || { cat >/dev/null; exit 1; }; { echo FAKE; cat; } > "$3"; fi\n', 0o755)
        self.put("bin/systemctl", "#!/bin/sh\nexit 3\n", 0o755)
        self.put("run/.keep", "")
        self.put("etc/vconsole.conf", "KEYMAP=hu\n")
        os.symlink("../usr/share/zoneinfo/Europe/Budapest", self.root + "/etc/localtime")
        self.put("var/lib/ula/secrets.vault", "# vault\n" + "".join(f"{k}={v}\n" for k, v in SECRETS.items()))
        self.put("etc/ula/config.toml", '[daemon] # main\nlisten_http = "0.0.0.0:8420"\napproval_policy = "auto"\n\n'
                 '[fetch]\nmode = "off"\napproval_policy = "x"\n')
        nm = "etc/NetworkManager/system-connections/"
        self.put("etc/certs/corp.pem", "CERT")
        self.put(nm + "Corp net.nmconnection", "[connection]\nid=Corp\x1b[31m\ntype=wifi\ninterface-name=wlan0\npermissions=user:me:;\n\n"
                 "[wifi]\nssid=Corp\nmac-address=00:11:22:33:44:55\n\n[802-1x]\nca-cert=/etc/certs/corp.pem\npassword=EEEE\n")
        self.put(nm + "Home.nmconnection", "[connection]\nid=Home\ntype=wifi\n\n[wifi-security]\npsk-flags=1\n")
        self.put(nm + "bridge.nmconnection", "[connection]\nid=br0\ntype=bridge\n")

    def put(self, name, text, mode=0o600):
        path = os.path.join(self.root, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        os.chmod(path, mode)

    def model(self, line):
        self.put("bin/ula", f"#!/bin/sh\necho 'ULAD pid=1'\necho 'MODEL {line}'\n", 0o755)

    def env(self):
        return {"PATH": self.bin + ":" + os.environ["PATH"], "ULA_TEST_ROOT": self.root, "LC_ALL": "C"}

    def run(self, *args, answers=()):
        """Answers each question on a terminal. Returns (exit status, output)."""
        pid, fd = pty.fork()
        if pid == 0:
            os.execvpe("sh", ["sh", SCRIPT, *args], self.env())
        out, seen, answers = "", 0, list(answers)
        while True:
            if not select.select([fd], [], [], 20)[0]:
                os.kill(pid, 9)
                out += "\nTIMEOUT"
                break
            try:
                data = os.read(fd, 65536)
            except OSError:
                break
            if not data:
                break
            out += data.decode("utf-8", "replace")
            if answers and out[seen:].endswith(("]: ", "[y/N] ")):
                seen = len(out)
                os.write(fd, answers.pop(0))
        status = os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1])
        os.close(fd)
        return status, out

    def export(self, choice="", yes="y"):
        if os.path.exists(self.out):
            os.unlink(self.out)
        return self.run("export", self.out, answers=[a.encode() + b"\n" for a in [*choice.split("|"), yes]])

    def profile(self):
        with open(self.out, "rb") as f:
            assert f.readline() == b"FAKE\n"
            with tarfile.open(fileobj=io.BytesIO(f.read())) as tar:
                return {m.name[2:]: tar.extractfile(m).read().decode() for m in tar if m.isfile()}

    def clean(self):
        return os.listdir(self.root + "/run") == [".keep"]


def main():
    if os.getuid() == 0:
        print("  [SKIP] the export is tested only as an ordinary user")
        return 0
    with tempfile.TemporaryDirectory() as work:
        s = System(work)
        rc, out = s.export("")
        p = s.profile() if rc == 0 else {}
        check("Enter saves only the key of the model in use",
              p.get("secrets") == "openrouter_api_key=sk-AAAA=1\n" and set(p) == {"settings", "secrets", "config.toml"}, out)
        check("keyboard, time zone and model are saved", p.get("settings", "").split() == [
            "KEYBOARD=hu", "TIMEZONE=Europe/Budapest", "LLM_URL=https://openrouter.ai/api/v1", "LLM_MODEL=~vendor/best",
            "BACKEND=openrouter"], str(p.get("settings")))
        check("the stricter approval policy is saved, and no open Web UI", p.get("config.toml") ==
              '[daemon] # main\napproval_policy = "tier_c_pkg"\n\n[fetch]\nmode = "off"\napproval_policy = "x"\n'
              '[brain]\nstrict_local_llm = false\n', str(p.get("config.toml")))
        check("the file is private", rc == 0 and os.stat(s.out).st_mode & 0o777 == 0o600, out)
        check("sign-in tokens and bridges are not offered", "refresh_token" not in out and "br0' cannot be saved" in out, out)

        rc, out = s.export("9|1 x|3-2|08|2-3,4")
        p = s.profile() if rc == 0 else {}
        check("a wrong choice asks again", out.count("Please type numbers") == 4, out)
        check("exactly the chosen entries are saved", p.get("secrets") == "office.wifi-psk=BBBB $x `y`\nbackup_password=CCCC\n"
              and "network/1.nmconnection" in p and "network/2.nmconnection" not in p, out)
        net = p.get("network/1.nmconnection", "")
        check("a network loses what belongs to this computer and keeps its certificate",
              not any(w in net for w in ("interface-name", "permissions", "mac-address")) and "password=EEEE" in net
              and "ca-cert=/etc/NetworkManager/certs/1-ca-cert\n" in net and p.get("network/certs/1-ca-cert") == "CERT", net)
        shown = [v for v in [*SECRETS.values(), "EEEE", "\x1b"] if v in out]
        check("no value and no control character is shown", not shown, out)

        rc, out = s.export("none")
        check("none and all", rc == 0 and "secrets" not in s.profile() and s.export("all")[0] == 0
              and len(s.profile()["secrets"].split("\n")) == 4 and "network/2.nmconnection" in s.profile(), out)

        bad = []
        for used in ("auto", "tier_c_pkg", "tier_c_all", "?"):
            for filed in ("auto", "tier_c_pkg", "tier_c_all", "typo", None):
                s.model(MODEL + " approval_policy=" + used)
                s.put("etc/ula/config.toml", f'[daemon]\napproval_policy = "{filed}" # note\n' if filed else "[brain]\n")
                order = ["auto", "tier_c_pkg", "tier_c_all"]
                want = order[max(order.index(v) if v in order else 2 for v in (used, filed))]
                if s.export()[0] or s.profile()["config.toml"].count(f'approval_policy = "{want}"') != 1:
                    bad.append(f"{used}/{filed}")
        s.model(MODEL.replace("strict_local=false", "strict_local=true") + " approval_policy=auto")
        s.put("etc/ula/config.toml", "[brain]\nstrict_local_llm = false\n")
        if s.export()[0] or "strict_local_llm = true" not in s.profile()["config.toml"]:
            bad.append("strict_local")
        check("the stricter setting wins in every combination", not bad, str(bad))

        bad = []
        for line in ("provider=oauth_device model=m url=https://x key=openai_oauth_access_token", "provider=cli_bridge model= url= key=llm_api_key",
                     "provider=http_api model=? url=https://x key=llm_api_key", "provider=demo model= url= key=llm_api_key"):
            s.model(line + " strict_local=false approval_policy=tier_c_all")
            rc, out = s.export()
            if rc or "LLM_" in s.profile()["settings"] or "secrets" in s.profile() or "BACKEND" in s.profile()["settings"]:
                bad.append(line)
        check("a model that works only here is left out", not bad, str(bad))
        s.model(MODEL + " approval_policy=tier_c_all")

        before = open(s.out, "rb").read()
        rc, out = s.run("export", s.out)
        check("an existing file is not replaced", rc == 1 and open(s.out, "rb").read() == before, out)
        rc, out = s.export("1", "n")
        check("No saves nothing", rc == 1 and not os.path.exists(s.out) and s.clean(), out)
        rc, out = s.export("1", "\x03")
        check("Ctrl+C leaves nothing behind", rc != 0 and not os.path.exists(s.out) and s.clean(), out)
        s.put("bin/age.fail", "")
        rc, out = s.export("1")
        check("nothing is left if the encryption fails", rc == 1 and not os.path.exists(s.out) and s.clean(), out)
        os.unlink(s.bin + "/age.fail")
        r = subprocess.run(["sh", SCRIPT, "export", s.out], env=s.env(), input="1\ny\n", capture_output=True, text=True)
        check("it needs a terminal", r.returncode == 3 and not os.path.exists(s.out), r.stderr)

        s.export("all")
        r = subprocess.run(["sh", SCRIPT, "check", s.out], env=s.env(), capture_output=True, text=True)
        check("the saved file is a valid profile", r.returncode == 0 and s.clean(), r.stderr)
        rc, out = s.run("import", s.out)
        check("import is refused on an installed system", rc == 3, out)
        s.put("usr/lib/ula-rescue/acl", "")
        rc, out = s.run("import", s.out, answers=[b"\n"])
        check("import shows the content by name and asks", rc == 1 and "secret: backup_password" in out and "network: Corp?[31m (Wi-Fi)" in out
              and "openrouter.ai" in out and "CCCC" not in out and s.clean(), out)
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
