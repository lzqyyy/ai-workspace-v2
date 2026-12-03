package rpcauth

import (
	"context"

	"google.golang.org/grpc"
)

type workerCredentials string

func (token workerCredentials) GetRequestMetadata(context.Context, ...string) (map[string]string, error) {
	return map[string]string{"x-worker-token": string(token)}, nil
}

// The existing gRPC listener stays on the private network.
func (workerCredentials) RequireTransportSecurity() bool { return false }

func WithToken(token string) grpc.DialOption {
	return grpc.WithPerRPCCredentials(workerCredentials(token))
}
