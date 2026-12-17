#!/bin/sh
# Opens the panel on the statsrv host through an SSH tunnel, only while this
# runs: it starts statsrv-web there, and stops it on Ctrl-C or when the
# connection drops. Nothing on the host listens beyond 127.0.0.1.
#
# Usage: ./open-remote.sh user@statsrv-host [local port, default 47919]
set -eu
if [ $# -lt 1 ]; then
    echo "usage: $0 user@statsrv-host [local-port]" >&2
    exit 2
fi
host=$1
port=${2:-47919}
echo "Opening the panel on $host at http://localhost:$port/ (Ctrl-C to close it)"
exec ssh -t -o ExitOnForwardFailure=yes -L "$port:127.0.0.1:47911" "$host" '
    stop() { sudo systemctl stop statsrv-web; echo; echo "panel stopped"; exit 0; }
    sudo systemctl start statsrv-web || exit 1
    trap stop INT HUP TERM
    echo "panel started"
    cat >/dev/null  # until the connection closes
    stop'
