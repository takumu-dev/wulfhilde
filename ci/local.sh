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
#                              cache, the clone under test, and logs/<commit>/
#   WULFHILDE_CI_WINDOWS_DIR   on a Windows drive, /mnt/w/wulfhilde by default: the same for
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
windows_dir=${WULFHILDE_CI_WINDOWS_DIR:-/mnt/w/wulfhilde}

# Whatever ends the script early, a command that fails included, is no verdict on the commit.
outcome=2
trap 'exit $outcome' EXIT

stop() {
    echo "local: $*" >&2
    exit 2
}

# --- What to run ---

presets=$*
for preset in $presets; do
    case " $linux_presets $windows_presets " in
        *" $preset "*) ;;
        *) stop "there is no preset named $preset; there are $linux_presets $windows_presets" ;;
    esac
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

logs=$dir/logs/$commit
mkdir -p "$logs"

# Runs a program of the image as the user, with the clone at /engine. Docker isn't rootless, and as
# root it would leave root's files behind.
in_image() {
    docker run --rm --init --network host --user "$(id -u):$(id -g)" --env HOME=/tmp \
        --env VCPKG_ROOT=/opt/vcpkg --env VCPKG_DEFAULT_BINARY_CACHE=/opt/vcpkg-cache \
        --volume "$dir/checkout:/engine" --volume "$dir/vcpkg:/opt/vcpkg" \
        --volume "$dir/vcpkg-cache:/opt/vcpkg-cache" --workdir /engine "$image" "$@" < /dev/null
}

# Runs ci/windows/local.ps1 of the clone on Windows, in that clone.
on_windows() (
    cd "$windows_dir/checkout"
    pwsh.exe -NoProfile -ExecutionPolicy Bypass -File ci/windows/local.ps1 \
        -Directory "$(wslpath -w "$windows_dir")" -MsvcVersion "$msvc_version" "$@" < /dev/null
)

set_up_linux() {
    image=ghcr.io/$repository-ci:$("$root/ci/image-tag.sh")
    if ! docker image inspect "$image" > /dev/null 2>&1 && ! docker pull --quiet "$image"; then
        echo "local: building $image, which couldn't be pulled"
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

needs() {
    for preset in $presets; do
        case " $1 " in *" $preset "*) return 0 ;; esac
    done
    return 1
}
if needs "$linux_presets"; then
    set_up_linux
fi
if needs "$windows_presets"; then
    set_up_windows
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
    rm -rf "${logs:?}/$preset"
    status=0
    case " $linux_presets " in
        *" $preset "*)
            clone=$dir/checkout
            vcpkg=$dir/vcpkg
            in_image cmake --workflow --preset "$preset" > "$logs/$preset.log" 2>&1 || status=$?
            # Docker's own failures, as opposed to the preset's.
            case $status in 125 | 126 | 127) stop "Docker couldn't run $preset; see $logs/$preset.log" ;; esac
            ;;
        *)
            clone=$windows_dir/checkout
            vcpkg=$windows_dir/vcpkg
            on_windows -Preset "$preset" > "$logs/$preset.log" 2>&1 || status=$?
            ;;
    esac
    minutes=$((($(date +%s) - started + 30) / 60))
    if [ "$status" -eq 0 ]; then
        tests=$(grep -Eo 'tests passed.* out of [0-9]+' "$logs/$preset.log" | grep -Eo '[0-9]+$' || true)
        echo "$preset: passed${tests:+, $tests tests}, in $minutes min"
    else
        failed="$failed $preset"
        keep_logs "$preset" "$clone" "$vcpkg"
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
        description="Failed:$failed"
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
