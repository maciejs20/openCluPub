#!/bin/bash
# Self-test of scripts/git-hooks/pre-commit and pre-push on scratch repositories, no network.
# Expected, pre-commit: clean platform/ -> commit passes; modified or untracked file in platform/ -> refused; empty
# platform/ -> passes; a staged credentials file -> refused. Pre-push: a commit that does not touch the pointer passes
# (also with an empty platform/); a pointer absent from origin -> refused, also when only an earlier commit of the push
# holds it, and when a tag of that name exists only locally; pointer on origin -> passes; a new branch with a published
# pointer -> passes; pointer changed with an empty platform/ -> refused.
# Usage: test/scripts/git_hooks/run.sh (from the project root). Exit 0 = ok.
set -u
dir="$(cd "$(dirname "$0")" && pwd)"
kHooks="$(cd "$dir/../../../scripts/git-hooks" && pwd)"
readonly kHooks
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
fail=0
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@t GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@t

# Reports one case: name, expected exit code, expected text in the output (fixed string; empty matches all).
check()
{
  if [ "$rc" != "$2" ] || ! grep -qF -- "$3" <<< "$out"; then
    echo "FAIL $1 (rc $rc): $out"; fail=1
  else
    echo "OK $1"
  fi
}

# Tries a commit in the project; sets out and rc.
try_commit()
{
  out="$(git -C "$tmp/proj" commit -q --allow-empty -m "$1" 2>&1 < /dev/null)"; rc=$?
}

# Tries a push of HEAD to branch $1 of the project's origin; sets out and rc.
try_push()
{
  out="$(git -C "$tmp/proj" push -q origin "HEAD:refs/heads/$1" 2>&1 < /dev/null)"; rc=$?
}

# Adds a commit in the platform work repository, not yet on its origin; prints its id.
platform_commit()
{
  git -C "$tmp/work" commit -q --allow-empty -m "$1"
  git -C "$tmp/work" rev-parse HEAD
}

# Points the project's platform/ at commit $1 and commits that.
move_pointer()
{
  git -C "$tmp/proj/platform" fetch -q "$tmp/work" "+refs/heads/*:refs/remotes/w/*" < /dev/null
  git -C "$tmp/proj/platform" checkout -q --detach "$1" < /dev/null
  git -C "$tmp/proj" add platform
  git -C "$tmp/proj" commit -q -m "pointer $1" < /dev/null
}

git init -q --bare -b main "$tmp/platform.git"
git init -q --bare -b main "$tmp/proj.git"
git init -q -b main "$tmp/work"
echo a > "$tmp/work/a"; git -C "$tmp/work" add a; git -C "$tmp/work" commit -q -m one
git -C "$tmp/work" remote add origin "$tmp/platform.git"; git -C "$tmp/work" push -q origin main < /dev/null
git init -q -b main "$tmp/proj"
git -C "$tmp/proj" remote add origin "$tmp/proj.git"
git -C "$tmp/proj" config core.hooksPath "$kHooks"
git -C "$tmp/proj" -c protocol.file.allow=always submodule add -q "$tmp/platform.git" platform < /dev/null
git -C "$tmp/proj" commit -q -m base < /dev/null

# --- pre-commit ---
try_commit clean; check "commit with a clean platform" 0 ""
echo x > "$tmp/proj/platform/a"
try_commit modified; check "commit with a modified file" 1 "platform/ has changes"
git -C "$tmp/proj/platform" checkout -q -- a
echo x > "$tmp/proj/platform/new"
try_commit untracked; check "commit with an untracked file" 1 "?? new"
rm "$tmp/proj/platform/new"
mkdir -p "$tmp/proj/src/app"; echo x > "$tmp/proj/src/app/secrets.h"; git -C "$tmp/proj" add -f src/app/secrets.h
try_commit secret; check "commit with credentials" 1 "src/app/secrets.h"
git -C "$tmp/proj" rm -q --cached src/app/secrets.h; rm -r "$tmp/proj/src"

# --- pre-push ---
try_push main; check "first push, published pointer" 0 ""
try_commit other; try_push main; check "push without a pointer change" 0 ""

unpublished="$(platform_commit two)"
move_pointer "$unpublished"
try_push main; check "pointer absent from origin" 1 "absent from its origin"
git -C "$tmp/proj/platform" tag local-only "$unpublished"
try_push main; check "pointer only under a local tag" 1 "absent from its origin"
try_commit later; try_push main; check "earlier commit of the push holds it" 1 "absent from its origin"
try_push fresh; check "new branch, unpublished pointer" 1 "absent from its origin"
git -C "$tmp/work" push -q origin main < /dev/null
try_push main; check "pointer on origin" 0 ""
try_push fresh; check "new branch, published pointer" 0 ""

# --- empty platform/ ---
mv "$tmp/proj/platform" "$tmp/moved"; mkdir "$tmp/proj/platform"
try_commit emptyplatform; check "commit with an empty platform" 0 ""
try_push main; check "push with an empty platform, no pointer change" 0 ""
rmdir "$tmp/proj/platform"; mv "$tmp/moved" "$tmp/proj/platform"
third="$(platform_commit three)"
git -C "$tmp/work" push -q origin main < /dev/null
move_pointer "$third"
mv "$tmp/proj/platform" "$tmp/moved"; mkdir "$tmp/proj/platform"
try_push main; check "pointer change with an empty platform" 1 "platform/ is empty"
exit "$fail"
