#!/bin/sh
# Runs one case of the tests of ci/local.sh: on a small repository of its own, with stand-ins on the
# PATH for the programs that reach Docker, Windows and GitHub. Git reads the repository on GitHub
# from a directory instead. Each stand-in writes down how it was called, for the cases to check.
#
#   tests/ci/local_test.sh <case> <engine checkout> <work directory>
set -eu

case=$1
engine=$2
work=$3

fail() {
    echo "local_test: $*" >&2
    echo "--- the script printed:" >&2
    cat "$work/output" >&2 || true
    echo "--- the stand-ins were called:" >&2
    cat "$CALLS" >&2 || true
    exit 1
}

expect_call() { grep -Eq -- "$1" "$CALLS" || fail "nothing was called as: $1"; }
expect_no_call() { ! grep -Eq -- "$1" "$CALLS" || fail "something was called as: $1"; }
expect_output() { grep -Eq -- "$1" "$work/output" || fail "the script didn't print: $1"; }

# Runs the script with the arguments given, and sets `status` to its exit status.
run_local() {
    status=0
    "$work/checkout/ci/local.sh" "$@" > "$work/output" 2>&1 || status=$?
}

rm -rf "$work"
mkdir -p "$work/bin" "$work/linux" "$work/windows"
export CALLS="$work/calls"
: > "$CALLS"

# Presets that the stand-ins for Docker and Windows fail, and other faults, set by the cases.
export FAILING_PRESETS=""
export UNFIT_WINDOWS=""
export PULL_ERROR=""
export SIGNED_OUT=""
export FAILING_BOOTSTRAP=""
# A preset during which Docker or Windows itself breaks, and stays broken.
export BREAKING_PRESET=""
export BROKEN="$work/broken"

cat > "$work/bin/stand-in" << 'EOS'
#!/bin/sh
# Takes the place of a program, going by the name it is run under.
name=$(basename "$0")
echo "$name $*" >> "$CALLS"
if [ -e "$BROKEN" ]; then
    case $name in docker | pwsh.exe) exit 125 ;; esac
fi
# Passes as a preset would, or leaves what a failed one would in the build tree of the directory
# given, and fails.
run_preset() {
    if [ "$2" = "$BREAKING_PRESET" ]; then
        touch "$BROKEN"
        exit 125
    fi
    case " $FAILING_PRESETS " in
        *" $2 "*)
            mkdir -p "$1/build/$2/Testing/Temporary" "$1/build/$2/image-failures"
            echo "a test failed" > "$1/build/$2/Testing/Temporary/LastTest.log"
            echo "an image" > "$1/build/$2/image-failures/sky.png"
            exit 8
            ;;
    esac
    echo "100% tests passed out of 7"
}
for last in "$@"; do :; done
case "$name $*" in
    "docker image inspect"*) [ -z "$PULL_ERROR" ] || exit 1 ;;
    "docker pull"*)
        echo "Error response from daemon: $PULL_ERROR" >&2
        exit 1
        ;;
    "docker run"*--workflow*) run_preset "$WULFHILDE_CI_DIR/checkout" "$last" ;;
    "docker run"*bootstrap-vcpkg*) [ -z "$FAILING_BOOTSTRAP" ] || exit 1 ;;
    "git.exe clone"*) git clone --quiet "$4" "$5" ;;
    "git.exe -C"*) git -C "$2" checkout --quiet --detach "$last" ;;
    "pwsh.exe"*-Preset*) run_preset . "$last" ;;
    "pwsh.exe"*)
        if [ -n "$UNFIT_WINDOWS" ]; then
            echo "Windows is unfit" >&2
            exit 1
        fi
        ;;
    "gh auth status"*) [ -z "$SIGNED_OUT" ] || exit 1 ;;
    "gh api"*)
        # GitHub refuses a description of more than 140 characters.
        for argument in "$@"; do
            case $argument in
                description=*) [ "${#argument}" -le 152 ] || exit 1 ;;
            esac
        done
        ;;
    "wslpath"*) echo 'W:\ci' ;;
esac
EOS
chmod +x "$work/bin/stand-in"
for name in docker gh git.exe pwsh.exe wslpath; do
    ln -s stand-in "$work/bin/$name"
done
export PATH="$work/bin:$PATH"

# Git takes what it would fetch from GitHub from $work/github, and reads no settings of the user's.
export GIT_CONFIG_GLOBAL="$work/gitconfig" GIT_CONFIG_NOSYSTEM=1
cat > "$GIT_CONFIG_GLOBAL" << EOC
[user]
    name = Test
    email = test@example.com
[init]
    defaultBranch = develop
[url "$work/github/"]
    insteadOf = https://github.com/
EOC

git init --quiet --bare "$work/github/microsoft/vcpkg"
git init --quiet "$work/vcpkg"
git -C "$work/vcpkg" commit --quiet --allow-empty --message "A baseline"
git -C "$work/vcpkg" push --quiet "$work/github/microsoft/vcpkg" develop
baseline=$(git -C "$work/vcpkg" rev-parse HEAD)

git init --quiet --bare "$work/github/takumu-dev/wulfhilde"
git init --quiet "$work/checkout"
mkdir -p "$work/checkout/ci/linux"
cp "$engine/CMakePresets.json" "$work/checkout/"
cp "$engine/ci/local.sh" "$engine/ci/image-tag.sh" "$engine/ci/gather-logs.sh" "$work/checkout/ci/"
echo "FROM scratch" > "$work/checkout/ci/linux/Dockerfile"
echo "{ \"builtin-baseline\": \"$baseline\" }" > "$work/checkout/vcpkg.json"
echo "/build/" > "$work/checkout/.gitignore"
git -C "$work/checkout" add .
git -C "$work/checkout" commit --quiet --message "A commit"
git -C "$work/checkout" push --quiet "$work/github/takumu-dev/wulfhilde" develop
commit=$(git -C "$work/checkout" rev-parse HEAD)

# The names of the workflow presets, in alphabetical order.
workflow_presets() {
    sed -n '/"workflowPresets"/,$s/^      "name": "\(.*\)",$/\1/p' "$engine/CMakePresets.json" | sort
}

export WULFHILDE_CI_DIR="$work/linux" WULFHILDE_CI_WINDOWS_DIR="$work/windows"

case $case in
    all_pass)
        run_local
        [ "$status" -eq 0 ] || fail "it exited with $status"
        sed -n 's/^docker run .*--preset //p; s/^pwsh.exe .*-Preset //p' "$CALLS" | sort > "$work/ran"
        workflow_presets > "$work/expected"
        [ -s "$work/expected" ] || fail "CMakePresets.json holds no workflow presets"
        diff "$work/expected" "$work/ran" >&2 || fail "it didn't run each workflow preset once"
        expect_output "^gcc-release: passed, 7 tests, in "
        expect_call "^gh api .*statuses/$commit .*state=success .*context=ci/local"
        expect_no_call "state=failure"
        ;;
    some_fail)
        FAILING_PRESETS="lint msvc-asan"
        run_local
        [ "$status" -eq 1 ] || fail "it exited with $status"
        expect_output "^lint: FAILED"
        expect_output "^gcc-release: passed"
        expect_output "^msvc-asan: FAILED"
        expect_output "^msvc-noexcept: passed"
        expect_call "^gh api .*statuses/$commit .*state=failure .*context=ci/local .*=2 of 13 presets failed"
        expect_no_call "state=success"
        ;;
    all_fail)
        FAILING_PRESETS=$(workflow_presets | tr '\n' ' ')
        run_local
        [ "$status" -eq 1 ] || fail "it exited with $status"
        expect_call "^gh api .*statuses/$commit .*state=failure"
        ;;
    some_presets)
        run_local lint msvc-debug
        [ "$status" -eq 0 ] || fail "it exited with $status"
        expect_call "^docker run .*--preset lint\$"
        expect_call "^pwsh.exe .*-Preset msvc-debug\$"
        expect_no_call "--preset gcc-debug|-Preset msvc-asan"
        expect_no_call "^gh"
        ;;
    unknown_preset)
        run_local lnit
        [ "$status" -eq 2 ] || fail "it exited with $status"
        expect_output "no preset.* lnit"
        expect_no_call .
        ;;
    uncommitted_changes)
        echo "FROM ubuntu" > "$work/checkout/ci/linux/Dockerfile"
        run_local
        [ "$status" -eq 2 ] || fail "it exited with $status"
        expect_output "uncommitted changes"
        expect_no_call .
        ;;
    unpushed_commit)
        # As a fork's commit is, this one is on GitHub, but not on a branch.
        git -C "$work/checkout" commit --quiet --allow-empty --message "A stranger's commit"
        git -C "$work/checkout" push --quiet "$work/github/takumu-dev/wulfhilde" HEAD:refs/pull/1/head
        run_local
        [ "$status" -eq 2 ] || fail "it exited with $status"
        expect_output "no branch"
        expect_no_call "^(docker|pwsh.exe|gh api)"
        ;;
    second_run)
        mkdir -p "$WULFHILDE_CI_DIR"
        exec 8> "$WULFHILDE_CI_DIR/lock"
        flock 8
        run_local
        [ "$status" -eq 2 ] || fail "it exited with $status"
        expect_output "another run"
        expect_no_call "^(docker|pwsh.exe|gh api)"
        ;;
    signed_out)
        SIGNED_OUT=1
        run_local
        [ "$status" -eq 2 ] || fail "it exited with $status"
        expect_output "signed in"
        expect_no_call "^(docker|pwsh.exe|gh api)"
        ;;
    unfit_windows)
        # What makes Windows unfit, administrator rights among them, is for ci/windows/local.ps1 to
        # find. It is found before anything is built, the image included.
        UNFIT_WINDOWS=1
        PULL_ERROR="manifest unknown"
        run_local
        [ "$status" -eq 2 ] || fail "it exited with $status"
        expect_output "Windows is unfit"
        expect_no_call "--workflow|^docker build|^gh api"
        ;;
    docker_breaks)
        BREAKING_PRESET=clang-debug
        run_local
        [ "$status" -eq 2 ] || fail "it exited with $status"
        expect_call "--preset clang-debug\$"
        expect_no_call "^gh api"
        ;;
    windows_breaks)
        BREAKING_PRESET=msvc-release
        run_local
        [ "$status" -eq 2 ] || fail "it exited with $status"
        expect_call "-Preset msvc-release\$"
        expect_no_call "^gh api"
        ;;
    failed_logs)
        FAILING_PRESETS="gcc-release msvc-debug"
        run_local
        set -- "$work/linux/logs/$commit"/*
        [ $# -eq 1 ] || fail "it kept $# sets of logs"
        for file in gcc-release.log gcc-release/build/gcc-release/image-failures/sky.png \
            gcc-release/build/gcc-release/Testing/Temporary/LastTest.log lint.log \
            msvc-debug/build/msvc-debug/Testing/Temporary/LastTest.log; do
            [ -e "$1/$file" ] || fail "it kept no $file"
        done
        [ ! -e "$1/lint" ] || fail "it kept the build logs of a preset that passed"

        # A failure that doesn't come back is the one whose logs are needed most.
        FAILING_PRESETS=""
        sleep 1
        run_local
        [ -e "$1/gcc-release/build/gcc-release/image-failures/sky.png" ] ||
            fail "a later run of the same commit removed the logs of an earlier one"
        ;;
    missing_image)
        PULL_ERROR="ghcr.io/takumu-dev/wulfhilde-ci:0: not found"
        run_local lint
        [ "$status" -eq 0 ] || fail "it exited with $status"
        expect_call "^docker build "
        expect_no_call "^docker push"
        expect_output "docker push"
        ;;
    unreachable_image)
        # Building it here would make a second image under a tag that may be published already.
        PULL_ERROR="net/http: TLS handshake timeout"
        run_local lint
        [ "$status" -eq 2 ] || fail "it exited with $status"
        expect_output "TLS handshake timeout"
        expect_no_call "^docker build|--workflow"
        ;;
    failed_bootstrap)
        # An old vcpkg program stands beside a checkout that is at the baseline already.
        run_local lint
        : > "$CALLS"
        git -C "$work/vcpkg" commit --quiet --allow-empty --message "A newer baseline"
        git -C "$work/vcpkg" push --quiet "$work/github/microsoft/vcpkg" develop
        echo "{ \"builtin-baseline\": \"$(git -C "$work/vcpkg" rev-parse HEAD)\" }" > "$work/checkout/vcpkg.json"
        git -C "$work/checkout" commit --quiet --all --message "Take a newer baseline"
        git -C "$work/checkout" push --quiet "$work/github/takumu-dev/wulfhilde" develop
        touch "$work/linux/vcpkg/vcpkg" && chmod +x "$work/linux/vcpkg/vcpkg"
        FAILING_BOOTSTRAP=1
        run_local lint
        [ "$status" -eq 2 ] || fail "it exited with $status"
        FAILING_BOOTSTRAP=""
        : > "$CALLS"
        run_local lint
        expect_call "bootstrap-vcpkg.sh"
        ;;
    *)
        echo "local_test: no case is named $case" >&2
        exit 2
        ;;
esac
