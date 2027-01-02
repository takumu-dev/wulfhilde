#!/bin/sh
# Runs CI on one Windows PC: builds and tests every workflow preset of the commit this checkout is
# at, one after another, then sets the commit's status `ci/local` on GitHub, which develop and main
# require. It runs in WSL. The Linux presets run under Docker in the image built from ci/linux/, and
# the MSVC presets on Windows, through ci/windows/local.ps1.
#
#   ci/local.sh                    runs every preset, and sets the status
#   ci/local.sh lint msvc-asan     runs only these, and sets no status
#
# It exits with 0 when every preset passed, 1 when one failed, and 2 when it couldn't run them, and
# then it sets no status. Its directories are:
#
#   WULFHILDE_CI_DIR           in WSL's own file system, ~/wulfhilde by default: vcpkg, its binary
#                              cache, the clone under test, and logs/<commit>/<start of the run>/
#   WULFHILDE_CI_WINDOWS_DIR   on a Windows drive, /mnt/d/wulfhilde by default: the same for
#                              Windows, and the tools it needs
#
# The MSVC presets' tests open windows, and choose their Vulkan driver through the environment,
# which the Vulkan loader ignores in a process with administrator rights. So the script must be
# started from a desktop session with normal rights, and not over SSH.
set -eu

repository=takumu-dev/wulfhilde
url=https://github.com/$repository
msvc_version=14.52
linux_presets="lint tidy gcc-debug gcc-release clang-debug clang-release libcxx-debug libcxx-release sanitize"
windows_presets="msvc-debug msvc-release msvc-asan msvc-noexcept"

dir=${WULFHILDE_CI_DIR:-$HOME/wulfhilde}
windows_dir=${WULFHILDE_CI_WINDOWS_DIR:-/mnt/d/wulfhilde}

# Whatever ends the script early, a command that fails included, is no verdict on the commit.
outcome=2
trap 'exit $outcome' EXIT

stop() {
    echo "local: $*" >&2
    exit 2
}

# Whether the list given first holds the preset given second.
holds() {
    case " $1 " in *" $2 "*) return 0 ;; *) return 1 ;; esac
}

# --- What to run ---

presets=$*
for preset in $presets; do
    holds "$linux_presets $windows_presets" "$preset" ||
        stop "there is no preset named $preset; there are $linux_presets $windows_presets"
done
full=false
if [ -z "$presets" ]; then
    full=true
    presets="$linux_presets $windows_presets"
fi

root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
if [ -n "$(git -C "$root" status --porcelain)" ]; then
    stop "the checkout has uncommitted changes, which the commit under test wouldn't hold"
fi
commit=$(git -C "$root" rev-parse HEAD)

# A commit of a fork's pull request is on GitHub too, but on no branch of this repository. Running
# one would let a stranger's code loose on this machine, so read it first, then push it to a branch.
git -C "$root" fetch --quiet --prune "$url" '+refs/heads/*:refs/ci/heads/*' ||
    stop "the branches on GitHub can't be read"
if [ -z "$(git -C "$root" for-each-ref --contains "$commit" refs/ci/heads)" ]; then
    stop "no branch of $repository on GitHub holds $commit; push it first"
fi

# --- The machine ---

mkdir -p "$dir/vcpkg-cache" "$windows_dir"
exec 9> "$dir/lock"
flock --nonblock 9 || stop "another run is going"

if $full; then
    gh auth status > /dev/null 2>&1 || stop "gh isn't signed in to GitHub, so it can't set the status"
fi

logs=$dir/logs/$commit/$(date +%Y%m%dT%H%M%S)
mkdir -p "$logs"

# Runs a program of the image as the user, with the clone at /engine. Docker isn't rootless, and as
# root it would leave root's files behind.
in_image() {
    docker run --rm --init --network host --user "$(id -u):$(id -g)" --env HOME=/tmp \
        --env VCPKG_ROOT=/opt/vcpkg --env VCPKG_DEFAULT_BINARY_CACHE=/opt/vcpkg-cache \
        --volume "$dir/checkout:/engine" --volume "$dir/vcpkg:/opt/vcpkg" \
        --volume "$dir/vcpkg-cache:/opt/vcpkg-cache" --workdir /engine "$image" "$@" < /dev/null
}

# Runs ci/windows/local.ps1 of the clone on Windows, in that clone. With no preset, that sets
# Windows up, or checks it again once it is.
on_windows() (
    cd "$windows_dir/checkout"
    pwsh.exe -NoProfile -ExecutionPolicy Bypass -File ci/windows/local.ps1 \
        -Directory "$(wslpath -w "$windows_dir")" -MsvcVersion "$msvc_version" "$@" < /dev/null
)

set_up_linux() {
    image=ghcr.io/$repository-ci:$("$root/ci/image-tag.sh")
    if ! docker image inspect "$image" > /dev/null 2>&1 && ! pulled=$(docker pull "$image" 2>&1); then
        # Only a tag that doesn't exist is built here. After any other failure, such as a timeout,
        # the tag may be published, and a tag names one image for good.
        case $pulled in
            *"manifest unknown"* | *": not found"*) ;;
            *) stop "$image couldn't be pulled: $pulled" ;;
        esac
        echo "local: building $image, which isn't published"
        docker build --tag "$image" "$root/ci/linux" > "$logs/image.log" 2>&1 ||
            stop "the image failed to build; see $logs/image.log"
        echo "local: to publish the image, run: docker push $image"
    fi

    rm -rf "$dir/checkout"
    git clone --quiet --no-checkout "$url" "$dir/checkout"
    git -C "$dir/checkout" checkout --quiet --detach "$commit"

    # vcpkg reads the ports at the versions the manifest names from the registry's history, so a
    # shallow clone won't do. A blobless one fetches only the files vcpkg reads.
    baseline=$(sed -n 's/.*"builtin-baseline": *"\([0-9a-f]*\)".*/\1/p' "$dir/checkout/vcpkg.json")
    if [ ! -d "$dir/vcpkg/.git" ]; then
        git clone --quiet --filter=blob:none --no-checkout https://github.com/microsoft/vcpkg "$dir/vcpkg"
    fi
    if [ "$(git -C "$dir/vcpkg" rev-parse HEAD)" != "$baseline" ] || [ ! -x "$dir/vcpkg/vcpkg" ]; then
        # Gone first, so that a bootstrap that fails isn't taken for done by the next run.
        rm -f "$dir/vcpkg/vcpkg"
        git -C "$dir/vcpkg" fetch --quiet origin
        git -C "$dir/vcpkg" checkout --quiet "$baseline"
        in_image /opt/vcpkg/bootstrap-vcpkg.sh -disableMetrics
    fi
}

set_up_windows() {
    rm -rf "$windows_dir/checkout"
    (
        cd "$windows_dir"
        git.exe clone --quiet --no-checkout "$url" checkout < /dev/null
        git.exe -C checkout checkout --quiet --detach "$commit" < /dev/null
    )
    on_windows
}

linux=false
windows=false
for preset in $presets; do
    if holds "$linux_presets" "$preset"; then linux=true; else windows=true; fi
done
# Windows first, since it is the quicker to refuse.
if $windows; then
    set_up_windows
fi
if $linux; then
    set_up_linux
fi

# --- The presets ---

# Keeps the logs a failed preset left in the clone it ran in.
keep_logs() {
    (cd "$2" && VCPKG_ROOT=$3 "$root/ci/gather-logs.sh" "$logs/$1")
}

echo "local: testing $commit"
failed=
for preset in $presets; do
    started=$(date +%s)
    passed=true
    if holds "$linux_presets" "$preset"; then
        clone=$dir/checkout
        vcpkg=$dir/vcpkg
        in_image cmake --workflow --preset "$preset" > "$logs/$preset.log" 2>&1 || passed=false
    else
        clone=$windows_dir/checkout
        vcpkg=$windows_dir/vcpkg
        on_windows -Preset "$preset" > "$logs/$preset.log" 2>&1 || passed=false
    fi
    minutes=$((($(date +%s) - started + 30) / 60))
    if $passed; then
        tests=$(grep -Eo 'tests passed.* out of [0-9]+' "$logs/$preset.log" | grep -Eo '[0-9]+$' || true)
        echo "$preset: passed${tests:+, $tests tests}, in $minutes min"
    else
        keep_logs "$preset" "$clone" "$vcpkg"
        # The preset may have failed for a fault in the machine, which says nothing of the commit.
        if holds "$linux_presets" "$preset"; then
            in_image true || stop "Docker broke during $preset; see $logs/$preset.log"
        else
            on_windows > "$logs/windows.log" 2>&1 ||
                stop "Windows broke during $preset; see $logs/$preset.log and $logs/windows.log"
        fi
        failed="$failed $preset"
        echo "$preset: FAILED, in $minutes min; see $logs/$preset.log"
    fi
    rm -rf "${clone:?}/build/$preset"
done

# --- The status ---

if $full; then
    if [ -z "$failed" ]; then
        state=success
        description="Every preset passed"
    else
        state=failure
        # Not their names, which together are longer than GitHub lets a description be.
        description="$(echo "$failed" | wc -w) of $(echo "$presets" | wc -w) presets failed"
    fi
    attempts=0
    until gh api --silent --method POST "repos/$repository/statuses/$commit" \
        --raw-field state="$state" --raw-field context=ci/local \
        --raw-field description="$description"; do
        attempts=$((attempts + 1))
        [ "$attempts" -lt 10 ] || stop "GitHub didn't take the status"
        sleep 30
    done
    echo "local: ci/local is $state for $commit"
fi
if [ -z "$failed" ]; then
    outcome=0
else
    outcome=1
fi
