#!/usr/bin/env bash
# SQLNav — database di PROVA in container Podman (rootless).
# Porte esposte solo su 127.0.0.1. Credenziali di test, non usarle altrove.
# Contiene anche un server SSH di prova (porta 12222) collegato ai DB tramite la
# rete Podman "sqlnav-test", per provare i tunnel SSH.
#
#   dev/testdb.sh up       crea/avvia i container (al primo avvio carica i dati di esempio)
#   dev/testdb.sh status   stato dei container
#   dev/testdb.sh check    verifica che i DB rispondano e conta le righe
#   dev/testdb.sh sqlite   (ri)crea il file SQLite di esempio in dev/data/
#   dev/testdb.sh down     ferma i container (i dati restano nei volumi)
#   dev/testdb.sh reset    DISTRUTTIVO: rimuove container e volumi, poi ricrea tutto

set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
INIT="$DIR/init"
DATA="$DIR/data"

# Valori di default; si possono sovrascrivere in dev/.env (ignorato da git).
TEST_DB=sqlnav_test
TEST_USER=sqlnav
TEST_PASSWORD=sqlnav_test_pw
ROOT_PASSWORD=sqlnav_root_pw
MARIADB_IMAGE=docker.io/library/mariadb:11.4
MYSQL_IMAGE=docker.io/library/mysql:8.4
POSTGRES_IMAGE=docker.io/library/postgres:17
MARIADB_PORT=13306
MYSQL_PORT=13307
POSTGRES_PORT=15432
SSH_PORT=12222
SSH_USER=sqlnav
SSH_PASSWORD=sqlnav_ssh_pw
SSH_KEY_PASSPHRASE=sqlnav_key_pw
SSH_IMAGE=localhost/sqlnav-test-ssh:latest
NETWORK=sqlnav-test
# shellcheck disable=SC1091
[[ -f "$DIR/.env" ]] && source "$DIR/.env"

# Su macOS i container girano nella VM di Podman, che vede solo le cartelle in
# /Users: i file da montare si copiano lì. L'opzione Z (SELinux) non si applica.
MOUNT_OPTS=ro,Z
MOUNT_INIT=$INIT
MOUNT_SSH=$DATA/ssh
if [[ $(uname -s) == Darwin ]]; then
    MOUNT_OPTS=ro
    MOUNT_INIT=$HOME/Library/Caches/sqlnav-testdb/init
    MOUNT_SSH=$HOME/Library/Caches/sqlnav-testdb/ssh
    # Socket locale della VM: il collegamento SSH predefinito di Podman si
    # ferma se ~/.ssh/known_hosts contiene righe non valide.
    if [[ -z ${CONTAINER_HOST:-} ]]; then
        sock=$(podman machine inspect --format '{{.ConnectionInfo.PodmanSocket.Path}}' "${PODMAN_MACHINE:-sqlnav-test}" 2>/dev/null) || sock=
        if [[ ! -S $sock ]]; then
            echo "VM Podman non attiva. Creala con: podman machine init --cpus 4 --memory 3072 --disk-size 20 sqlnav-test" >&2
            echo "poi avviala con: podman machine start sqlnav-test" >&2
            exit 1
        fi
        export CONTAINER_HOST="unix://$sock"
    fi
fi

mount_files() {
    [[ $MOUNT_INIT == "$INIT" ]] && return 0
    mkdir -p "$MOUNT_INIT" "$MOUNT_SSH"
    cp -R "$INIT/" "$MOUNT_INIT/"
    cp "$DATA/ssh/authorized_keys" "$MOUNT_SSH/"
}

CONTAINERS=(sqlnav-mariadb sqlnav-mysql8 sqlnav-postgres sqlnav-ssh)

exists() { podman container exists "$1"; }

up_one() {
    local name=$1; shift
    if exists "$name" && ! podman inspect "$name" --format '{{range $k, $v := .NetworkSettings.Networks}}{{$k}} {{end}}' | grep -qw "$NETWORK"; then
        # Creato prima della rete di test: si ricrea. I dati restano nel volume.
        podman rm -f "$name" >/dev/null
        echo "ricreo:   $name (rete $NETWORK, dati conservati nel volume)"
    fi
    if exists "$name"; then
        podman start "$name" >/dev/null
        echo "avviato:  $name"
    else
        podman run -d --name "$name" --network "$NETWORK" "$@" >/dev/null
        echo "creato:   $name"
    fi
}

ssh_keys() {
    # Chiavi di PROVA: una senza passphrase e una con passphrase.
    local d="$DATA/ssh"
    mkdir -p "$d"
    [[ -f $d/id_test ]] || ssh-keygen -q -t ed25519 -N "" -C sqlnav-test -f "$d/id_test"
    [[ -f $d/id_test_pp ]] || ssh-keygen -q -t ed25519 -N "$SSH_KEY_PASSPHRASE" -C sqlnav-test-pp -f "$d/id_test_pp"
    cat "$d/id_test.pub" "$d/id_test_pp.pub" > "$d/authorized_keys"
    chmod 644 "$d/authorized_keys"
}

cmd_up() {
    podman network exists "$NETWORK" || podman network create "$NETWORK" >/dev/null
    ssh_keys
    mount_files
    if ! podman image exists "$SSH_IMAGE"; then
        podman build -q -t "$SSH_IMAGE" --build-arg SSH_USER="$SSH_USER" --build-arg SSH_PASSWORD="$SSH_PASSWORD" \
            "$DIR/containers/ssh" >/dev/null
        echo "immagine: $SSH_IMAGE"
    fi
    up_one sqlnav-mariadb \
        -p "127.0.0.1:${MARIADB_PORT}:3306" \
        -v sqlnav-mariadb-data:/var/lib/mysql \
        -v "$MOUNT_INIT/mysql:/docker-entrypoint-initdb.d:$MOUNT_OPTS" \
        -e MARIADB_ROOT_PASSWORD="$ROOT_PASSWORD" \
        -e MARIADB_DATABASE="$TEST_DB" \
        -e MARIADB_USER="$TEST_USER" \
        -e MARIADB_PASSWORD="$TEST_PASSWORD" \
        "$MARIADB_IMAGE"

    up_one sqlnav-mysql8 \
        -p "127.0.0.1:${MYSQL_PORT}:3306" \
        -v sqlnav-mysql8-data:/var/lib/mysql \
        -v "$MOUNT_INIT/mysql:/docker-entrypoint-initdb.d:$MOUNT_OPTS" \
        -e MYSQL_ROOT_PASSWORD="$ROOT_PASSWORD" \
        -e MYSQL_DATABASE="$TEST_DB" \
        -e MYSQL_USER="$TEST_USER" \
        -e MYSQL_PASSWORD="$TEST_PASSWORD" \
        "$MYSQL_IMAGE"

    up_one sqlnav-postgres \
        -p "127.0.0.1:${POSTGRES_PORT}:5432" \
        -v sqlnav-postgres-data:/var/lib/postgresql/data \
        -v "$MOUNT_INIT/postgres:/docker-entrypoint-initdb.d:$MOUNT_OPTS" \
        -e POSTGRES_DB="$TEST_DB" \
        -e POSTGRES_USER="$TEST_USER" \
        -e POSTGRES_PASSWORD="$TEST_PASSWORD" \
        "$POSTGRES_IMAGE"

    up_one sqlnav-ssh \
        -p "127.0.0.1:${SSH_PORT}:22" \
        -v "$MOUNT_SSH/authorized_keys:/home/$SSH_USER/.ssh/authorized_keys:$MOUNT_OPTS" \
        "$SSH_IMAGE"

    cmd_sqlite
}

cmd_status() {
    podman ps -a --filter name=sqlnav- --format 'table {{.Names}}\t{{.Status}}\t{{.Ports}}'
}

# Si collega via TCP: durante l'inizializzazione il server temporaneo del
# container ascolta solo sul socket, quindi la porta risponde solo a init finito.
wait_for() { # $1 = descrizione, resto = comando
    local what=$1; shift
    for _ in $(seq 1 60); do
        if "$@" >/dev/null 2>&1; then return 0; fi
        sleep 2
    done
    echo "TIMEOUT in attesa di $what" >&2
    return 1
}

COUNT_SQL="SELECT (SELECT COUNT(*) FROM clienti) AS clienti, (SELECT COUNT(*) FROM prodotti) AS prodotti, (SELECT COUNT(*) FROM ordini) AS ordini, (SELECT COUNT(*) FROM righe_ordine) AS righe"

cmd_check() {
    for c in sqlnav-mariadb sqlnav-mysql8; do
        local client=mysql
        [[ $c == sqlnav-mariadb ]] && client=mariadb
        wait_for "$c" podman exec "$c" "$client" -h127.0.0.1 -u"$TEST_USER" -p"$TEST_PASSWORD" "$TEST_DB" -e "SELECT COUNT(*) FROM righe_ordine"
        echo "== $c: $(podman exec "$c" "$client" -N -h127.0.0.1 -u"$TEST_USER" -p"$TEST_PASSWORD" "$TEST_DB" -e 'SELECT VERSION()' 2>/dev/null)"
        podman exec "$c" "$client" -h127.0.0.1 -u"$TEST_USER" -p"$TEST_PASSWORD" "$TEST_DB" -e "$COUNT_SQL" 2>/dev/null
    done
    wait_for sqlnav-postgres podman exec sqlnav-postgres psql -h 127.0.0.1 -U "$TEST_USER" -d "$TEST_DB" -c "SELECT COUNT(*) FROM vendite.righe_ordine"
    echo "== sqlnav-postgres: $(podman exec sqlnav-postgres psql -At -h 127.0.0.1 -U "$TEST_USER" -d "$TEST_DB" -c 'SHOW server_version')"
    podman exec sqlnav-postgres psql -h 127.0.0.1 -U "$TEST_USER" -d "$TEST_DB" -c "SET search_path = vendite; $COUNT_SQL"
    echo "== sqlnav-ssh: porta 127.0.0.1:${SSH_PORT}, utente ${SSH_USER}"
    podman exec sqlnav-ssh sh -c 'nc -z sqlnav-mariadb 3306 && nc -z sqlnav-mysql8 3306 && nc -z sqlnav-postgres 5432' \
        && echo "   i tre DB sono raggiungibili dal server SSH" || echo "   ATTENZIONE: DB non raggiungibili dal server SSH"
    if [[ -f "$DATA/sqlnav_test.sqlite" ]] && command -v sqlite3 >/dev/null; then
        echo "== SQLite: $DATA/sqlnav_test.sqlite"
        sqlite3 -header -column "$DATA/sqlnav_test.sqlite" "$COUNT_SQL"
    fi
}

cmd_sqlite() {
    if ! command -v sqlite3 >/dev/null; then
        echo "sqlite3 non installato: salto il file SQLite" >&2
        return 0
    fi
    mkdir -p "$DATA"
    rm -f "$DATA/sqlnav_test.sqlite"
    sqlite3 "$DATA/sqlnav_test.sqlite" < "$INIT/sqlite/01-schema-dati.sql"
    echo "creato:   $DATA/sqlnav_test.sqlite"
}

cmd_down() {
    for c in "${CONTAINERS[@]}"; do
        exists "$c" && podman stop "$c" >/dev/null && echo "fermato:  $c"
    done
    return 0
}

cmd_reset() {
    read -r -p "Rimuovo container e volumi dei DB di PROVA SQLNav. Confermi? [s/N] " ans
    [[ $ans == [sS] ]] || { echo "Annullato."; return 1; }
    for c in "${CONTAINERS[@]}"; do
        exists "$c" && podman rm -f "$c" >/dev/null && echo "rimosso:  $c"
    done
    podman image exists "$SSH_IMAGE" && podman rmi "$SSH_IMAGE" >/dev/null && echo "rimossa:  immagine $SSH_IMAGE"
    for v in sqlnav-mariadb-data sqlnav-mysql8-data sqlnav-postgres-data; do
        podman volume exists "$v" && podman volume rm "$v" >/dev/null && echo "rimosso:  volume $v"
    done
    cmd_up
}

case "${1:-}" in
    up) cmd_up ;;
    status) cmd_status ;;
    check) cmd_check ;;
    sqlite) cmd_sqlite ;;
    down) cmd_down ;;
    reset) cmd_reset ;;
    *) sed -n '2,12p' "$0"; exit 1 ;;
esac
