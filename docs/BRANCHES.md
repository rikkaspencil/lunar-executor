# Branch model

This repository ships product builds through three channel branches instead of a single
trunk. The same three branches are mirrored to the public repository on GitHub and GitLab
by `scripts/publish.ps1`; the local repository is the source of truth.

| Branch | Role | Audience | Product release |
| --- | --- | --- | --- |
| `0.1.0alpha` | development only | maintainers | no |
| `0.1.0beta` | in-house testing builds | testers | no |
| `0.1.0stable` | public product releases | users | yes, version `0.1.0stable` when ready |

`master` keeps the archived research history and is not a release branch.
Nothing is built or published from it.

## 0.1.0alpha - development only

- Allowed: new engine work, hook experiments, offset refreshes, unverified changes,
  refactors, partial features, debug tooling, the experimental in-game overlay.
- Not allowed: claiming a build is usable, publishing artifacts, tagging a release.
- Alpha may be broken at any commit. There is no support and no stability promise.
- Alpha commits are promoted to beta only as a reviewed, coherent feature set.
- The public mirror carries the alpha branch for development visibility. Alpha snapshots
  are not product releases and must not be presented as downloads.

## 0.1.0beta - in-house testing builds

- Allowed: fixes for defects found in testing, small compatibility updates that are
  required to keep a candidate testable, documentation and test harness changes.
- Not allowed: new features or behavior changes that were not in the frozen candidate;
  new experimental engine paths; anything that invalidates existing evidence.
- The feature set is frozen when a candidate enters beta. Work that needs a new feature
  goes back to alpha and promotes later.
- Each beta hand-off is tagged `v0.1.0beta.N` and must come with the evidence
  described in [RELEASE-POLICY.md](RELEASE-POLICY.md): run logs, screenshots, test notes.
- Beta builds are in-house only. The public mirror carries the branch, not a download.

## 0.1.0stable - public product releases

- Only complete, verified, user-facing work lands here.
- Allowed: the frozen candidate promoted from beta, release documentation, release notes,
  and post-release fixes that were tested on beta first.
- Not allowed: experimental engine hooks, debug output, the in-game overlay, unverified
  offsets, local-only paths or personal data.
- The product version is `0.1.0stable` when this branch is ready to publish;
  see [RELEASE-POLICY.md](RELEASE-POLICY.md) for tags and notes.
- Stable commits are never force-pushed once a release tag exists on them.

## Promotion flow

```
0.1.0alpha  --(feature freeze + gate A)-->  0.1.0beta  --(acceptance + gate B)-->  0.1.0stable
   development                                in-house testing                      public release
```

Gate A, alpha to beta:

1. The feature set for the candidate is frozen.
2. The offline pipeline passes: `pwsh scripts/ci.ps1` (bootstrap, build, tests, audit).
3. The module and the external launcher build from a clean tree on the reference machine.
4. A written test plan exists for the candidate, covering launcher start, injection,
   script execution, console output and a clean shutdown.
5. No open blocker that makes the candidate untestable.

Gate B, beta to stable:

1. The beta candidate was exercised on a clean machine, not only on the dev box.
2. The acceptance checklist for the release passed and its evidence is committed: real
   run logs and screenshots under `docs/evidence/` plus the referenced pipeline logs.
3. Release notes are drafted in the required style and reviewed.
4. The public mirror content is sanitized (no local paths, names, tokens or personal data).
5. Only then the stable tag is created and the branch is promoted.

Urgent fixes for a released stable version are made on beta (or cherry-picked into beta
from alpha), verified there, then promoted to stable. Stable does not receive untested
commits.

## The in-game overlay

The in-game overlay (module-side ImGui and Drawing rendering) is experimental. It is not a
supported product feature and is slated for removal from the product surface. The product
UI is the external launcher under `launcher/`.

- Alpha may carry overlay experiments.
- Beta may carry the overlay only where a candidate needs it for regression testing, and
  the beta notes must say so.
- Stable must not ship or advertise the overlay. Do not list it as a feature, do not put
  it in release notes as a capability, and do not build acceptance steps around it.

## Public mirror

- The mirror is generated from the local branches by `scripts/make-public.mjs` and pushed
  with `scripts/publish.ps1`.
- All three channel branches are pushed to both remotes (`github` and `gitlab`) so the
  mirror stays a faithful, sanitized view of the local branch state.
- Sanitization replaces local paths, owner names, player names and message ids with
  placeholders. Leak-analysis documents stay out of the mirror.
- Release tags are pushed to both remotes only for evidence-backed releases.
- History on the mirror is append-only per branch; published tags are never retagged.
