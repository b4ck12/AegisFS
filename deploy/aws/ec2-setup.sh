#!/usr/bin/env bash
# Provision Ubuntu 22.04/24.04 AWS EC2 instance(s) for AegisFS 2.0 (Scenario 6).
# Recommended AWS Region from Vietnam: ap-southeast-1 (Singapore) for low RTT (~35-50 ms).
#
# Usage:
#   # Budget mode (1 EC2 running Coordinator + 3 Storage containers via Docker Compose):
#   sudo ./deploy/aws/ec2-setup.sh --mode single --host <ec2-public-dns> --ip <ec2-public-ip>
#
#   # Multi-EC2 mode (1 EC2 Coordinator + 3 separate EC2 Storage Nodes in same AZ):
#   sudo ./deploy/aws/ec2-setup.sh --mode coordinator --host aegisfs.systems --ip <ec2-public-ip> [--letsencrypt --email <you@usth.edu.vn>]
#   sudo ./deploy/aws/ec2-setup.sh --mode storage --node-id storage-1 --storage-ip <this-ec2-private-ip> --coord-ip <coord-private-ip> --port 9101

set -euo pipefail

MODE="single"
PUBLIC_HOST=""
PUBLIC_IP=""
NODE_ID="storage-1"
STORAGE_IP=""
COORD_IP="127.0.0.1"
STORAGE_PORT="9101"
USE_LETSENCRYPT=0
LE_EMAIL=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --mode)         MODE="$2"; shift 2 ;;
        --host)         PUBLIC_HOST="$2"; shift 2 ;;
        --ip)           PUBLIC_IP="$2"; shift 2 ;;
        --node-id)      NODE_ID="$2"; shift 2 ;;
        --storage-ip)   STORAGE_IP="$2"; shift 2 ;;
        --coord-ip)     COORD_IP="$2"; shift 2 ;;
        --port)         STORAGE_PORT="$2"; shift 2 ;;
        --letsencrypt)  USE_LETSENCRYPT=1; shift 1 ;;
        --email)        LE_EMAIL="$2"; shift 2 ;;
        *)
            echo "Unknown argument: $1" >&2
            exit 1
            ;;
    esac
done

echo "=== [1/4] Installing C11 build toolchain & runtime packages ==="
apt-get update -y
apt-get install -y --no-install-recommends \
    build-essential gcc make git curl openssl ca-certificates \
    libsqlite3-dev libssl-dev sqlite3

if [[ "${MODE}" == "single" ]]; then
    if ! command -v docker >/dev/null 2>&1; then
        echo "=== Installing Docker Engine & Compose plugin ==="
        apt-get install -y --no-install-recommends docker.io docker-compose-v2
        systemctl enable --now docker
    fi
fi

echo "=== [2/4] Preparing /var/lib/aegisfs data directory ==="
mkdir -p /var/lib/aegisfs

if [[ "${MODE}" == "single" || "${MODE}" == "coordinator" ]]; then
    if [[ -z "${PUBLIC_HOST}" ]]; then
        PUBLIC_HOST="$(curl -s --max-time 2 http://169.254.169.254/latest/meta-data/public-hostname || hostname -f)"
    fi
    if [[ -z "${PUBLIC_IP}" ]]; then
        PUBLIC_IP="$(curl -s --max-time 2 http://169.254.169.254/latest/meta-data/public-ipv4 || echo 127.0.0.1)"
    fi

    echo "=== [3/4] Preparing TLS certs & bearer token (host=${PUBLIC_HOST}, ip=${PUBLIC_IP}) ==="
    mkdir -p /etc/aegisfs/certs
    if [[ "${USE_LETSENCRYPT}" -eq 1 ]]; then
        apt-get install -y --no-install-recommends certbot
        if [[ -n "${LE_EMAIL}" ]]; then
            certbot certonly --standalone --non-interactive --agree-tos --email "${LE_EMAIL}" -d "${PUBLIC_HOST}"
        else
            certbot certonly --standalone --non-interactive --agree-tos --register-unsafely-without-email -d "${PUBLIC_HOST}"
        fi
        CERT_PATH="/etc/letsencrypt/live/${PUBLIC_HOST}/fullchain.pem"
        KEY_PATH="/etc/letsencrypt/live/${PUBLIC_HOST}/privkey.pem"
        CA_HINT="/etc/ssl/certs/ca-certificates.crt"
    else
        bash deploy/aws/gen-tls.sh "${PUBLIC_HOST}" "${PUBLIC_IP}" /etc/aegisfs/certs
        CERT_PATH="/etc/aegisfs/certs/server.crt"
        KEY_PATH="/etc/aegisfs/certs/server.key"
        CA_HINT="/etc/aegisfs/certs/ca.crt"
    fi

    TOKEN="$(openssl rand -hex 24)"
    cat > /etc/aegisfs/coord.env <<EOF
AEGIS_BIND_IP=0.0.0.0
AEGIS_PORT=9000
AEGIS_COORD_PORT=9000
AEGIS_HTTP_PORT=8080
AEGIS_DATA_DIR=/var/lib/aegisfs
AEGIS_CLIENT_TOKEN=${TOKEN}
AEGIS_TLS_ENABLE=1
AEGIS_TLS_ENABLED=1
AEGIS_TLS_CERT=${CERT_PATH}
AEGIS_TLS_KEY=${KEY_PATH}
EOF
    chmod 600 /etc/aegisfs/coord.env

    echo "=== [4/4] Building AegisFS binaries ==="
    make all

    echo ""
    echo "Coordinator setup complete!"
    echo "  Secrets saved to: /etc/aegisfs/coord.env (chmod 600)"
    echo "  CA cert path for clients/storage: ${CA_HINT}"
    echo ""
    echo "Start Coordinator:"
    echo "  set -a; source /etc/aegisfs/coord.env; set +a"
    echo "  ./bin/aegis-coordinator"
    echo ""
    echo "Configure each client laptop:"
    echo "  export AEGIS_COORD_HOST=${PUBLIC_HOST}"
    echo "  export AEGIS_COORD_PORT=9000"
    echo "  export AEGIS_TLS_ENABLE=1"
    echo "  export AEGIS_TLS_ENABLED=1"
    echo "  export AEGIS_TLS_CA=${CA_HINT}"
    echo "  export AEGIS_CLIENT_TOKEN=${TOKEN}"
    echo "  export AEGIS_COORD_HTTP_URL=https://${PUBLIC_HOST}:8080"
    echo "  ./bin/aegis-client daemon --ui-port 8081"
elif [[ "${MODE}" == "storage" ]]; then
    if [[ -z "${STORAGE_IP}" ]]; then
        STORAGE_IP="$(hostname -I | awk '{print $1}')"
    fi
    echo "=== [3/4] Writing Storage Node config (${NODE_ID} @ ${STORAGE_IP}:${STORAGE_PORT}) ==="
    mkdir -p /etc/aegisfs
    cat > /etc/aegisfs/storage.env <<EOF
AEGIS_BIND_IP=0.0.0.0
AEGIS_NODE_ID=${NODE_ID}
AEGIS_STORAGE_HOST=${STORAGE_IP}
AEGIS_STORAGE_PORT=${STORAGE_PORT}
AEGIS_PORT=${STORAGE_PORT}
AEGIS_COORD_HOST=${COORD_IP}
AEGIS_COORD_PORT=9000
AEGIS_DATA_DIR=/var/lib/aegisfs
# Set AEGIS_TLS_ENABLED=1 and AEGIS_TLS_CA if Coordinator has TLS enabled:
AEGIS_TLS_ENABLE=1
AEGIS_TLS_ENABLED=1
AEGIS_TLS_CA=/etc/ssl/certs/ca-certificates.crt
# Copy AEGIS_CLIENT_TOKEN from Coordinator /etc/aegisfs/coord.env before starting:
AEGIS_CLIENT_TOKEN=REPLACE_WITH_COORD_TOKEN
EOF
    chmod 600 /etc/aegisfs/storage.env

    echo "=== [4/4] Building aegis-storage ==="
    make bin/aegis-storage
    echo "Storage Node ready! Edit AEGIS_CLIENT_TOKEN in /etc/aegisfs/storage.env, then run:"
    echo "  set -a; source /etc/aegisfs/storage.env; set +a && ./bin/aegis-storage"
else
    echo "Unsupported --mode '${MODE}'. Use: single | coordinator | storage" >&2
    exit 1
fi
