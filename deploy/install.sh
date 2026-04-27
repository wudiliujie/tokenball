#!/usr/bin/env bash
# install.sh — install / upgrade the tokenball-server systemd service.
#
# Run from the repo root as root:
#   sudo bash deploy/install.sh
#
# The script is idempotent: re-running it upgrades the binary + config and
# restarts the service.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
INSTALL_ROOT="/opt/tokenball"
SERVICE_NAME="tokenball-server"
SERVICE_UNIT="/etc/systemd/system/${SERVICE_NAME}.service"
HEALTH_URL="http://127.0.0.1:8787/health"

log() { printf '[install] %s\n' "$*" >&2; }
die() { printf '[install] ERROR: %s\n' "$*" >&2; exit 1; }

if [[ "${EUID}" -ne 0 ]]; then
    die "must run as root (try: sudo bash deploy/install.sh)"
fi

BIN_SRC="${REPO_ROOT}/bin/tokenball-server"
CFG_SRC="${REPO_ROOT}/config/config.yaml"
PRICING_SRC="${REPO_ROOT}/config/pricing.yaml"
UNIT_SRC="${REPO_ROOT}/deploy/tokenball-server.service"

for f in "${BIN_SRC}" "${CFG_SRC}" "${PRICING_SRC}" "${UNIT_SRC}"; do
    [[ -f "${f}" ]] || die "missing file: ${f}"
done

log "creating ${INSTALL_ROOT} layout"
mkdir -p "${INSTALL_ROOT}" "${INSTALL_ROOT}/config" "${INSTALL_ROOT}/bin"

# Stop existing service before swapping the binary so the file isn't busy.
if systemctl is-active --quiet "${SERVICE_NAME}"; then
    log "stopping existing ${SERVICE_NAME} for upgrade"
    systemctl stop "${SERVICE_NAME}"
fi

log "installing binary -> ${INSTALL_ROOT}/tokenball-server"
install -m 0755 "${BIN_SRC}" "${INSTALL_ROOT}/tokenball-server"
# Keep a copy under bin/ for clarity; the service runs from the top-level path.
install -m 0755 "${BIN_SRC}" "${INSTALL_ROOT}/bin/tokenball-server"

log "installing config files -> ${INSTALL_ROOT}/config/"
install -m 0644 "${CFG_SRC}" "${INSTALL_ROOT}/config/config.yaml"
install -m 0644 "${PRICING_SRC}" "${INSTALL_ROOT}/config/pricing.yaml"

log "installing systemd unit -> ${SERVICE_UNIT}"
install -m 0644 "${UNIT_SRC}" "${SERVICE_UNIT}"

log "systemctl daemon-reload"
systemctl daemon-reload

log "enabling + starting ${SERVICE_NAME}"
systemctl enable --now "${SERVICE_NAME}"

# Give the process a moment to bind the socket and run initial scan.
sleep 2

log "verifying ${HEALTH_URL}"
if curl -fsS "${HEALTH_URL}" >/dev/null; then
    log "health check OK"
    log "service status:"
    systemctl --no-pager --full status "${SERVICE_NAME}" | head -n 12 || true
    log "done. tail logs with:  journalctl -u ${SERVICE_NAME} -f"
    exit 0
fi

log "health check FAILED — recent logs:"
journalctl -u "${SERVICE_NAME}" -n 50 --no-pager || true
die "tokenball-server is not responding on ${HEALTH_URL}"
