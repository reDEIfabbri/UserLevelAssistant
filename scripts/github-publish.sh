#!/usr/bin/env bash
# UserLevelAssistant — Safe Git & GitHub Public Release Helper
# Default (--check) is strictly read-only. Mutating actions print [DRY-RUN] unless --yes is passed.

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

REPO_SLUG="reDEIfabbri/UserLevelAssistant"
REPO_DESC="Security-hardened autonomous Linux troubleshooting agent (ulad + network-isolated worker on :99)"

ACTION="check"
YES=0
KEEP_COAUTHOR=0
COMMIT_MSG="Harden POC boundaries, add ula(1) manual, CI, and doc alignment"
SSH_PUBKEY=""
VISIBILITY="--public"
TAG_NAME=""

usage() {
    cat <<'EOF'
Usage: scripts/github-publish.sh [OPTIONS]

Read-only default:
  --check                       Audit git identity, hygiene, secrets, gh auth, and branch state

Mutating actions (pass --yes to execute; without --yes they print [DRY-RUN]):
  --set-noreply-email           Query GitHub ID-linked noreply email via gh and set local user.email
  --enable-ssh-signing <pub>    Configure local SSH commit & tag signing with <ssh-pubkey-path>
  --squash-orphan               Squash current tree into a clean single-commit orphan main branch
      [--keep-coauthor]         Include Co-Authored-By trailer in --squash-orphan commit
  --commit-on-top [-m "<msg>"]  Stage non-ignored changes and commit on top of current HEAD
  --recreate-github-repo        Delete and recreate GitHub repo (purges old cached SHAs), push main,
      [--public | --private]    and enable Private Vulnerability Reporting
  --force-push                  Run git push --force-with-lease -u origin main
  --tag <tag>                   Create annotated tag <tag> and push it to origin
  --purge-backup                Delete pre-public-backup branch, expire reflogs, and run git gc
  --yes                         Actually execute the requested mutating action
  -h, --help                    Show this help
EOF
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --check) ACTION="check"; shift ;;
        --set-noreply-email) ACTION="set_noreply_email"; shift ;;
        --enable-ssh-signing)
            ACTION="enable_ssh_signing"
            [ "$#" -ge 2 ] || { echo "ERROR: --enable-ssh-signing requires <ssh-pubkey-path>" >&2; exit 2; }
            SSH_PUBKEY="$2"; shift 2 ;;
        --squash-orphan) ACTION="squash_orphan"; shift ;;
        --keep-coauthor) KEEP_COAUTHOR=1; shift ;;
        --commit-on-top) ACTION="commit_on_top"; shift ;;
        -m)
            [ "$#" -ge 2 ] || { echo "ERROR: -m requires a commit message" >&2; exit 2; }
            COMMIT_MSG="$2"; shift 2 ;;
        --recreate-github-repo) ACTION="recreate_github_repo"; shift ;;
        --public) VISIBILITY="--public"; shift ;;
        --private) VISIBILITY="--private"; shift ;;
        --force-push) ACTION="force_push"; shift ;;
        --tag)
            ACTION="tag"
            [ "$#" -ge 2 ] || { echo "ERROR: --tag requires a tag name" >&2; exit 2; }
            TAG_NAME="$2"; shift 2 ;;
        --purge-backup) ACTION="purge_backup"; shift ;;
        --yes) YES=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

run_mut() {
    if [ "$YES" -eq 1 ]; then
        "$@"
    else
        printf '[DRY-RUN]'
        printf ' %q' "$@"
        printf '\n'
    fi
}

require_gh_auth() {
    if ! command -v gh >/dev/null 2>&1; then
        echo "ERROR: gh CLI is not installed" >&2
        exit 1
    fi
    if ! gh auth status >/dev/null 2>&1; then
        echo "ERROR: gh CLI is not authenticated. Run: gh auth login" >&2
        exit 1
    fi
}

do_check() {
    local issues=0
    echo "=== Git & GitHub Pre-Flight Audit ==="
    echo "Branch: $(git rev-parse --abbrev-ref HEAD) (HEAD=$(git rev-parse --short HEAD))"
    echo "Dirty paths: $(git status --short | wc -l)"

    local ident
    ident="$(git var GIT_AUTHOR_IDENT)"
    echo "Author identity: $ident"
    if printf '%s' "$ident" | grep -qi '@gmail\.com'; then
        echo "  [WARN] Personal Gmail address active in Git author identity"
        issues=$((issues + 1))
    else
        echo "  [OK] Author email is non-Gmail"
    fi

    if git show-ref --verify --quiet refs/heads/pre-public-backup; then
        echo "  [WARN] Local branch pre-public-backup still exists ($(git rev-parse --short pre-public-backup))"
    else
        echo "  [OK] No local pre-public-backup branch"
    fi

    if git check-ignore -q TODO.private.md; then
        echo "  [OK] TODO.private.md is gitignored"
    else
        echo "  [WARN] TODO.private.md is NOT gitignored"
        issues=$((issues + 1))
    fi

    local tracked_secrets
    tracked_secrets="$(git ls-files '*.vault' '*.token' '*.key' '*.psk' '*.pem')"
    if [ -n "$tracked_secrets" ]; then
        echo "  [FAIL] Secret-like files tracked in git:"
        printf '%s\n' "$tracked_secrets"
        issues=$((issues + 1))
    else
        echo "  [OK] Zero secret-like extensions tracked"
    fi

    local untracked_secrets
    untracked_secrets="$(git ls-files --others --exclude-standard '*.vault' '*.token' '*.key' '*.psk' '*.pem')"
    if [ -n "$untracked_secrets" ]; then
        echo "  [FAIL] Unignored secret-like untracked files:"
        printf '%s\n' "$untracked_secrets"
        issues=$((issues + 1))
    else
        echo "  [OK] Zero unignored secret-like untracked files"
    fi

    if grep -rnE 'file:///home/|@gmail\.com|\.gemini/antigravity/brain' . \
        --exclude-dir=.git --exclude-dir=build --exclude='TODO.private.md' --exclude='github-publish.sh' >/dev/null 2>&1; then
        echo "  [FAIL] Private path or personal email found in repository files:"
        grep -rnE 'file:///home/|@gmail\.com|\.gemini/antigravity/brain' . \
            --exclude-dir=.git --exclude-dir=build --exclude='TODO.private.md' --exclude='github-publish.sh' || true
        issues=$((issues + 1))
    else
        echo "  [OK] Zero private paths or personal emails in repository files"
    fi

    if command -v gh >/dev/null 2>&1; then
        if gh auth status >/dev/null 2>&1; then
            echo "  [OK] gh CLI is authenticated"
        else
            echo "  [INFO] gh CLI not logged in (run: gh auth login)"
        fi
    else
        echo "  [INFO] gh CLI not installed"
    fi

    echo "=== Pre-Flight Summary: issues=$issues ==="
    [ "$issues" -eq 0 ]
}

case "$ACTION" in
    check)
        do_check
        ;;
    set_noreply_email)
        require_gh_auth
        noreply="$(gh api user --jq '"\(.id)+\(.login)@users.noreply.github.com"')"
        echo "Resolved GitHub ID-linked noreply email: $noreply"
        run_mut git config --local user.email "$noreply"
        ;;
    enable_ssh_signing)
        if [ ! -f "$SSH_PUBKEY" ]; then
            echo "ERROR: SSH public key not found: $SSH_PUBKEY" >&2
            exit 1
        fi
        run_mut git config --local gpg.format ssh
        run_mut git config --local user.signingkey "$SSH_PUBKEY"
        run_mut git config --local commit.gpgsign true
        run_mut git config --local tag.gpgsign true
        ;;
    squash_orphan)
        if ! git show-ref --verify --quiet refs/heads/pre-public-backup; then
            run_mut git branch pre-public-backup HEAD
        fi
        msg="Initial public release: UserLevelAssistant POC & Hardened MVP M1

Security-hardened autonomous Linux troubleshooting agent: ulad control
plane, network-isolated ula-worker on a virtual :99 desktop, root
ula-tierc-broker, and Landlock/seccomp-confined Tier A/B/C C helpers.

Licensed under Apache-2.0."
        if [ "$KEEP_COAUTHOR" -eq 1 ]; then
            msg="${msg}

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
        fi
        if [ "$YES" -eq 1 ]; then
            git checkout --orphan _public_clean_tmp
            git add -A
            git commit -m "$msg"
            git branch -M _public_clean_tmp main
            echo "Created clean single-commit orphan main: $(git rev-parse --short HEAD)"
        else
            echo "[DRY-RUN] git checkout --orphan _public_clean_tmp"
            echo "[DRY-RUN] git add -A"
            echo "[DRY-RUN] git commit -m \"Initial public release: UserLevelAssistant POC & Hardened MVP M1 ...\""
            echo "[DRY-RUN] git branch -M _public_clean_tmp main"
        fi
        ;;
    commit_on_top)
        run_mut git add -A
        run_mut git commit -m "$COMMIT_MSG"
        ;;
    recreate_github_repo)
        require_gh_auth
        if ! gh auth status 2>&1 | grep -q 'delete_repo'; then
            echo "NOTE: Deleting a GitHub repo requires the delete_repo scope."
            echo "If deletion fails, run: gh auth refresh -h github.com -s delete_repo"
        fi
        if [ "$YES" -eq 1 ]; then
            gh repo delete "$REPO_SLUG" --yes || true
            gh repo create "$REPO_SLUG" "$VISIBILITY" --description "$REPO_DESC" --source=. --remote=origin --push
            gh api -X PUT "repos/${REPO_SLUG}/private-vulnerability-reporting" >/dev/null 2>&1 || \
                echo "NOTE: Enable Private Vulnerability Reporting manually under Repo Settings -> Code security"
        else
            echo "[DRY-RUN] gh repo delete $REPO_SLUG --yes"
            echo "[DRY-RUN] gh repo create $REPO_SLUG $VISIBILITY --description \"$REPO_DESC\" --source=. --remote=origin --push"
            echo "[DRY-RUN] gh api -X PUT repos/${REPO_SLUG}/private-vulnerability-reporting"
        fi
        ;;
    force_push)
        run_mut git push --force-with-lease -u origin main
        ;;
    tag)
        run_mut git tag -a "$TAG_NAME" -m "UserLevelAssistant $TAG_NAME"
        run_mut git push origin "$TAG_NAME"
        ;;
    purge_backup)
        if git show-ref --verify --quiet refs/heads/pre-public-backup; then
            run_mut git branch -D pre-public-backup
        else
            echo "pre-public-backup branch already removed."
        fi
        run_mut git reflog expire --expire=now --all
        run_mut git gc --prune=now --aggressive
        ;;
esac
