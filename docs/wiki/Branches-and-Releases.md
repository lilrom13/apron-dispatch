# Branches and releases

Testers get a version that only changes to correct mistakes, while new features go on somewhere else. This is trunk-based development with release branches. It is not classic Git Flow: there is no `develop` branch, `main` has that role.

| Branch | Holds | Changes by |
|---|---|---|
| `main` | The next version: every finished feature and every correction. | Merging a feature or fix branch. |
| `feature/<name>` | One new feature. Starts from `main`. | Commits, until it is merged into `main`. |
| `fix/<name>` | One correction. Starts from `main`. | Commits, until it is merged into `main`. |
| `release/<version>` | A version in the hands of testers, such as `release/0.1.0-beta.1` for all betas of 0.1.0. | Corrections picked from `main`, and the version's own notes. **No new features.** |

```
main       ──●──────●─────────●────────────●──────────●──▶
             │      feature   fix          feature    │
             │                 ╲ cherry-pick          │
release/A    └─●────────────────●──▶                  └─●──▶  release/B
             beta 3           beta 4                  beta 1
```

## A new feature

```bash
git switch -c feature/my-feature main
# ... commits, tests ...
git switch main
git merge --no-ff feature/my-feature
```

It reaches the testers with the next release branch, not with the next beta of this one.

## A tester finds a mistake

1. Correct it on `main` first, so that no later version can miss it:

   ```bash
   git switch -c fix/the-mistake main
   # ... the correction and a test for it ...
   git switch main
   git merge --no-ff fix/the-mistake
   ```

2. Take the commit of the correction, not the merge, to the release branch. `-x` notes where it came from:

   ```bash
   git switch release/0.1.0-beta.1
   git cherry-pick -x <commit>
   ```

3. Run all tests there. The code around the correction can differ from `main`.
4. Publish the next beta from the release branch, see [Building](Building.md#releasing).

When the mistake is in code that `main` no longer has, correct it on the release branch only, and say so in the commit.

## The changelog

On `main`, changes are listed under *Next version* at the top of `CHANGELOG.md`. On the release branch, a correction goes under the beta that it is published with. After publishing, copy that section and the release notes to `main`, and take the correction out of *Next version* there.

## The next version

When the features for it are on `main`:

1. Set `VERSION` in `CMakeLists.txt` on `main`.
2. Cut the branch: `git switch -c release/<version> main`.
3. Publish its first beta from there. From now on this branch gets corrections only, and `main` is open for the version after it.
4. When the testers find nothing more, tag the final version on the same branch, without a suffix.

Tags are always made on a release branch, never on `main`.
