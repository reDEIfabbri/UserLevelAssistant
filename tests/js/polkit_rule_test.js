// Evaluates configs/90-ula.rules.polkit against mock polkit actions.
// Usage: node tests/js/polkit_rule_test.js configs/90-ula.rules.polkit
"use strict";
const fs = require("fs");
const vm = require("vm");

const rulePath = process.argv[2];
const rules = [];
const polkit = {
  Result: { YES: "yes", NO: "no", AUTH_ADMIN: "auth_admin", NOT_HANDLED: null },
  addRule: (fn) => rules.push(fn),
  log: () => {},
};
vm.runInNewContext(fs.readFileSync(rulePath, "utf8"), { polkit });

function decide(user, id, details) {
  const action = { id, lookup: (k) => (details || {})[k] };
  const subject = { user };
  for (const r of rules) {
    const res = r(action, subject);
    if (res !== null && res !== undefined) return res;
  }
  return null;
}

const SD = "org.freedesktop.systemd1.";
const cases = [
  // [user, action, details, expected]
  ["ula", SD + "manage-units", { unit: "NetworkManager.service", verb: "restart" }, "yes"],
  ["ula", SD + "manage-units", { unit: "NetworkManager.service", verb: "stop" }, "no"],
  ["ula", SD + "manage-units", { unit: "systemd-resolved.service", verb: "stop" }, "no"],
  ["ula", SD + "manage-units", { unit: "cups.service", verb: "stop" }, "yes"],
  ["ula", SD + "manage-units", { unit: "debug-shell.service", verb: "start" }, "no"],
  ["ula", SD + "manage-units", { unit: "emergency.target", verb: "start" }, "no"],
  ["ula", SD + "manage-units", { unit: "poweroff.target", verb: "start" }, "no"],
  ["ula", SD + "manage-units", { unit: "ulad.service", verb: "stop" }, "no"],
  ["ula", SD + "manage-units", { unit: "display-manager.service", verb: "stop" }, "no"],
  ["ula", SD + "manage-units", { unit: "gdm.service", verb: "stop" }, "no"],
  ["ula", SD + "manage-units", { unit: "NetworkManager.service", verb: "kill" }, "no"],
  ["ula", SD + "manage-units", {}, "no"], // systemd-run transient unit (no details)
  ["ula", SD + "manage-unit-files", {}, "no"],
  ["ula", SD + "set-environment", {}, "no"],
  ["ula", SD + "reload-daemon", {}, "yes"],
  ["ula", "org.freedesktop.timedate1.set-time", {}, "no"],
  ["ula", "org.freedesktop.timedate1.set-timezone", {}, "yes"],
  ["ula", "org.freedesktop.NetworkManager.network-control", {}, "yes"],
  ["ula", "org.freedesktop.NetworkManager.settings.modify.system", {}, "no"],
  ["ula", "org.freedesktop.NetworkManager.settings.modify.own", {}, "no"],
  ["ula", "org.freedesktop.udisks2.filesystem-mount", {}, "no"],
  ["ula", "org.freedesktop.udisks2.loop-setup", {}, "no"],
  ["ula", "org.freedesktop.policykit.exec", {}, "no"],
  ["ula", "org.freedesktop.login1.power-off", {}, "no"],
  ["ula", "org.example.unknown", {}, "no"],
  ["alice", SD + "manage-units", { unit: "debug-shell.service", verb: "start" }, null],
  ["ulad", "org.freedesktop.policykit.exec", {}, null],
];

let failed = 0;
for (const [user, id, details, want] of cases) {
  const got = decide(user, id, details);
  if (got !== want) {
    failed++;
    console.log(`FAIL ${user} ${id} ${JSON.stringify(details)}: got ${got}, want ${want}`);
  }
}
if (failed) process.exit(1);
console.log(`polkit rule: ${cases.length} cases OK`);
