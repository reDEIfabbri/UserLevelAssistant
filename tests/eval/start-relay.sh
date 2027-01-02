#!/bin/sh
# Starts proxy.py as its own user, which reads the API key from standard input,
# and waits until it is ready. For the workflow, and by hand in a throwaway
# virtual machine. Needs sudo. Other arguments go to proxy.py.
# Spec: plans/specs/04_system_and_deploy/model_evaluation.md
set -eu
# The prompt describes the computer, and the model's provider may keep it. A
# container is not enough: the helpers see the processor and the PCI devices of
# the real machine in it.
if ! systemd-detect-virt --vm --quiet; then
    echo "start-relay.sh: only in a virtual machine: a model would get facts about this computer" >&2
    exit 1
fi
here="$(cd "$(dirname "$0")" && pwd)"
dir=/var/tmp/eval-relay
id eval-relay >/dev/null 2>&1 || sudo useradd --system --no-create-home eval-relay
sudo install -d -o eval-relay -m 0755 "$dir"
sudo install -m 0644 "$here/proxy.py" "$dir/proxy.py"
sudo rm -f "$dir/port"
# The background process of a script gets no standard input unless it is passed on.
exec 3<&0
# shellcheck disable=SC2024 # the caller writes the log, not eval-relay
sudo -u eval-relay nohup python3 -I "$dir/proxy.py" --out "$dir" \
    --model google/gemma-4-31b-it:free --model nvidia/nemotron-3.5-super-vl:free=32 "$@" \
    <&3 >"${RUNNER_TEMP:-/tmp}/relay.log" 2>&1 &
exec 3<&-
i=0
while [ "$i" -lt 50 ]; do
    [ -s "$dir/port" ] && exit 0
    i=$((i + 1))
    sleep 0.2
done
cat "${RUNNER_TEMP:-/tmp}/relay.log" >&2
exit 1
