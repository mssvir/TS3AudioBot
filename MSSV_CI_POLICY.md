# MSSV CI execution policy

MSSV build and test jobs for this fork are executed exclusively through an authorized self-hosted runner, managed outside this public source repository. GitHub-hosted CI is not used.

Do not register a production or privileged runner with this public repository or execute arbitrary external pull-request code on one. Trusted source revisions must be pinned and validated in a resource-bounded, isolated test environment; runner routing and internal host details remain private.

## Compile handoff

Submit one isolated build pinned to the exact source commit, then end the turn and report the source commit and build request. Leave the run for the project owner to monitor. Do not poll the new run, read its result, start a retry, or start a live test on the same turn. Resume only when the owner explicitly asks to continue after that Actions run. Once resumed, inspect the exact run and its logs before doing further work.

This handoff applies to regular builds, diagnostic builds, and builds requested after a failed test. A completed Actions run does not authorize an automatic follow-up.

## Native test commands

Use the authorized runner for these commands.
```sh
cmake -S native -B build/native -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMSSV_ENABLE_SANITIZERS=ON
cmake --build build/native --parallel 2
ctest --test-dir build/native --output-on-failure
```

The managed .NET build/test contract remains in the solution and its tests. The native integration, FFmpeg and resource baseline targets remain in CMake. No production service changes are authorized by test success alone.

This policy also applies to the separate production-compatible line. Historical hosted build/release workflows are retained in Git history, not executable branch workflow files. No binary or deployment change accompanies this policy update.
