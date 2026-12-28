# MSSV branch lifecycle and parallel development policy

Owner directive, 2026-12-14. Applies to this TS3AudioBot repository.

- Keep only the default branch, explicitly required compatibility/maintenance baselines, and branches with active, bounded work.
- Delete completed topic branches immediately after successful merge (including squash merges), after verifying the exact current head matches the merged PR head, its destination retains the changes, and no open PR, release/deployment pin, or active dependency needs the branch name. Do not rely on commit ancestry alone for squash merges.
- Review branch inventory before starting new work and after each integration. Never delete unmerged unique work, a live compatibility baseline, a protected branch, or a branch with changed head without reconciling its contents. Retain required revision pins in Git history or immutable release records rather than keeping obsolete branches.
- Enable the repository setting "Automatically delete head branches" when supported. Confirm actual deletion by re-listing refs. If a connector lacks delete-ref or settings permissions, report that limitation rather than claiming deletion or overwriting refs.
- Develop independent tasks concurrently; serialize only dependent changes, shared mutable resources, or jobs whose aggregate limits would interfere with production. Reuse verified evidence for unchanged blobs. All build/test execution for this fork uses only the authorized self-hosted runner, with production isolation and resource bounds.
- Prefer one active integration branch for related work, with separate independent branches only when necessary. Remove temporary branches after integration; do not keep empty, completed, or redundant branches.

## Initial cleanup audit — 2026-12-14

Inventory: 20 branches; 16 topic heads match merged PRs and are not open-PR heads/bases or protected refs. 14 merged into master; 2 merged into the separate production compatibility baseline. Before deletion, check current refs and deployment branch-name dependencies. These are candidates, not a claim of deletion.

| Branch | Exact head | Merged PR | Destination |
| --- | --- | --- | --- |
| `mssv/bounded-stderr-v1-20261016` | `9cde68a7baa4fd8e024fc253c2336cf1593067ba` | #13 | `master` |
| `mssv/ffmpeg-integration-resource-v1-20261016` | `421e4c2f47a1de1c7b3b97e49dfc97f3fb800e80` | #16 | `master` |
| `mssv/legacy-build-tools-pin-20261016` | `a99a1ecbd0549f566285e1ad466d7d49a50f57dd` | #10 | `master` |
| `mssv/linux-process-backend-v1-20261016` | `932063be240931a5807396e8e181d153c7d86519` | #11 | `master` |
| `mssv/native-cpp-roadmap-20261008` | `a6e9246c54ba2d024c6905e0cc3c94c42ffb0256` | #4 | `master` |
| `mssv/native-process-supervision-phase1-20261016` | `2b014e0880c93742c15e972a68a0e7a0451966e7` | #7 | `master` |
| `mssv/p0-ffmpeg-process-start-diagnostics` | `013f4f32673375530b965334b18027ee06cd6a47` | #1 | `master` |
| `mssv/p0-ffmpeg-resource-gate` | `ada49b0e0acc4c207aa96ef0e308cfb0745ecc80` | #3 | `master` |
| `mssv/p0-ffmpeg-start-policy` | `f41e9850faae93a1fcde871e487ce2ce82fc2037` | #2 | `master` |
| `mssv/process-observability-v1-20261016` | `7a149a4a43a9b3390862e70232af1e3bb9b8e5bc` | #12 | `master` |
| `mssv/process-supervision-conformance-v1-20261016` | `88bee11fc58040681c5e504c15c617a7bece586b` | #8 | `master` |
| `mssv/process-supervision-failure-injection-v1-20261016` | `9414f8cf5d052d2e1c29fe4b655272fa3a0d4def` | #9 | `master` |
| `mssv/prod-compatible-p0-377f3b7e` | `1fa4d5cf3b4c5baf199ee97c9bd4752f61d12e2a` | #5 | `mssv/prod-baseline-377f3b7e` |
| `mssv/prod-compatible-probe-377f3b7e` | `4adf3421d347f1ef36edfa4c7f9cc100d27b5de8` | #6 | `mssv/prod-baseline-377f3b7e` |
| `mssv/stubborn-descendant-cleanup-v1-20261016` | `fab4aa9d233a375fb6481b1155a542f0360a7ebd` | #14 | `master` |
| `mssv/systemd-cgroup-integration-v1-20261016` | `d10eead4d4bfa8c22a10eeb5e053279050dcc961` | #15 | `master` |

Retain for now:
- `master`: default.
- `mssv/ffmpeg-managed-native-boundary`: active PR #17.
- `mssv/prod-baseline-377f3b7e`: documented divergent production-compatible line with substantial unique history.
- `mssv/ffmpeg-host-boundary-v1-20261016`: historical alternative now reconciled in #17 by preserving the exact old tip as a parent without replacing the accepted implementation. Retire its ref after confirming ancestry from master.

At initial audit automatic head deletion was disabled. The authorized repository maintenance execution subsequently deleted all 16 verified merged topic refs atomically with exact-head leases and enabled automatic deletion on merge. The GitHub branch list and repository setting were re-read: 4 branches remain, `delete_branch_on_merge=true`. Evidence recorded on 2026-12-14. No production service or runner configuration was changed.
