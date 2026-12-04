#!/usr/bin/env bash
# Generate a private Root CA and Server TLS certificate (with SANs) for AegisFS 2.0.
# Usage:
#   ./deploy/aws/gen-tls.sh <public-dns-or-hostname> [public-ip] [out-dir]
# Example (AWS EC2 Singapore):
#   ./deploy/aws/gen-tls.sh ec2-13-212-10-20.ap-southeast-1.compute.amazonaws.com 13.212.10.20
# Example (LAN 2 laptops):
#   ./deploy/aws/gen-tls.sh aegisfs-lan.local 192.168.1.50
#
# SECURITY: Never commit generated *.key / *.crt / *.pem files to Git!

set -euo pipefail

HOST_DNS="${1:-localhost}"
HOST_IP="${2:-127.0.0.1}"
OUT_DIR="${3:-deploy/aws/certs}"

mkdir -p "${OUT_DIR}"

CA_KEY="${OUT_DIR}/ca.key"
CA_CRT="${OUT_DIR}/ca.crt"
SRV_KEY="${OUT_DIR}/server.key"
SRV_CSR="${OUT_DIR}/server.csr"
SRV_CRT="${OUT_DIR}/server.crt"
EXT_CFG="${OUT_DIR}/server_san.cnf"

echo "[1/4] Generating 2048-bit Root CA key & certificate..."
openssl genrsa -out "${CA_KEY}" 2048 2>/dev/null
chmod 600 "${CA_KEY}"
openssl req -x509 -new -nodes -key "${CA_KEY}" -sha256 -days 365 \
    -subj "/CN=AegisFS-2.0-Root-CA/O=USTH-Distributed-Systems" \
    -out "${CA_CRT}"

echo "[2/4] Generating Server private key & CSR (CN=${HOST_DNS})..."
openssl genrsa -out "${SRV_KEY}" 2048 2>/dev/null
chmod 600 "${SRV_KEY}"
openssl req -new -key "${SRV_KEY}" \
    -subj "/CN=${HOST_DNS}/O=AegisFS-Coordinator" \
    -out "${SRV_CSR}"

cat > "${EXT_CFG}" <<EOF
authorityKeyIdentifier=keyid,issuer
basicConstraints=CA:FALSE
keyUsage = digitalSignature, keyEncipherment
extendedKeyUsage = serverAuth
subjectAltName = @alt_names

[alt_names]
DNS.1 = ${HOST_DNS}
DNS.2 = localhost
IP.1  = ${HOST_IP}
IP.2  = 127.0.0.1
EOF

echo "[3/4] Signing Server certificate with Root CA..."
openssl x509 -req -in "${SRV_CSR}" \
    -CA "${CA_CRT}" -CAkey "${CA_KEY}" -CAcreateserial \
    -out "${SRV_CRT}" -days 365 -sha256 -extfile "${EXT_CFG}"

rm -f "${SRV_CSR}" "${EXT_CFG}" "${OUT_DIR}/ca.srl"

echo "[4/4] Verifying certificate chain..."
openssl verify -CAfile "${CA_CRT}" "${SRV_CRT}"

echo ""
echo "TLS certificates generated in: ${OUT_DIR}"
echo "  Coordinator needs: ${SRV_CRT} + ${SRV_KEY} (keep server.key secret!)"
echo "  Client laptops need: ${CA_CRT} ONLY (copy ca.crt safely to each client)"
