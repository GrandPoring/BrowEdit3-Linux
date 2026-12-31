# Architecture decision records

Short notes on the important decisions of the Linux port: what we decided, why, and what
follows from it. They follow Michael Nygard's format (see [ADR 0001](0001-record-architecture-decisions.md)).

| ADR | Decision | Status |
|---|---|---|
| [0001](0001-record-architecture-decisions.md) | Record architecture decisions | Accepted |
| [0002](0002-independent-fork.md) | An independent fork that keeps the Windows build working | Accepted |
| [0003](0003-test-driven-development.md) | Test-driven development, doing only what a test asks for | Accepted |
| [0004](0004-doctest-and-ctest.md) | doctest for tests, run by CTest | Accepted |
| [0005](0005-phase-branches-merged-into-dev.md) | One branch per phase, merged into `dev` when done | Accepted |
| [0006](0006-cmake-reads-the-visual-studio-project.md) | A CMake build that reads its source list from `BrowEdit3.vcxproj` | Accepted |
| [0007](0007-platform-layer.md) | OS-specific code behind a small platform layer | Accepted |
| [0008](0008-rageffects-optional.md) | RagEffects is optional | Accepted |
| [0009](0009-linux-toolchain.md) | Supported Linux toolchain and platforms | Accepted; compiler narrowed by 0011 |
| [0010](0010-system-zlib-on-linux.md) | The system zlib on Linux | Accepted |
| [0011](0011-clang-is-the-linux-compiler.md) | Clang is the Linux compiler | Accepted |
| [0012](0012-file-dialogs-on-linux.md) | portable-file-dialogs for dialogs on Linux | Accepted |
| [0013](0013-sound-on-linux.md) | miniaudio for sound on Linux | Accepted |
| [0014](0014-paths-on-linux.md) | Paths on Linux | Accepted |
| [0015](0015-dev-container.md) | A dev container to build and run the Linux version | Accepted |
| [0016](0016-release-and-feature-branches.md) | Release branches and feature branches after 0.1 | Accepted |
| [0017](0017-editor-library.md) | The tests link the editor's code | Accepted |
| [0018](0018-korean-text.md) | Korean names shown as Korean | Accepted |
| [0019](0019-remote-commands.md) | Remote commands | Accepted |
| [0020](0020-rageffects-under-wine.md) | RagEffects under Wine, in a host process | Accepted, narrowed by 0021 |
| [0021](0021-native-map-effects.md) | Map effects drawn by the editor; Wine as an option and a yardstick | Accepted |

## Writing a new one

1. Copy the layout of an existing ADR. Number it with the next free number.
2. Keep it short: context, decision, consequences.
3. Don't edit an accepted ADR's decision. Write a new one that supersedes it, and set
   the old one's status to "Superseded by NNNN".
4. Add it to the table above.
