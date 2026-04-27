# Multi-stage build: golang:1.24-alpine compiles a static, CGO-free binary;
# distroless/static-debian12:nonroot runs it as the non-root user. Final image
# carries no shell / no package manager — keep it small and tamper-resistant.

FROM golang:1.24-alpine AS build
WORKDIR /src
COPY go.mod go.sum ./
RUN go mod download
COPY . .
ENV CGO_ENABLED=0 GOOS=linux GOARCH=amd64
RUN go build -trimpath -ldflags="-s -w" -o /out/tokenball-server ./cmd/tokenball-server

FROM gcr.io/distroless/static-debian12:nonroot AS runtime
WORKDIR /
COPY --from=build /out/tokenball-server /tokenball-server
COPY --from=build /src/config/config.yaml  /etc/tokenball/config.yaml
COPY --from=build /src/config/pricing.yaml /etc/tokenball/pricing.yaml
EXPOSE 8787
USER nonroot:nonroot
# HEALTHCHECK is intentionally omitted: distroless ships no wget/curl.
# docker-compose / k8s probes invoke the binary's own --health-check flag
# (see deploy/docker-compose.yml).
ENTRYPOINT ["/tokenball-server", "--config", "/etc/tokenball/config.yaml"]
