# shellcheck shell=bash
# grep -q for the end of a pipeline. Plain `cmd | grep -q x` is wrong under
# pipefail: grep stops at the first match, cmd dies of SIGPIPE, and the match
# counts as a failure, so `! cmd | grep -q SECRET` can pass with the secret
# there. grepq reads its input to the end.
grepq() {
    local rc=0
    command grep -q "$@" || rc=$?
    cat >/dev/null
    return "$rc"
}
