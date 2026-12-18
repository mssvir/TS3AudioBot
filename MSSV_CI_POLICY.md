# MSSV CI execution policy

MSSV build and test jobs for this fork are executed exclusively through an authorized self-hosted runner, managed outside this public source repository. GitHub-hosted CI is not used.

Do not register a production or privileged runner with this public repository or execute arbitrary external pull-request code on one. Trusted source revisions must be pinned and validated in a resource-bounded, isolated test environment; runner routing and internal host details remain private.

## Build and test execution

Submit isolated builds pinned to an exact source commit. Follow each authorized Actions run to its outcome, verify the source and artifacts, and continue with the authorized work. Use focused log excerpts and concise progress updates. The owner does not need to confirm continuation after a routine build or test.

Keep live tests within the approved endpoint and workflow boundaries. A successful isolated build does not verify a live session, channel membership, or audio reception.

## Native test commands

Use the authorized runner for these commands.
```sh
cmake -S native -B build/native -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMSSV_ENABLE_SANITIZERS=ON
cmake --build build/native --parallel 2
ctest --test-dir build/native --output-on-failure
```

The managed .NET build/test contract remains in the solution and its tests. The native integration, FFmpeg and resource baseline targets remain in CMake. No production service changes are authorized by test success alone.

This policy also applies to the separate production-compatible line. Historical hosted build/release workflows are retained in Git history, not executable branch workflow files. No binary or deployment change accompanies this policy update.
