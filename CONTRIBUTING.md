# Contributing

## Branch model

`igi1vm` follows a three-tier branch model:

| Branch | Purpose | Rules |
| --- | --- | --- |
| `main` | Release branch and repository default | Only receives promoted integration work; every commit is a release-ready state. |
| `develop` | Integration branch | Feature work lands here first through pull requests. |
| `feature/<name>` | Short-lived feature branches | Branch from `develop`, keep focused, and open a pull request back into `develop`. |

Workflow:

1. Create a feature branch from `develop` (for example `feature/readme-logo`).
2. Commit and push the branch, then open a pull request into `develop`.
3. Once reviewed and verified, merge the pull request into `develop`.
4. Promote a tested `develop` state to `main` through a `develop` → `main` pull request.

Never commit directly to `main` or `develop`. Keep `main` and `develop` releasable at
all times, and delete a feature branch once its pull request has merged.
