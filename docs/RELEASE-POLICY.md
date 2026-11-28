# Release policy

This document defines how versions, tags, release notes and release evidence work for the
product line. Branch roles are defined in [BRANCHES.md](BRANCHES.md).

## Current state

No product release exists yet. The product version is `0.1.0` and the target release is
`0.1.0stable`. The history in [CHANGELOG.md](CHANGELOG.md) records the internal
`0.x` development line; it predates the channel split and is not the product version
scheme. Product versions and tags start at `0.1.0`.

## Version scheme

The project uses a semantic-style version with a channel suffix, not strict SemVer:

` + bt + `
MAJOR.MINOR.PATCHCHANNEL
0.1.0alpha            development snapshot
0.1.0beta             in-house test build
0.1.0stable           public product release
` + bt + `

- `MAJOR`: incompatible product-level change. It does not move while the product is
  pre-1.0; the first public line stays on `0.1.x`.
- `MINOR`: a new user-facing capability, or a new product line. Alpha and beta
  candidates share the minor of the stable line they are aimed at.
- `PATCH`: fixes only, no new capability. Released stable versions increment patch
  (`0.1.1stable`) rather than retagging `0.1.0stable`.
- `CHANNEL`: `alpha`, `beta` or `stable`. The channel is part of the
  version string, because the branches and the tags are the release mechanism.
- Alpha and beta builds additionally carry a sequence number in their tag (see below).
  The sequence restarts at 1 for each new version.

Only the maintainer cuts versions and tags. Tags are created on the matching branch, never
on an unrelated commit.

## Tag naming

| Tag | Branch | Meaning |
| --- | --- | --- |
| `v0.1.0alpha.N` | `0.1.0alpha` | development snapshot, N increments per testable snapshot |
| `v0.1.0beta.N` | `0.1.0beta` | in-house test build handed to a tester, N increments per hand-off |
| `v0.1.0stable` | `0.1.0stable` | public product release, no sequence suffix |

Rules:

- Annotated tags with a message that names the channel and the evidence location.
- A tag must point to a commit on its own branch.
- Published tags are immutable. A defective `v0.1.0stable` gets a new patch version, never
  a moved tag.
- Alpha and beta tags are internal and are pushed to the mirror for traceability; only
  `vX.Y.Zstable` is a product release.
- Never tag an alpha or beta commit as stable, even as a placeholder.

## Release notes style

Release notes follow the project style reference and are written for users:

- Heading is the version, for example `## v0.1.0stable`.
- Short bullets grouped `Added`, `Fixed`, `Changed`, `Removed`.
  Omit empty groups.
- One line per item, user-facing language, no marketing, no paragraphs, no screenshots.
- Only user-visible changes. Internal refactors stay out unless they change behavior.
- Breaking changes get their own explicit line.
- Keep a release to roughly 5 to 12 bullets.
- The same text goes into `docs/CHANGELOG.md` and into the tag release notes on both remotes.
- Do not copy wording, product names or structure from other products; the style is private
  guidance, not content to reproduce.

## Evidence rule

No release without real run logs and screenshots.

A release candidate is not publishable until its evidence is committed and referenced from
the release notes. Minimum evidence for a stable release:

1. Pipeline evidence: the `out/ci-report.json` and build log of the release commit, plus
   the test log, committed or attached to the release record.
2. Live run evidence: a real run of the shipped artifact on the reference machine, captured
   as a log, showing launcher start, injection, script execution and console output.
3. Screenshots: at least one screenshot per user-facing flow that changed in this release,
   stored under `docs/evidence/` and named for the release version.
4. Tester notes for beta: what was exercised, on which client build, with pass or fail.
5. Sanitization check: the public mirror contains no local paths, owner names, player
   names, tokens or personal data.

Evidence must be reproducible from the reference machine. Screenshots without the matching
logs, or logs without the screenshots, do not satisfy the rule. If evidence is missing, the
release is blocked: promote nothing, tag nothing.

## Release checklist

1. Candidate passes gate B from [BRANCHES.md](BRANCHES.md).
2. `pwsh scripts/ci.ps1` is green on the exact commit being released.
3. Live acceptance run completed and its log and screenshots are committed.
4. Release notes drafted, reviewed and pasted into `docs/CHANGELOG.md`.
5. Public mirror prepared and sanitization-checked with `pwsh scripts/publish.ps1 -DryRun`.
6. Stable branch pushed to both remotes.
7. Annotated release tag created on the stable commit and pushed to both remotes.
8. Release notes attached to the tag and to both remote releases.
9. Post-release: the next `0.1.1alpha` line starts from the released stable commit.
