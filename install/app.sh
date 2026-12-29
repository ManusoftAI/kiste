#!/bin/bash
# Installs or updates the app for the Mac, for a Mac with or without a server of its own, without sudo:
#
#   curl -fsSL https://raw.githubusercontent.com/ManusoftAI/kiste/main/install/app.sh | bash
#
# On the computer of the server `kiste app` does the same and connects it. --quiet: only if there is a newer one and the app is not open.
# KISTE_APP: another place for the package. It comes from .github/workflows/app.yml
set -euo pipefail
PACKAGE="${KISTE_APP:-https://github.com/ManusoftAI/kiste/releases/latest/download/kiste-app.tar.gz}"
ID=io.github.manusoftai.kiste
NOTES="${HOME}/Library/Application Support/${ID}"

die() { printf '\nERROR: %s\n' "$*" >&2; exit 1; }

id_of() { plutil -extract CFBundleIdentifier raw -o - "$1/Contents/Info.plist" 2>/dev/null || true; }

# Always the whole path: the app of somebody else on this Mac, or one that was built here, is not meant
is_open() { pgrep -U "$(id -u)" -f "^$1/Contents/MacOS/" >/dev/null; }

main() {
  local quiet="" folder app new sum n
  [ "${1:-}" != --quiet ] || quiet=1
  [ "$(uname -s)-$(uname -m)" = Darwin-arm64 ] || die "so far the app is only for a Mac with Apple chip"
  sw_vers -productVersion | awk -F. '{ exit !($1 > 14 || ($1 == 14 && $2 >= 2)) }' || die "the app needs macOS 14.2 or newer"
  [ "$(id -u)" != 0 ] || die "please run this as your normal user, not as root"

  if [ -n "${KISTE_APP_FOLDER:-}" ]; then folder="${KISTE_APP_FOLDER}"
  elif [ -e "${HOME}/Applications/Kiste.app" ] || [ ! -w /Applications ]; then folder="${HOME}/Applications"
  else folder=/Applications; fi
  app="${folder}/Kiste.app"
  [ ! -e "${app}" ] || [ "$(id_of "${app}")" = "${ID}" ] || die "${app} is something else. Rename it, then try again"
  mkdir -p "${folder}" "${NOTES}"

  # In the same folder, so that the last step only is a new name. Global: the trap comes after this function
  TMP="$(mktemp -d "${folder}/.kiste.XXXXXX")"
  trap 'rm -rf "${TMP}"' EXIT
  curl -fsSL --retry 2 "${PACKAGE}.sha256" -o "${TMP}/sum" 2>/dev/null || {
    [ -z "${quiet}" ] || return 0   # `kiste update`: there is internet, so this version has none
    die "there is no app to download. No internet, or this version has none yet"
  }
  sum="$(cut -d' ' -f1 "${TMP}/sum")"
  if [ -e "${app}" ] && [ "$(cat "${NOTES}/installed" 2>/dev/null)" = "${sum}" ]; then
    [ -n "${quiet}" ] || { echo "The app is up to date: ${app}"; open "${app}"; }
    return
  fi
  if [ -n "${quiet}" ] && is_open "${app}"; then
    echo "There is a newer app. Quit the one that is open, then: kiste app"
    return
  fi
  echo "Getting the app"
  curl -fsSL --retry 2 "${PACKAGE}" -o "${TMP}/app.tar.gz" || die "the download broke off, please try again"
  [ "$(shasum -a 256 "${TMP}/app.tar.gz" | cut -d' ' -f1)" = "${sum}" ] || die "the download is damaged, please try again"
  tar -xzf "${TMP}/app.tar.gz" -C "${TMP}"
  new="${TMP}/Kiste.app"
  [ "$(id_of "${new}")" = "${ID}" ] && codesign --verify --strict "${new}" || die "this is not the app of the Kiste, or it is damaged"

  # Never close it from here: it may be recording a meeting
  if is_open "${app}"; then
    echo "The app is open. Quit it through its symbol in the menu bar, then this goes on by itself."
    for ((n = 0; n < 150; n++)); do is_open "${app}" || break; sleep 2; done
    ! is_open "${app}" || die "the app is still open, nothing was changed. Later: run this again"
  fi
  [ ! -e "${app}" ] || mv "${app}" "${TMP}/old"
  mv "${new}" "${app}" || { [ ! -e "${TMP}/old" ] || mv "${TMP}/old" "${app}"; die "could not write to ${folder}"; }
  printf '%s\n' "${sum}" > "${NOTES}/installed"
  echo "The app is in ${folder}"
  [ -n "${quiet}" ] || open "${app}"
}

main "$@"   # last line: a download that broke off does nothing
