# The script that runs CI, run on a repository of its own, with stand-ins for Docker, Windows and
# GitHub. It runs in WSL, so it is tested on Linux.
if(NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    return()
endif()

# Adds a test that runs one case of local_test.sh.
function(wulfhilde_add_local_ci_test case name)
    set(test_name "build: ${name}")
    add_test(NAME "${test_name}"
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/local_test.sh" ${case}
            "${PROJECT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/${case}"
    )
    set_tests_properties("${test_name}" PROPERTIES LABELS unit)
endfunction()

wulfhilde_add_local_ci_test(all_pass "local CI turns its status green once every workflow preset has passed")
wulfhilde_add_local_ci_test(some_fail "local CI runs every preset though some fail, and turns its status red")
wulfhilde_add_local_ci_test(all_fail "local CI turns its status red when every preset fails")
wulfhilde_add_local_ci_test(some_presets "local CI sets no status when it runs only some presets")
wulfhilde_add_local_ci_test(unknown_preset "local CI refuses a preset it doesn't know")
wulfhilde_add_local_ci_test(uncommitted_changes "local CI refuses a checkout with uncommitted changes")
wulfhilde_add_local_ci_test(unpushed_commit "local CI refuses a commit that no branch on GitHub holds")
wulfhilde_add_local_ci_test(second_run "local CI refuses to run beside another run")
wulfhilde_add_local_ci_test(signed_out "local CI refuses a full run while gh is signed out")
wulfhilde_add_local_ci_test(unfit_windows "local CI builds nothing when Windows isn't fit to run it")
wulfhilde_add_local_ci_test(docker_breaks "local CI sets no status when Docker breaks during a run")
wulfhilde_add_local_ci_test(windows_breaks "local CI sets no status when Windows breaks during a run")
wulfhilde_add_local_ci_test(failed_logs "local CI keeps the logs and images of a preset that failed")
wulfhilde_add_local_ci_test(missing_image "local CI builds an image that exists nowhere, and doesn't push it")
wulfhilde_add_local_ci_test(unreachable_image "local CI stops when it can't tell whether the image is published")
wulfhilde_add_local_ci_test(failed_bootstrap "local CI bootstraps vcpkg again after a bootstrap that failed")
