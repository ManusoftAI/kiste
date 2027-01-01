#!/bin/bash
# On a Mac with Rust and tauri-cli: builds the app and packs it for install/app.sh -> client/target/kiste-app.tar.gz and .sha256
# KISTE_APP_CERTIFICATE: key and certificate as PEM, see install/app-certificate.sh. Always the same one: macOS keeps the permissions for
# microphone and dictation only for an app with the same signature. Without it, it asks again after every update.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../client"
OUT="${PWD}/target"
(cd desktop && cargo tauri build)
WORK="$(mktemp -d)"
K="${WORK}/kiste.keychain-db"
BEFORE=()
while IFS= read -r one; do BEFORE+=("${one}"); done < <(security list-keychains -d user | sed 's/^ *"//; s/"$//')
trap 'security list-keychains -d user -s ${BEFORE[@]+"${BEFORE[@]}"} || true; security delete-keychain "${K}" 2>/dev/null || true; rm -rf "${WORK}"' EXIT
ditto target/release/bundle/macos/Kiste.app "${WORK}/Kiste.app"
if [ -n "${KISTE_APP_CERTIFICATE:-}" ]; then
  # In a keychain of its own that is gone afterwards. codesign of macOS 15 only finds the key if that is in the search list, for as long as this runs
  word="$(openssl rand -hex 24)"
  printf '%s\n' "${KISTE_APP_CERTIFICATE}" > "${WORK}/both.pem"
  openssl x509 -in "${WORK}/both.pem" -out "${WORK}/cert.pem"
  openssl pkcs12 -export -in "${WORK}/both.pem" -name Kiste -passout "pass:${word}" -out "${WORK}/both.p12"
  security create-keychain -p "${word}" "${K}"
  security unlock-keychain -p "${word}" "${K}"
  security import "${WORK}/both.p12" -k "${K}" -P "${word}" -T /usr/bin/codesign >/dev/null
  security set-key-partition-list -S apple-tool:,apple:,codesign: -s -k "${word}" "${K}" >/dev/null
  security list-keychains -d user -s "${K}" ${BEFORE[@]+"${BEFORE[@]}"}
  codesign --force --keychain "${K}" --sign "$(openssl x509 -in "${WORK}/cert.pem" -noout -fingerprint -sha1 | sed 's/.*=//; s/://g')" \
    --preserve-metadata=entitlements,flags,identifier "${WORK}/Kiste.app"
else
  echo "NOT SIGNED with a certificate: only for trying it out" >&2
fi
codesign --verify --strict "${WORK}/Kiste.app"
codesign -d -r- "${WORK}/Kiste.app" 2>&1 | grep designated
chmod -R u+rwX,go+rX,go-w "${WORK}/Kiste.app"
COPYFILE_DISABLE=1 tar --no-xattrs --uid 0 --gid 0 -czf "${OUT}/kiste-app.tar.gz" -C "${WORK}" Kiste.app
cd "${OUT}"
shasum -a 256 kiste-app.tar.gz > kiste-app.tar.gz.sha256
chmod 644 kiste-app.tar.gz kiste-app.tar.gz.sha256
ls -l kiste-app.tar.gz*
