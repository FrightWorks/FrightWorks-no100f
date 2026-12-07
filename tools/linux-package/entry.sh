#!/usr/bin/env bash
# Runs inside the container (tools/package-linux-docker.ps1 starts it). The source is a clone, kept in the /work volume with
# the toolchain and build folders, of the repository mounted read-only at /host-git, checked out at exactly the commit the
# caller names: the package is built from committed state, never from a working copy.
#   entry.sh [--shell | --run '<command>'] [package-linux.sh arguments]
# Environment: HOST_SHA (commit), HOST_BRANCH (its branch name, or empty when detached), FRIGHTWORKS_JOBS (optional).
# Mounts: /host-git (the repository's .git, read only), /ro/Disc, /ro/game (read only, from the main
# checkout), /out (the feed folder).
set -euo pipefail

src=/work/src
mkdir -p /work
[[ -n "${HOST_SHA:-}" ]] || { echo "HOST_SHA is not set." >&2; exit 2; }

if [[ ! -d "$src/.git" ]]; then
    git clone --quiet --no-checkout --no-hardlinks /host-git "$src"
fi
cd "$src"
git tag -l | xargs -r git tag -d >/dev/null  # tags come from the host only (a test tag there must not outlive it here)
# Not the submodule's commits too: the launcher block below gets the one it needs (from a host copy, else GitHub).
git fetch --quiet --force --no-tags --recurse-submodules=no /host-git '+refs/heads/*:refs/remotes/host/*' '+refs/tags/*:refs/tags/*'
if [[ -n "${HOST_BRANCH:-}" ]]; then
    git checkout --quiet --force -B "$HOST_BRANCH" "$HOST_SHA"
else
    git checkout --quiet --force --detach "$HOST_SHA"
fi
git submodule status >/dev/null 2>&1 || true
# launcher/ is a submodule (FrightWorks-launcher): its commit comes from the host's own copy of it, read only, so a launcher
# commit not pushed yet builds too: /host-git/modules/launcher in the main checkout, /host-git/worktrees/<name>/modules/
# launcher in a git worktree. GitHub (.gitmodules) only when no host copy has it.
# A host copy's core.worktree is a Windows-relative path that doesn't exist here, so upload-pack runs with a work tree
# that does (else "cannot chdir"). Its origin may be a host path too: GitHub is always named by its .gitmodules URL.
if git ls-tree HEAD launcher | grep -q '^160000 '; then
    want="$(git rev-parse HEAD:launcher)"
    github="$(git config -f .gitmodules submodule.launcher.url)"
    pack=(--upload-pack='env GIT_WORK_TREE=/tmp git upload-pack')
    hosts=()
    for d in /host-git/modules/launcher /host-git/worktrees/*/modules/launcher; do [[ -d "$d" ]] && hosts+=("$d"); done
    if [[ ! -e launcher/.git ]]; then
        rm -rf launcher  # build output left from a commit before the submodule (this volume's own files)
        [[ ${#hosts[@]} -gt 0 ]] && git config submodule.launcher.url "${hosts[0]}"
        git -c protocol.file.allow=always submodule update --quiet --init launcher 2>/dev/null || true
    fi
    if [[ ! -e launcher/.git ]]; then  # GitHub
        git config submodule.launcher.url "$github"
        git submodule update --quiet --init launcher
    fi
    for d in "${hosts[@]}"; do
        git -C launcher cat-file -e "$want^{commit}" 2>/dev/null && break
        git -C launcher fetch --quiet --force --no-recurse-submodules "${pack[@]}" "$d" \
            '+refs/heads/*:refs/remotes/host/*' '+refs/remotes/*:refs/remotes/host-remotes/*' || true
    done
    git -C launcher cat-file -e "$want^{commit}" 2>/dev/null || git -C launcher fetch --quiet --no-recurse-submodules "$github" "$want" || true
    git -C launcher checkout --quiet --force --detach "$want" ||
        { echo "The launcher commit $want isn't in the host's launcher/ submodule or on GitHub." >&2; exit 2; }
fi
echo "Building commit $(git rev-parse --short=12 HEAD) ($(git log -1 --format=%s)), branch ${HOST_BRANCH:-detached}"
echo "Tags on it: $(git tag --points-at HEAD | tr '\n' ' ')"

# The user's disc and the game's main.dol come from the main checkout, mounted read only. No HD pack: no build ships one
# (2026-11-24).
# The folders the build writes (toolchain, Play, wiicompiled/generated and native-build-linux, dist) are this volume's own.
# Without a game mount main.dol is taken from the disc.
[[ -e /ro/Disc/DATA/sys/boot.bin ]] || { echo "/ro/Disc/DATA is not mounted." >&2; exit 2; }
ln -sfn /ro/Disc "$src/Disc"
[[ -L "$src/game" ]] && rm "$src/game"
if [[ -e /ro/game ]]; then ln -sfn /ro/game "$src/game"; else mkdir -p "$src/game"; fi

if [[ -z "${FRIGHTWORKS_JOBS:-}" ]]; then
    # About 1.5 GB of RAM per job for the compiler, at most one per core, at most 16.
    mem_gb=$(awk '/MemTotal/ {printf "%d", $2 / 1048576}' /proc/meminfo)
    jobs=$(( mem_gb * 2 / 3 )); (( jobs < 1 )) && jobs=1
    cores=$(nproc); (( jobs > cores )) && jobs=$cores
    (( jobs > 16 )) && jobs=16
    export FRIGHTWORKS_JOBS=$jobs
fi
echo "Jobs: $FRIGHTWORKS_JOBS"

if [[ "${1:-}" == "--shell" ]]; then
    shift
    exec bash "$@"
fi
if [[ "${1:-}" == "--run" ]]; then  # --run '<command>': a command in the clone, for checks (package-linux-docker.ps1 -Run)
    exec bash -c "${2:?--run needs a command}"
fi
exec tools/package-linux.sh --build --feed /out "$@"
