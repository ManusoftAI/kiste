#!/usr/bin/env bash
# For whoever publishes the Kiste, in two steps, with the finished version committed in a clone of the public repository:
#   install/publish.sh draft <folder>   the tag, tests and both apps on GitHub, then a release nobody else sees. main stays as it is
#   install/publish.sh go               main and the release: from now on `kiste update` brings it to everybody
# In the folder: notes.md, kiste-firmware.tar.gz and its .sha256 (install/release.sh), Kiste-Manual.pdf, Kiste-Anleitung.pdf
set -euo pipefail
from="$(realpath "${2:-.}")"
cd "$(dirname "$0")/.."
REPO="${KISTE_REPO:-ManusoftAI/kiste}"
URL="https://github.com/${REPO}.git"
TAG="v$(sed -n 's/^version = "\(.*\)"/\1/p' pyproject.toml | head -1)"
HEAD="$(git rev-parse HEAD)"
[ -z "$(git status --porcelain)" ] || { echo "commit first" >&2; exit 1; }
git fetch -q "${URL}" main
git merge-base --is-ancestor FETCH_HEAD HEAD || { echo "main on GitHub has something that is missing here" >&2; exit 1; }

# The run of a workflow for this version: waits until it is there, then until it is done
run() {
  local id=""
  for _ in $(seq 30); do
    id="$(gh run list -R "${REPO}" --commit "${HEAD}" --json databaseId,name --jq "[.[] | select(.name == \"$1\")][0].databaseId // empty")"
    [ -z "${id}" ] || break
    sleep 4
  done
  [ -n "${id}" ] || { echo "$1 did not start" >&2; return 1; }
  gh run watch "${id}" -R "${REPO}" --exit-status >/dev/null || { echo "$1 failed: gh run view ${id} -R ${REPO} --log-failed" >&2; return 1; }
  echo "${id}"
}

case "${1:-}" in
  draft)
    [ -f "${from}/notes.md" ] || { echo "no notes.md in ${from}" >&2; exit 1; }
    (cd "${from}" && sha256sum -c kiste-firmware.tar.gz.sha256)
    git push "${URL}" "HEAD:refs/tags/${TAG}"
    gh workflow run tests.yml -R "${REPO}" --ref "${TAG}"
    app="$(run App)"
    run Tests >/dev/null
    work="$(mktemp -d)"
    trap 'rm -rf "${work}"' EXIT
    gh run download "${app}" -R "${REPO}" -D "${work}"
    (cd "${work}/kiste-app" && sha256sum -c kiste-app.tar.gz.sha256)
    (cd "${work}/kiste-setup" && sha256sum -c kiste-setup.exe.sha256)
    gh release create "${TAG}" -R "${REPO}" --draft --verify-tag --title "Kiste ${TAG#v}" --notes-file "${from}/notes.md" \
      "${work}"/kiste-*/kiste-* "${from}"/kiste-firmware.tar.gz{,.sha256} "${from}"/Kiste-{Manual,Anleitung}.pdf
    ;;
  go)
    # everything an update asks for has to be there first
    n="$(gh release view "${TAG}" -R "${REPO}" --json assets --jq '.assets | length')"
    [ "${n}" = 8 ] || { echo "${n} files instead of 8 in the release" >&2; exit 1; }
    git push "${URL}" HEAD:main
    gh release edit "${TAG}" -R "${REPO}" --draft=false --latest
    ;;
  *) sed -n '2,5s/^# \{0,1\}//p' "$0"; exit 2 ;;
esac
