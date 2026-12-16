FROM golang:1.25-bookworm AS build
WORKDIR /src
COPY go.mod go.sum ./
RUN go mod download
COPY worker ./worker
RUN CGO_ENABLED=0 go build -buildvcs=false -trimpath -ldflags="-s -w" -o /out/workspace-worker ./worker/cmd/worker

FROM debian:bookworm-slim
COPY --from=build /etc/ssl/certs/ca-certificates.crt /etc/ssl/certs/ca-certificates.crt
COPY --from=build /out/workspace-worker /usr/local/bin/workspace-worker
USER 10002:10002
ENTRYPOINT ["/usr/local/bin/workspace-worker"]
