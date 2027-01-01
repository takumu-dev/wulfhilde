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
export MISSING_IMAGE=""

cat > "$work/bin/stand-in" << 'EOS'
#!/bin/sh
# Takes the place of a program, going by the name it is run under.
name=$(basename "$0")
echo "$name $*" >> "$CALLS"
# Leaves what a failed preset would in the build tree of the directory given, and fails.
run_preset() {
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
    "docker image inspect"* | "docker pull"* | "docker manifest inspect"*)
        if [ -n "$MISSING_IMAGE" ]; then
            echo "manifest unknown" >&2
            exit 1
        fi
        ;;
    "docker run"*--workflow*) run_preset "$WULFHILDE_CI_DIR/checkout" "$last" ;;
    "git.exe clone"*) git clone --quiet "$4" "$5" ;;
    "git.exe -C"*) git -C "$2" checkout --quiet --detach "$last" ;;
    "pwsh.exe"*-Preset*) run_preset . "$last" ;;
    "pwsh.exe"*)
        if [ -n "$UNFIT_WINDOWS" ]; then
            echo "this process has administrator rights" >&2
            exit 1
        fi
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
cp "$engine/ci/local.sh" "$engine/ci/image-tag.sh" "$engine/ci/gather-logs.sh" "$work/checkout/ci/"
echo "FROM scratch" > "$work/checkout/ci/linux/Dockerfile"
echo "{ \"builtin-baseline\": \"$baseline\" }" > "$work/checkout/vcpkg.json"
echo "/build/" > "$work/checkout/.gitignore"
git -C "$work/checkout" add .
git -C "$work/checkout" commit --quiet --message "A commit"
git -C "$work/checkout" push --quiet "$work/github/takumu-dev/wulfhilde" develop
commit=$(git -C "$work/checkout" rev-parse HEAD)

export WULFHILDE_CI_DIR="$work/linux" WULFHILDE_CI_WINDOWS_DIR="$work/windows"

case $case in
    all_pass)
        run_local
        [ "$status" -eq 0 ] || fail "it exited with $status"
        for preset in gcc-debug gcc-release clang-debug clang-release libcxx-debug libcxx-release \
            sanitize tidy lint; do
            expect_call "^docker run .*--preset $preset\$"
        done
        for preset in msvc-debug msvc-release msvc-asan msvc-noexcept; do
            expect_call "^pwsh.exe .*-Preset $preset\$"
        done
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
        expect_call "^gh api .*statuses/$commit .*state=failure .*context=ci/local .*lint.*msvc-asan"
        expect_no_call "state=success"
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
    broken_machine)
        UNFIT_WINDOWS=1
        run_local
        [ "$status" -eq 2 ] || fail "it exited with $status"
        expect_output "administrator rights"
        expect_no_call "--workflow|^gh api"
        ;;
    failed_logs)
        FAILING_PRESETS="gcc-release msvc-debug"
        run_local
        logs="$work/linux/logs/$commit"
        for file in gcc-release.log gcc-release/build/gcc-release/image-failures/sky.png \
            gcc-release/build/gcc-release/Testing/Temporary/LastTest.log lint.log \
            msvc-debug/build/msvc-debug/Testing/Temporary/LastTest.log; do
            [ -e "$logs/$file" ] || fail "it kept no $file"
        done
        [ ! -e "$logs/lint" ] || fail "it kept the build logs of a preset that passed"
        ;;
    missing_image)
        MISSING_IMAGE=1
        run_local lint
        [ "$status" -eq 0 ] || fail "it exited with $status"
        expect_call "^docker build "
        expect_no_call "^docker push"
        expect_output "docker push"
        ;;
    *)
        echo "local_test: no case is named $case" >&2
        exit 2
        ;;
esac
