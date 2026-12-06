package main

import (
    "context"
    "fmt"
    "os"
    "strings"
    "time"

    pb "ai-workspace-v2/worker/gen/aiworkspace/v1"
    "ai-workspace-v2/worker/rpcauth"
    "google.golang.org/grpc"
    "google.golang.org/grpc/codes"
    "google.golang.org/grpc/credentials/insecure"
    "google.golang.org/grpc/status"
)

type checkCase struct {
    name         string
    actor        string
    project      string
    resourceType pb.ResourceType
    resourceID   string
    action       string
    allowed      bool
}

func main() {
    addr := os.Getenv("GRPC_ADDR")
    if addr == "" {
        addr = "127.0.0.1:50051"
    }
    values := map[string]string{
        "owner": "", "editor": "", "agent": "",
        "editor_project": "", "viewer_project": "", "agentless_project": "", "archived_project": "",
        "fixture_project": "", "archived_conversation": "", "fixture_conversation": "",
        "owner_run": "", "editor_run": "",
    }
    for name := range values {
        key := "PERMISSION_" + upper(name)
        values[name] = os.Getenv(key)
        if values[name] == "" {
            panic("missing " + key)
        }
    }

    for _, opts := range [][]grpc.DialOption{nil, {rpcauth.WithToken(strings.Repeat("z", 64))}} {
        deniedConn, err := grpc.NewClient(addr, append(opts, grpc.WithTransportCredentials(insecure.NewCredentials()))...)
        if err != nil {
            panic(err)
        }
        ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
        _, denied := pb.NewPermissionServiceClient(deniedConn).CheckPermission(ctx, &pb.CheckPermissionRequest{
            Meta: &pb.RequestMeta{RequestId: "permission-unauthenticated"},
        })
        cancel()
        deniedConn.Close()
        if status.Code(denied) != codes.Unauthenticated {
            panic(fmt.Sprintf("expected authentication rejection, got %v", denied))
        }
    }

    conn, err := grpc.NewClient(addr, grpc.WithTransportCredentials(insecure.NewCredentials()),
        rpcauth.WithToken(os.Getenv("GRPC_WORKER_TOKEN")))
    if err != nil {
        panic(err)
    }
    defer conn.Close()
    client := pb.NewPermissionServiceClient(conn)
    cases := []checkCase{
        {"owner read", values["owner"], values["editor_project"], pb.ResourceType_RESOURCE_TYPE_AGENT, values["agent"], "agent.read", true},
        {"editor use", values["editor"], values["editor_project"], pb.ResourceType_RESOURCE_TYPE_AGENT, values["agent"], "agent.use", true},
        {"viewer read", values["editor"], values["viewer_project"], pb.ResourceType_RESOURCE_TYPE_AGENT, values["agent"], "agent.read", true},
        {"viewer cannot use", values["editor"], values["viewer_project"], pb.ResourceType_RESOURCE_TYPE_AGENT, values["agent"], "agent.use", false},
        {"agent outside project", values["editor"], values["agentless_project"], pb.ResourceType_RESOURCE_TYPE_AGENT, values["agent"], "agent.read", false},
        {"archived read", values["owner"], values["archived_project"], pb.ResourceType_RESOURCE_TYPE_AGENT, values["agent"], "agent.read", true},
        {"archived cannot use", values["owner"], values["archived_project"], pb.ResourceType_RESOURCE_TYPE_AGENT, values["agent"], "agent.use", false},
        {"active room write", values["owner"], values["fixture_project"], pb.ResourceType_RESOURCE_TYPE_CONVERSATION, values["fixture_conversation"], "room.write", true},
        {"active invitation accept", values["owner"], values["fixture_project"], pb.ResourceType_RESOURCE_TYPE_CONVERSATION, values["fixture_conversation"], "room.invitation.accept", true},
        {"active run start", values["owner"], values["fixture_project"], pb.ResourceType_RESOURCE_TYPE_CONVERSATION, values["fixture_conversation"], "run.start", true},
        {"active plugin configure", values["owner"], values["editor_project"], pb.ResourceType_RESOURCE_TYPE_AGENT, values["agent"], "room.plugin.configure", true},
        {"archived read conversation", values["owner"], values["archived_project"], pb.ResourceType_RESOURCE_TYPE_CONVERSATION, values["archived_conversation"], "conversation.read", true},
        {"archived room write", values["owner"], values["archived_project"], pb.ResourceType_RESOURCE_TYPE_CONVERSATION, values["archived_conversation"], "room.write", false},
        {"archived invitation accept", values["owner"], values["archived_project"], pb.ResourceType_RESOURCE_TYPE_CONVERSATION, values["archived_conversation"], "room.invitation.accept", false},
        {"archived run start", values["owner"], values["archived_project"], pb.ResourceType_RESOURCE_TYPE_CONVERSATION, values["archived_conversation"], "run.start", false},
        {"archived plugin configure", values["owner"], values["archived_project"], pb.ResourceType_RESOURCE_TYPE_AGENT, values["agent"], "room.plugin.configure", false},
        {"unknown action denied", values["owner"], values["editor_project"], pb.ResourceType_RESOURCE_TYPE_AGENT, values["agent"], "admin.everything", false},
        {"editor cancel own run", values["editor"], values["fixture_project"], pb.ResourceType_RESOURCE_TYPE_RUN, values["editor_run"], "run.cancel", true},
        {"editor cancel other run", values["editor"], values["fixture_project"], pb.ResourceType_RESOURCE_TYPE_RUN, values["owner_run"], "run.cancel", false},
        {"editor retry other run", values["editor"], values["fixture_project"], pb.ResourceType_RESOURCE_TYPE_RUN, values["owner_run"], "run.retry", false},
        {"owner cancel other run", values["owner"], values["fixture_project"], pb.ResourceType_RESOURCE_TYPE_RUN, values["editor_run"], "run.cancel", true},
    }
    for _, tc := range cases {
        ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
        response, callErr := client.CheckPermission(ctx, &pb.CheckPermissionRequest{
            Meta:         &pb.RequestMeta{RequestId: "permission-rpc-" + tc.name},
            ActorUserId:  tc.actor,
            ProjectId:    tc.project,
            ResourceType: tc.resourceType,
            ResourceId:   tc.resourceID,
            Action:       tc.action,
        })
        cancel()
        if callErr != nil {
            panic(fmt.Sprintf("%s: %v", tc.name, callErr))
        }
        if response.Allowed != tc.allowed {
            panic(fmt.Sprintf("%s: allowed=%v want=%v reason=%s", tc.name, response.Allowed, tc.allowed, response.Reason))
        }
    }
    fmt.Println(`{"status":"PASS","action_aware":true,"agent_project_context":true,"archived_state_enforced":true,"run_initiator_enforced":true}`)
}

func upper(value string) string {
    out := make([]byte, len(value))
    for i := range value {
        ch := value[i]
        if ch >= 'a' && ch <= 'z' {
            ch -= 'a' - 'A'
        }
        out[i] = ch
    }
    return string(out)
}
