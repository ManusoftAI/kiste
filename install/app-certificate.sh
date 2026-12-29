#!/bin/bash
# Once for a project: makes the key and the certificate that sign the app: ./install/app-certificate.sh <new file, outside of the repository>
# Keep the file. With another one, macOS asks everybody for the permissions again. For GitHub: gh secret set APP_CERTIFICATE --env release < <file>
# It says nothing about who has built the app, for that Apple wants a developer account.
set -euo pipefail
umask 077
FILE="${1:?new file}"
[ ! -e "${FILE}" ] || { echo "${FILE} exists already" >&2; exit 1; }
WORK="$(mktemp -d)"
trap 'rm -rf "${WORK}"' EXIT
printf '%s\n' '[req]' 'distinguished_name=n' 'x509_extensions=x' 'prompt=no' '[n]' 'CN=Kiste' '[x]' 'basicConstraints=critical,CA:false' \
  'keyUsage=critical,digitalSignature' 'extendedKeyUsage=critical,codeSigning' > "${WORK}/req.cnf"
openssl req -x509 -newkey rsa:2048 -nodes -days 7300 -config "${WORK}/req.cnf" -keyout "${WORK}/key.pem" -out "${WORK}/cert.pem" 2>/dev/null
cat "${WORK}/key.pem" "${WORK}/cert.pem" > "${FILE}"
openssl x509 -in "${FILE}" -noout -subject -enddate
