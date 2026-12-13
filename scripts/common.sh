# Shared helpers: ssh/scp to the QNX VM.
QSSH_OPTS=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o BatchMode=yes -o LogLevel=ERROR)
qssh() { ssh -p 2222 "${QSSH_OPTS[@]}" root@localhost "$@"; }
qscp() { scp -O -P 2222 "${QSSH_OPTS[@]}" "$@"; }
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
