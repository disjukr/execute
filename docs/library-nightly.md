# Execute library nightlies

The existing `publish-lib.yml` workflow owns the npm trusted publisher. Its
`lib-v*` tag and manual release flows are unchanged. Relevant pushes to
`main` also build and test a development package, using the next patch after
the stable npm `latest` plus `-dev.<Actions run number>`. The job only publishes
the development package to `next`; it does not move `latest`. The package
records the actual Execute source commit and run ID.

## One-time setup

1. Ensure the Rieul receiver, `update-execute.yml`, exists on the default
   branch of `disjukr/rieul.app` and takes a `version` dispatch input.
2. In Execute's GitHub Actions repository secrets, set
   `RIEUL_WORKFLOW_DISPATCH_TOKEN` to a dedicated fine-grained token restricted
   to `disjukr/rieul.app` with repository **Actions: write**. It does not need
   Rieul Contents or Pull requests permissions. Do not use an npm credential
   or put the token in the repository.
3. Run the workflow from `main` with the tag input empty, or wait for the
   next relevant push. The run reports a notice and skips the nightly if
   the secret is missing. To start it manually:

   ```sh
   gh workflow run publish-lib.yml --repo disjukr/execute --ref main
   ```

   A nonempty tag input continues to publish the specified `lib-v*` release
   rather than a nightly.

After successful publication and verification that the exact package is npm
`next`, the job dispatches its exact version to Rieul. It does not update
Rieul main. If dispatch failed after a successful npm publication, fix the
configuration and rerun. The job reuses the already-published version (the
same run ID) while it is still current and never republish it. Superseded
builds do not move `next` backwards or notify Rieul.
