#!/bin/sh
set -eu
todo=$1
server=$2
scratch=$(mktemp -d)
pid=
trap 'if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi; rm -rf "$scratch"' EXIT
export UNITODO_HOME="$scratch/one"
umask 077
printf '%s\n' test-only-token-000000000000000000000000 > "$scratch/token"
port=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
"$server" --port "$port" --db "$scratch/server.sqlite3" --token-file "$scratch/token" > "$scratch/server.log" 2>&1 &
pid=$!
url=http://127.0.0.1:$port
for attempt in 1 2 3 4 5 6 7 8 9 10; do
    if curl -fsS "$url/health" >/dev/null 2>&1; then break; fi
    sleep 0.15
done
test "$(curl -s -o /dev/null -w '%{http_code}' --data "{}" "$url/api/v1/sync")" = 401
"$todo" config set "$url" --token-stdin < "$scratch/token"
id=$("$todo" add '离线任务' --tag research --tag work)
"$todo" sync
"$todo" --data-dir "$scratch/two" config set "$url" --token-stdin < "$scratch/token"
"$todo" --data-dir "$scratch/two" sync
"$todo" --data-dir "$scratch/two" done "$id"
"$todo" edit "$id" '云端同步'
"$todo" --data-dir "$scratch/two" sync
"$todo" sync
test "$("$todo" export --md)" = '- [x] 云端同步'
"$todo" rm "$id"
"$todo" sync
"$todo" --data-dir "$scratch/two" sync
test -z "$("$todo" --data-dir "$scratch/two" export --md)"
