#!/bin/bash
# Semgrep Community Edition with its public security rules:  tests/semgrep.sh <semgrep-rules checkout>
# Nothing is sent to Semgrep. Any finding fails.
# The rules left out below report every use of something that this project uses on purpose. Each
# place was read by hand on 2026-12-26:
#   insecure-use-memset, -string-copy-fn, -strcat-fn, -printf-fn   lengths are fixed or checked before
#   insecure-document-method   the page puts text in with esc() or textContent; its CSP runs no inline script
#   detect-insecure-websocket  units talk plain ws:// on the controls network, see docs/v2/SECURITY.md
#   html-in-template-string, unknown-value-with-script-tag         the same escaping
#   detect-non-literal-regexp  patterns from our own test files
#   jquery-insecure-method, react-insecure-request   there is no jQuery; the request goes to a test on this machine
# insecure-innerhtml stays on: a reviewed line has a "nosemgrep" comment that says why it is safe.
set -eu
rules=$(cd "$1" && pwd); cd "$(dirname "$0")/.."
skip=" insecure-use-memset insecure-use-string-copy-fn insecure-use-strcat-fn insecure-use-printf-fn
  insecure-document-method detect-insecure-websocket html-in-template-string detect-non-literal-regexp
  jquery-insecure-method react-insecure-request "
use=$(mktemp -d); trap 'rm -rf "$use"' EXIT; n=0
while read -r f; do                                       # one folder: much faster than many --config
  name=$(basename "$f" .yaml)
  [[ $skip == *[[:space:]]"$name"[[:space:]]* ]] && continue
  n=$((n + 1)); cp "$f" "$use/$n-$name.yaml"
done < <(cd "$rules" && find "$PWD"/{c,javascript,typescript,python,bash,html,json,yaml,generic,package_managers,problem-based-packs} \
  -name '*.yaml' ! -name '*.test.yaml' ! -name '*.fixed.yaml' \( -path '*security*' -o -path '*/generic/secrets/*' \) | sort)
[ $n -gt 300 ] || { echo "only $n rule files in $rules"; exit 2; }
files=()                                                  # built or third-party files are not ours to fix
for x in main/ai.js main/ide.js tools/flasher/esptool.mjs port/win/third_party docs/v1; do files+=(--exclude "$x"); done
semgrep scan --metrics=off --disable-version-check --error --max-target-bytes=0 "${files[@]}" --config "$use" .
