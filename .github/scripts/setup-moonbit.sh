#!/usr/bin/env bash
# Linux x86-64 toolchain for the two Ubuntu release jobs.
# https://www.moonbitlang.com/download/
set -euo pipefail

version='1.0.0-rc2%2Bca74ebe6d'
base='https://cli.moonbitlang.com'
sdk=$(mktemp -d "$RUNNER_TEMP/moonbit-XXXXXXXX")
cd "$sdk"

curl --fail --silent --show-error --location --retry 3 \
  "$base/binaries/$version/moonbit-linux-x86_64.tar.gz" -o sdk.tar.gz
curl --fail --silent --show-error --location --retry 3 \
  "$base/cores/core-$version.tar.gz" -o core.tar.gz
sha256sum --check --strict <<'SHA256'
bfc70b6806cc3f4bee8a15ef5ead4b74f152982801168cee663de4cc77d2d4ca  sdk.tar.gz
34512ac4ba2847b4c372424dd068baf82a862a7c103bedac259f5b977cff8b64  core.tar.gz
SHA256

tar -xzf sdk.tar.gz
mkdir -p lib
tar -xzf core.tar.gz -C lib
chmod +x bin/* bin/internal/tcc
export MOON_HOME="$sdk"
export PATH="$sdk/bin:$PATH"
moon version --all
moon -C "$sdk/lib/core" bundle --warn-list -a --all
printf 'MOON_HOME=%s\n' "$sdk" >> "$GITHUB_ENV"
printf '%s/bin\n' "$sdk" >> "$GITHUB_PATH"
