# TokenBall server — deployment

This directory contains everything needed to run `tokenball-server` as a
systemd-managed Linux service under `/opt/tokenball`.

## Prerequisites

- Linux with systemd
- `curl` (for the health-check step in `install.sh`)
- `root` privileges (data source `/root/.claude/projects/` lives under root)
- A pre-built Linux binary at `bin/tokenball-server`. Build it from the repo
  root with:

  ```bash
  GOOS=linux GOARCH=amd64 go build -o bin/tokenball-server ./cmd/tokenball-server
  ```

## Install / upgrade

From the repo root:

```bash
sudo bash deploy/install.sh
```

The script will:

1. Create `/opt/tokenball/{,config,bin}`.
2. Copy `bin/tokenball-server` to `/opt/tokenball/tokenball-server` (and a
   redundant copy to `/opt/tokenball/bin/`).
3. Copy `config/config.yaml` and `config/pricing.yaml` to
   `/opt/tokenball/config/`.
4. Install `deploy/tokenball-server.service` to
   `/etc/systemd/system/tokenball-server.service`.
5. `systemctl daemon-reload && systemctl enable --now tokenball-server`.
6. Wait 2 seconds then `curl http://127.0.0.1:8787/health`.
7. On failure, dump the last 50 journal lines for triage.

The script is idempotent — re-running it stops the running service, swaps the
binary + config, and restarts cleanly.

## Service layout

```
/opt/tokenball/
├── tokenball-server          # the binary used by ExecStart
├── bin/tokenball-server      # backup copy
└── config/
    ├── config.yaml
    └── pricing.yaml

/etc/systemd/system/tokenball-server.service
```

## Configuration (`/opt/tokenball/config/config.yaml`)

| Field               | Default                  | Notes                                                                      |
| ------------------- | ------------------------ | -------------------------------------------------------------------------- |
| `data_dir`          | `/root/.claude/projects` | Where Claude Code writes JSONL session files.                              |
| `listen_addr`       | `0.0.0.0:8787`           | HTTP listen address. Open this port to your client LAN.                    |
| `scan_interval_sec` | `60`                     | Background scan ticker.                                                    |
| `pricing_path`      | `config/pricing.yaml`    | Path is resolved relative to the working dir.                              |
| `log_level`         | `info`                   |                                                                            |
| `timezone`          | `Asia/Shanghai`          | Used to compute "today" (00:00 boundary).                                  |
| `auth_token`        | `""` (disabled)          | When non-empty, all `/api/*` routes require `X-TokenBall-Auth: <token>`.   |
| `cold_start_days`   | `7`                      | Buckets retained for N days (incl. today). 0 keeps only today.             |

### Environment variable overrides

Every YAML field above has an env-var counterpart that wins if set:

| Env var                       | YAML field          |
| ----------------------------- | ------------------- |
| `TOKENBALL_DATA_DIR`          | `data_dir`          |
| `TOKENBALL_LISTEN_ADDR`       | `listen_addr`       |
| `TOKENBALL_SCAN_INTERVAL_SEC` | `scan_interval_sec` |
| `TOKENBALL_PRICING_PATH`      | `pricing_path`      |
| `TOKENBALL_LOG_LEVEL`         | `log_level`         |
| `TOKENBALL_TZ`                | `timezone`          |
| `TOKENBALL_AUTH_TOKEN`        | `auth_token`        |
| `TOKENBALL_COLD_START_DAYS`   | `cold_start_days`   |

After editing, restart:

```bash
sudo systemctl restart tokenball-server
```

## Hot-reload the price table

`pricing.yaml` is watched on a 10-second mtime poll, so a price change takes
effect without a restart:

```bash
sudo $EDITOR /opt/tokenball/config/pricing.yaml
# wait up to ~10s; next /api/usage/today reflects the new prices
```

If the file is corrupt at reload time, the loader keeps using the previously
loaded prices and logs a warning to journald.

## Common operations

```bash
# Status
systemctl status tokenball-server

# Start / stop / restart
sudo systemctl start tokenball-server
sudo systemctl stop tokenball-server
sudo systemctl restart tokenball-server

# Live logs
journalctl -u tokenball-server -f

# Recent logs
journalctl -u tokenball-server -n 100 --no-pager
```

## Endpoints

Once the service is up, the following are reachable on the host:

| Endpoint                                 | Auth | Description                                                                |
| ---------------------------------------- | ---- | -------------------------------------------------------------------------- |
| `GET /` and `GET /panel`                 |  no  | Self-contained Web 面板（暗色主题，SVG 趋势图，60s 自动刷新）。            |
| `GET /health`                            |  no  | Liveness + version + last scan info.                                       |
| `GET /metrics`                           |  no  | Prometheus exposition (`text/plain; version=0.0.4`).                       |
| `GET /api/usage/today`                   |  yes | Aggregated usage for the current local-tz day.                             |
| `GET /api/usage/summary?date=YYYY-MM-DD` |  yes | Aggregated usage for an arbitrary day (returns 400 on bad input).          |
| `GET /api/usage/models?date=YYYY-MM-DD`  |  yes | Per-model breakdown only (no totals); narrower view for model-distribution UIs. |

"Auth: yes" rows enforce the `X-TokenBall-Auth` header **only when** `auth_token` is set; otherwise they're open.

### Prometheus scrape (minimal)

`/metrics` deliberately bypasses auth so a scraper inside your network can pull
without a shared secret. Restrict via `listen_addr` binding / network ACLs /
firewall instead.

```yaml
# prometheus.yml
scrape_configs:
  - job_name: tokenball
    metrics_path: /metrics
    scrape_interval: 30s
    static_configs:
      - targets: ['<server-ip>:8787']
```

## Accessing from a Windows client

Replace `<server-ip>` with the server's reachable IP (LAN or VPN). Ensure
firewall rules allow inbound TCP `8787`.

```
http://<server-ip>:8787/health
http://<server-ip>:8787/api/usage/today
http://<server-ip>:8787/api/usage/summary?date=2026-04-22
```

PowerShell quick test:

```powershell
curl.exe http://<server-ip>:8787/api/usage/today
# or
Invoke-RestMethod http://<server-ip>:8787/api/usage/today
```

## Docker 部署

仓库提供了一个 multi-stage Dockerfile（`golang:1.24-alpine` 编译 → `gcr.io/distroless/static-debian12:nonroot` 运行）和一份 `docker-compose.yml`。最终镜像无 shell / 无包管理器，以非 root 身份运行，体积 < 30 MB。

> 本机当前没有 docker daemon，下面的 build 命令未在本仓库验证；请在装有 docker / podman 的目标主机上执行。

### Build & run（compose 推荐）

```bash
# 在仓库根目录
docker compose -f deploy/docker-compose.yml up -d --build

# 健康检查
curl http://127.0.0.1:8787/health
curl http://127.0.0.1:8787/         # Web 面板（HTML）
```

### Build & run（手动 docker）

```bash
docker build -t tokenball-server:0.2.0 -f deploy/Dockerfile .
docker run -d --name tokenball-server \
  -p 8787:8787 \
  -v /root/.claude:/data/.claude:ro \
  -e TOKENBALL_DATA_DIR=/data/.claude/projects \
  tokenball-server:0.2.0
```

### Mount / 端口

| 项目 | 默认 | 说明 |
| ---- | ---- | ---- |
| `:8787` | 容器内监听端口 | 通过 `-p` 暴露到宿主 |
| `/data/.claude` | 数据目录挂载点 | 把宿主 `~/.claude` 只读挂入；通过 `TOKENBALL_DATA_DIR` 指向 `projects/` 子目录 |
| `/etc/tokenball/config.yaml` | 镜像内默认配置 | 想改就 mount 自己的 config 目录到 `/etc/tokenball:ro` |
| `/etc/tokenball/pricing.yaml` | 镜像内默认价格表 | 同上；mtime 热加载在容器内同样生效 |

### Health check

distroless 镜像里没有 `wget`/`curl`，所以容器健康检查复用了二进制自带的 `--health-check` flag——它对 `--health-url`（默认 `http://127.0.0.1:8787/health`）发一次 GET，200 退 0、其他退 1。compose 文件已配好，无需改动：

```yaml
healthcheck:
  test: ["CMD", "/tokenball-server", "--health-check", "--health-url", "http://127.0.0.1:8787/health"]
  interval: 30s
  timeout: 5s
  retries: 3
```

本机直接验证（systemd 跑着的服务也能用）：

```bash
/opt/tokenball/tokenball-server --health-check                        # exit 0
/opt/tokenball/tokenball-server --health-check --health-url \
  http://127.0.0.1:18787/health                                       # exit 1
```

## Uninstall

```bash
sudo systemctl disable --now tokenball-server
sudo rm -f /etc/systemd/system/tokenball-server.service
sudo systemctl daemon-reload
sudo rm -rf /opt/tokenball
```

## Security note

The unit ships with `User=root` because the JSONL data source is under
`/root/.claude/projects/`. If you can relocate (or symlink) the data dir under
a dedicated unprivileged user's home, change the unit to:

```
User=tokenball
Group=tokenball
```

and tighten further with `ProtectSystem=strict`, `ProtectHome=read-only`,
`PrivateTmp=true`. This is intentionally not done by default to avoid
silent permission failures on first install.
