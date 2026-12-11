#!/bin/sh
set -eu
umask 077

project=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
target=${1:-aliyun}
host=${2:-$(ssh -G -- "$target" 2>/dev/null | awk '$1 == "hostname" {print $2; exit}')}
port=${3:-8443}
case "$target" in ""|-*|*[!A-Za-z0-9._-]*) printf 'Use an SSH config alias.\n' >&2; exit 2 ;; esac
case "$host" in ""|*[!A-Za-z0-9.-]*) printf 'Use a DNS name or an IPv4 address for TLS.\n' >&2; exit 2 ;; esac
case "$port" in ""|*[!0-9]*) printf 'Invalid port.\n' >&2; exit 2 ;; esac
if [ "${#port}" -gt 5 ] || [ "$port" -lt 1024 ] || [ "$port" -gt 65535 ]; then
    printf 'Use a port between 1024 and 65535.\n' >&2; exit 2
fi

state=${XDG_STATE_HOME:-"$HOME/.local/state"}/unitodo-deploy/$target
mkdir -p "$state"
chmod 700 "$state"
if [ ! -f "$state/ca.pem" ]; then
    openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -sha256 -days 3650 \
        -subj '/CN=UniTodo private CA' -addext 'basicConstraints=critical,CA:TRUE,pathlen:0' \
        -addext 'keyUsage=critical,keyCertSign,cRLSign' \
        -keyout "$state/ca-key.pem" -out "$state/ca.pem" 2>"$state/openssl.log"
fi
if ! openssl x509 -checkend 2592000 -in "$state/server.pem" -noout >/dev/null 2>&1 ||
   ! (openssl x509 -in "$state/server.pem" -checkhost "$host" -noout 2>/dev/null |
       grep -q 'does match' || openssl x509 -in "$state/server.pem" -checkip "$host" -noout 2>/dev/null |
       grep -q 'does match'); then
    case "$host" in *[!0-9.]*) san=DNS:$host ;; *) san=IP:$host ;; esac
    openssl req -new -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -sha256 \
        -subj "/CN=$host" -keyout "$state/server-key.pem" -out "$state/server.csr" 2>"$state/openssl.log"
    cat > "$state/server.ext" <<CERT
basicConstraints=critical,CA:FALSE
keyUsage=critical,digitalSignature
extendedKeyUsage=serverAuth
subjectAltName=$san,IP:127.0.0.1,DNS:localhost
CERT
    openssl x509 -req -in "$state/server.csr" -CA "$state/ca.pem" -CAkey "$state/ca-key.pem" \
        -set_serial "0x$(openssl rand -hex 16)" -days 730 -sha256 -extfile "$state/server.ext" \
        -out "$state/server.pem" 2>>"$state/openssl.log"
fi

ssh -o BatchMode=yes -- "$target" 'umask 077; mkdir -p "$HOME/.local/share/unitodo-server/source" "$HOME/.config/systemd/user"'
tar -C "$project" -cf - CMakeLists.txt core server | ssh -o BatchMode=yes -- "$target" \
    'umask 077; tar -xf - -C "$HOME/.local/share/unitodo-server/source"'
tar -C "$state" -cf - server.pem server-key.pem | ssh -o BatchMode=yes -- "$target" \
    'umask 077; tar -xmf - -C "$HOME/.local/share/unitodo-server"'

ssh -o BatchMode=yes -- "$target" sh -s -- "$port" <<'REMOTE'
set -eu
umask 077
port=$1
root="$HOME/.local/share/unitodo-server"
openssl_root="$HOME/.local/share/unitodo-build/openssl"
set -- -S "$root/source" -B "$root/build" -DCMAKE_BUILD_TYPE=Release -DUNITODO_CLI=OFF \
    -DUNITODO_DESKTOP=OFF -DUNITODO_SERVER=ON -DUNITODO_BUNDLED_SQLITE=ON -DBUILD_TESTING=OFF
if [ -f "$openssl_root/lib/libssl.a" ]; then
    set -- "$@" "-DOPENSSL_ROOT_DIR=$openssl_root" -DOPENSSL_USE_STATIC_LIBS=ON
fi
bundles="$HOME/.local/share/unitodo-build"
if [ -s "$bundles/sqlite.zip" ] && [ -s "$bundles/json.tar.gz" ] &&
   [ -s "$bundles/cli11.tar.gz" ] && [ -s "$bundles/httplib.tar.gz" ]; then
    for dep in json cli11 httplib; do
        mkdir -p "$root/deps/$dep"
        tar -xzf "$bundles/$dep.tar.gz" --strip-components=1 -C "$root/deps/$dep"
    done
    mkdir -p "$root/deps/sqlite"
    unzip -q -o "$bundles/sqlite.zip" -d "$root/deps/sqlite"
    set -- "$@" "-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON=$root/deps/json" \
        "-DFETCHCONTENT_SOURCE_DIR_CLI11=$root/deps/cli11" "-DFETCHCONTENT_SOURCE_DIR_HTTPLIB=$root/deps/httplib" \
        "-DFETCHCONTENT_SOURCE_DIR_SQLITE_AMALGAMATION=$root/deps/sqlite/sqlite-amalgamation-3500400"
fi
cmake "$@"
cmake --build "$root/build" --parallel 1
install -m 700 -s "$root/build/todod" "$root/todod.new"
mv "$root/todod.new" "$root/todod"
if [ ! -s "$root/token" ]; then
    openssl rand -hex 32 > "$root/token.new"
    mv "$root/token.new" "$root/token"
fi
cat > "$HOME/.config/systemd/user/unitodo.service" <<UNIT
[Unit]
Description=UniTodo sync server
After=network.target

[Service]
WorkingDirectory=%h/.local/share/unitodo-server
ExecStart=%h/.local/share/unitodo-server/todod --listen 0.0.0.0 --port $port --db %h/.local/share/unitodo-server/cloud.sqlite3 --token-file %h/.local/share/unitodo-server/token --cert %h/.local/share/unitodo-server/server.pem --key %h/.local/share/unitodo-server/server-key.pem
Restart=on-failure
RestartSec=3
NoNewPrivileges=true
UMask=0077

[Install]
WantedBy=default.target
UNIT
systemctl --user daemon-reload
systemctl --user enable unitodo.service
systemctl --user restart unitodo.service
sleep 1
systemctl --user is-active unitodo.service
REMOTE

ssh -o BatchMode=yes -- "$target" 'cat "$HOME/.local/share/unitodo-server/token"' > "$state/token.new"
mv "$state/token.new" "$state/token"
printf 'https://%s:%s\n' "$host" "$port" > "$state/url"
printf 'Pairing material saved in %s\n' "$state"
if curl --noproxy '*' --cacert "$state/ca.pem" --connect-timeout 5 -fsS "https://$host:$port/health"; then
    printf '\n'
else
    printf 'The service is running over SSH. Public HTTPS is not reachable on TCP %s.\n' "$port" >&2
fi
