#!/bin/bash
# Installs the Kiste on a Mac (Apple chip) or a Linux computer, for the logged-in user only and without sudo:
#
#   curl -fsSL https://raw.githubusercontent.com/ManusoftAI/kiste/main/install.sh | bash
#
# It gets the code into ~/kiste (KISTE_HOME = somewhere else), Python and the packages. Then it asks what it has to know, see
# kiste/setup.py. Started from a folder that has the code already it uses that. Run it again to change an answer.
# Options go to the questions: ./install.sh --help, or: curl ... | bash -s -- --yes --name Anna
set -euo pipefail
REPO="${KISTE_REPO:-https://github.com/ManusoftAI/kiste}"

# ---- The look of the start screen of the box: logo, orange dot, bar. Plain text where the terminal cannot do it.
# Always ${name} and never $name: the old bash of a Mac takes a special character behind it for a part of the name.
fancy="" bold="" dim="" red="" green="" orange="" off=""

looks() {
  [ -t 1 ] && [ "${TERM:-dumb}" != dumb ] && [ -z "${NO_COLOR+x}" ] || return 0
  case "$1 ${LC_ALL:-${LC_CTYPE:-${LANG:-}}}" in Darwin*|*[Uu][Tt][Ff]*) ;; *) return 0 ;; esac
  fancy=1 bold=$'\033[1m' dim=$'\033[2m' red=$'\033[31m' green=$'\033[32m' orange=$'\033[38;5;202m' off=$'\033[0m'
  case "${COLORTERM:-}" in truecolor|24bit) orange=$'\033[38;2;255;90;54m' ;; esac
}

banner() {
  [ -n "${fancy}" ] || return 0
  local color
  printf '%s\n' "" \
    "  ${bold}██       ${orange}▄██▄${off}" \
    "  ${bold}██       ${orange}▀██▀${off}${bold}          ██${off}" \
    "  ${bold}██   ▄▄   ▄▄   ▄▄▄▄▄  ▄██▄▄▄  ▄▄▄▄▄${off}" \
    "  ${bold}██ ▄█▀    ██  ██   ▀▀  ██    ██   ██${off}" \
    "  ${bold}██▀█▄     ██   ▀▀▀▀█▄  ██    ██▀▀▀▀▀${off}" \
    "  ${bold}██  ▀█▄   ██  ▀█▄▄▄█▀  ▀█▄▄▄ ▀█▄▄▄█▀${off}" \
    "" "  ${green}100% organic open source.${off}" "  ${dim}Free-range code. No wake word added. May contain traces of bugs.${off}" ""
  for color in 166 130 94 130 166 202 166 130 94 130 166; do   # the dot breathes, as on the box
    printf '\033[10A\033[11C\033[1;38;5;%sm▄██▄\033[1B\033[4D▀██▀%s\033[9B\r' "${color}" "${off}"
    sleep 0.09
  done
  printf '\033[10A\033[11C%s▄██▄\033[1B\033[4D▀██▀%s\033[9B\r' "${bold}${orange}" "${off}"
}

say() {
  if [ -n "${fancy}" ]; then printf '\n  %s●%s %s\n' "${orange}" "${off}" "$*"; else printf '\n== %s\n' "$*"; fi
}
die() { printf '\n%sERROR:%s %s\n' "${red}" "${off}" "$*" >&2; exit 1; }

bar() {   # a bright piece runs from left to right
  local i at=$(($1 % 26)) line=""
  for ((i = 0; i < 20; i++)); do
    if ((i > at - 6 && i <= at)); then line="${line}${orange}━"; else line="${line}${off}${dim}━${off}"; fi
  done
  printf '%s%s' "${line}" "${off}"
}

work() {   # work <title> <command ...>: shows that it is alive. What the command said only comes if it failed
  local title="$1" log pid n=0 start=${SECONDS}
  shift
  if [ -z "${fancy}" ]; then say "${title}"; "$@"; return; fi
  log="$(mktemp)"
  "$@" >"${log}" 2>&1 &
  pid=$!
  trap 'kill "${pid}" 2>/dev/null; rm -f "${log}"; echo; exit 130' INT TERM
  while kill -0 "${pid}" 2>/dev/null; do
    printf '\r  %s  %s %s%s s%s\033[K' "$(bar "${n}")" "${title}" "${dim}" "$((SECONDS - start))" "${off}"
    n=$((n + 1))
    sleep 0.08
  done
  trap - INT TERM
  printf '\r\033[K'
  if ! wait "${pid}"; then cat "${log}" >&2; rm -f "${log}"; die "${title}: that did not work"; fi
  rm -f "${log}"
  printf '  %s✓%s %s\n' "${green}" "${off}" "${title}"
}

get_uv() {
  curl -fLsS https://astral.sh/uv/install.sh -o data/uv-install.sh && UV_NO_MODIFY_PATH=1 sh data/uv-install.sh
}

main() {
  local system script home
  system="$(uname -s)"
  looks "${system}"
  case "$system-$(uname -m)" in
    Darwin-arm64) [ "$(sw_vers -productVersion | cut -d. -f1)" -ge 14 ] || die "macOS 14 or newer is needed" ;;
    Linux-x86_64|Linux-aarch64) ;;
    Darwin-*) die "this needs a Mac with Apple chip" ;;
    *) die "this works on a Mac with Apple chip and on Linux" ;;
  esac
  [ "$(id -u)" != 0 ] || die "please run this as your normal user, not as root"

  banner

  script="${BASH_SOURCE[0]:-}"   # empty when it comes through a pipe
  if [ -f "$script" ] && [ -f "$(dirname "$script")/kiste/server.py" ]; then
    home="$(cd "$(dirname "$script")" && pwd)"
  else
    home="${KISTE_HOME:-$HOME/kiste}"
  fi
  if [ "$system" = Darwin ]; then
    case "$home" in
      "$HOME/Documents"*|"$HOME/Desktop"*|"$HOME/Downloads"*|"$HOME/Library/Mobile Documents"*)
        die "macOS does not let services read $home. Move it, for example to ~/kiste" ;;
    esac
  fi
  export PATH="$HOME/.local/bin:/opt/homebrew/bin:/usr/local/bin:$PATH"

  if [ ! -f "$home/kiste/server.py" ]; then
    say "Getting the Kiste into $home"
    if [ "$system" = Darwin ] && [ "$(command -v git)" = /usr/bin/git ] && ! xcode-select -p >/dev/null 2>&1; then
      die "git is missing. Run this, then start again:  xcode-select --install"
    fi
    command -v git >/dev/null || die "git is missing. On Debian and Ubuntu:  sudo apt install git"
    [ ! -e "$home" ] || [ -z "$(ls -A "$home")" ] || die "$home already holds something else. Choose another folder:  export KISTE_HOME=..."
    git clone -q "$REPO" "$home"
  fi
  cd "$home"
  mkdir -p data
  if [ "${KISTE_WINDOW:-}" = 1 ] && ! grep -q KISTE_WINDOW kiste/terminal.py; then   # an older one cannot ask in a window
    work "The Kiste here is an older one, it gets the update" .venv/bin/python -m kiste update || true
    grep -q KISTE_WINDOW kiste/terminal.py || die "$home holds an older Kiste, and its update did not work. In a terminal: kiste update"
  fi

  if [ "$system" = Darwin ]; then
    # Company proxies such as Zscaler open encrypted connections and sign them with their own certificate. The Mac trusts
    # it, Python does not, so give Python what the Mac trusts.
    security find-certificate -a -p /System/Library/Keychains/SystemRootCertificates.keychain /Library/Keychains/System.keychain \
      > data/certificates.pem
    grep -q BEGIN data/certificates.pem || die "could not read the certificates of this Mac"
    export SSL_CERT_FILE="$home/data/certificates.pem" REQUESTS_CA_BUNDLE="$home/data/certificates.pem"
  fi

  command -v uv >/dev/null || work "uv, it gets Python and the packages" get_uv
  work "Python and packages" uv sync --frozen --no-dev --python 3.12

  [ "${KISTE_WINDOW:-}" != 1 ] || return 0   # the app goes on: client/desktop/src/installer.rs
  if { : </dev/tty; } 2>/dev/null; then   # through a pipe, the input is this script and not the keyboard
    exec .venv/bin/python -m kiste setup "$@" </dev/tty
  else
    exec .venv/bin/python -m kiste setup --yes "$@"
  fi
}

main "$@"   # last line: a download that broke off does nothing
