#pragma once

#include "database.hpp"
#include <string>
#include <unordered_set>
#include <utility>

namespace ws {

struct AuthSession {
    std::string user_id;
    std::string username;
    std::string display_name;
    std::string token;
    std::string expires_at;
    std::string session_id;
};

class CoreService {
public:
    explicit CoreService(Config config);
    CoreService(const CoreService&) = delete;
    CoreService& operator=(const CoreService&) = delete;

    Json candidateProfiles(const std::string& user, const std::string& rid);
    Json candidateConsent(const std::string& user, const std::string& profile, const Json& body, const std::string& rid);
    Json matchingOptions(const std::string& user, const std::string& project, const std::string& rid);
    Json searchCandidates(const std::string& user, const std::string& project, const Json& body, const std::string& rid);
    Json matchPage(const std::string& user, const std::string& project, const std::string& match, int after, const std::string& rid);
    Json startContact(const std::string& user, const std::string& project, const std::string& match, const Json& body, const std::string& rid);
    Json candidateContacts(const std::string& user, const std::string& contact, long long before, bool summary, const std::string& rid);
    Json candidateEvents(const std::string& user, long long cursor);
    Json contactAction(const std::string& user, const std::string& contact, const Json& body, const std::string& rid);
    Json candidateAdmin(const Json& body);
    Json provisionUser(const Json& body);
    Json accountBootstrapStatus();
    Json bootstrapAccount(const Json& body, const std::string& request_id);
    Json acceptAccountInvitation(const Json& body, const std::string& request_id);
    Json login(const std::string& username, const std::string& password, const std::string& request_id);
    void checkRequestRate(const std::string& key, int limit);
    void pruneRequestRates();
    void logout(const std::string& token, const std::string& user_id, const std::string& request_id);
    AuthSession authenticate(const std::string& token, bool touch = true);
    Json currentUser(const std::string& user_id);

    Json listAgents(const std::string& user_id, const std::string& request_id);
    Json createAgent(const std::string& user_id, const Json& body, const std::string& request_id);
    Json listProjects(const std::string& user_id, const std::string& request_id);
    Json createProject(const std::string& user_id, const Json& body, const std::string& request_id);
    Json updateProjectIntake(const std::string& user_id, const std::string& project_id, const Json& body,
                             const std::string& request_id);
    Json getProject(const std::string& user_id, const std::string& project_id, const std::string& request_id);
    Json archiveProject(const std::string& user_id, const std::string& project_id, const std::string& request_id);
    Json listProjectMembers(const std::string& user_id, const std::string& project_id, const std::string& request_id);
    Json listAccountInvitations(const std::string& user_id, const std::string& project_id, const std::string& request_id);
    Json issueAccountInvitation(const std::string& user_id, const std::string& project_id, const Json& body,
                                const std::string& request_id);
    void revokeAccountInvitation(const std::string& user_id, const std::string& project_id,
                                 const std::string& invitation_id, const std::string& request_id);
    Json listProjectAuditEvents(const std::string& user_id, const std::string& project_id, int limit,
                                const std::string& request_id);
    Json listRoomAuditEvents(const std::string& user_id, const std::string& conversation_id, int limit,
                                const std::string& request_id);
    Json addProjectMember(const std::string& user_id, const std::string& project_id, const Json& body,
                          const std::string& request_id);
    Json updateProjectMember(const std::string& user_id, const std::string& project_id,
                             const std::string& target_user_id, const Json& body, const std::string& request_id);
    void removeProjectMember(const std::string& user_id, const std::string& project_id,
                             const std::string& target_user_id, const std::string& request_id);
    Json listProjectAgents(const std::string& user_id, const std::string& project_id, const std::string& request_id);
    Json addProjectAgent(const std::string& user_id, const std::string& project_id, const Json& body,
                         const std::string& request_id);
    void removeProjectAgent(const std::string& user_id, const std::string& project_id, const std::string& agent_id,
                            const std::string& request_id);
    Json listCapabilityGaps(const std::string& user_id, const std::string& project_id,
                            const std::string& request_id);
    Json createCapabilityGap(const std::string& user_id, const std::string& project_id, const Json& body,
                             const std::string& request_id);
    Json updateCapabilityGap(const std::string& user_id, const std::string& project_id,
                             const std::string& gap_id, const Json& body, const std::string& request_id);
    Json confirmCapabilityGap(const std::string& user_id, const std::string& project_id,
                              const std::string& gap_id, const Json& body, const std::string& request_id);
    Json listConversations(const std::string& user_id, const std::string& request_id);
    Json listProjectConversations(const std::string& user_id, const std::string& project_id,
                                  const std::string& request_id);
    Json createConversation(const std::string& user_id, const Json& body, const std::string& request_id);
    Json createProjectConversation(const std::string& user_id, const std::string& project_id, const Json& body,
                                   const std::string& request_id);
    Json listRoomInvitations(const std::string& user_id, const std::string& project_id, const std::string& request_id);
    Json redeemRoomInvitationCode(const std::string& user_id, const std::string& project_id,
                                  const Json& body, const std::string& request_id);
    Json getRoomWorkspace(const std::string& user_id, const std::string& conversation_id, const std::string& request_id,
                          bool reminders_only = false);
    Json updateRoomWorkspace(const std::string& user_id, const std::string& conversation_id, const Json& body,
                             const std::string& request_id);
    Json listRoomPlugins(const std::string& user_id, const std::string& project_id, const std::string& request_id);
    Json updateRoomPlugin(const std::string& user_id, const std::string& project_id, const std::string& plugin_id,
                          const Json& body, const std::string& request_id);
    void createReviewReminders(int minimum_age_seconds);
    Json listMessages(const std::string& user_id, const std::string& conversation_id, long long after_seq, int limit, const std::string& request_id);
    Json sendMessage(const std::string& user_id, const std::string& conversation_id, const Json& body,
                     const std::string& client_request_id, const std::string& request_id);
    Json postRoomChat(const std::string& user_id, const std::string& conversation_id, const Json& body,
                      const std::string& request_id);
    Json retryRun(const std::string& user_id, const std::string& run_id, const std::string& idempotency_key,
                  const std::string& request_id);
    Json startRoomRun(const std::string& user_id, const std::string& conversation_id, const Json& body,
                  const std::string& request_id);
    Json cancelRun(const std::string& user_id, const std::string& run_id, const std::string& request_id);
    Json getRun(const std::string& user_id, const std::string& run_id, const std::string& request_id);
    Json listRunEvents(const std::string& user_id, const std::string& run_id, long long after_seq,
                       const std::string& request_id);
    Json listConversationEvents(const std::string& user_id, const std::string& conversation_id, long long after_seq,
                                const std::string& request_id);
    Json health();

    Json claimNextJob(const std::string& worker_id, const std::string& request_id);
    Json getExecutionContext(const std::string& job_id, const std::string& run_id,
                             const std::string& lease_token, const std::string& request_id);
    Json callRoomTool(const std::string& job_id, const std::string& run_id, const std::string& lease_token,
                      const std::string& name, const std::string& arguments, int index, const std::string& request_id);
    Json heartbeat(const std::string& job_id, const std::string& run_id,
                   const std::string& lease_token, int lease_seconds, const std::string& request_id);
    Json appendEvent(const std::string& job_id, const std::string& run_id, const std::string& lease_token,
                     long long event_seq, const std::string& event_type, const std::string& payload_json,
                     const std::string& request_id);
    Json updateJobStatus(const std::string& job_id, const std::string& run_id, const std::string& lease_token,
                         const std::string& status, const std::string& error_code, const std::string& error_message,
                         const std::string& final_content, const std::string& usage_json, const std::string& request_id);
    std::pair<bool, std::string> checkPermission(const std::string& actor_user_id, const std::string& project_id,
                                                  const std::string& resource_type, const std::string& resource_id,
                                                  const std::string& action);

private:
    void revokeCandidateMatches(PgSession& s, const std::string& project, const std::string& owner);
    Json createAccount(PgSession& session, const Json& body);
    Json openAccountSession(PgSession& session, const Json& user);
    std::string insertOwnedProject(PgSession& session, const std::string& user_id, const std::string& name,
                                   const std::optional<std::string>& description, const std::string& request_id);
    Json roomToolNames(PgSession& session, const std::string& conversation_id, const std::string& agent_id,
                       const std::string& initiator);
    void audit(PgSession& session, const std::string& actor_type, const std::string& actor_id,
               const std::string& action, const std::string& resource_type, const std::string& resource_id,
               const std::string& result, const std::string& request_id,
               const Json& metadata = Json::object());
    void auditDenied(const std::string& user_id, const std::string& attempted_action, const std::string& project_id,
                     const std::string& request_id, const std::string& role = {});
    std::string requireProjectRole(PgSession& session, const std::string& project_id, const std::string& user_id,
                                   bool lock_project, const std::string& attempted_action,
                                   const std::string& request_id);
    std::string requireProjectAgent(PgSession& session, const std::string& project_id, const std::string& agent_id,
                                    const std::string& user_id, const std::string& attempted_action,
                                    const std::string& request_id, const std::string& conversation_id = {});
    std::string requireRoomRole(PgSession& session, const std::string& project_id, const std::string& conversation_id,
                                const std::string& user_id, bool lock_project, const std::string& action,
                                const std::string& request_id);
    static void require_uuid(const std::string& value, const std::string& field);
    static void require_text(const std::string& value, const std::string& field, std::size_t max_length);
    static bool retryable_error(const std::string& error_code);
    void appendConversationEvent(PgSession& session, const std::string& conversation_id, const std::string& type,
                                 const Json& payload, const std::string& request_id);
    void appendRunAvailable(PgSession& session, const std::string& conversation_id, const std::string& run_id,
                            const std::string& target_agent_id, const std::string& initiated_by_user_id,
                            const std::string& status, const std::string& request_id);
    void enqueueRun(PgSession& session, const std::string& conversation_id, const std::string& run_id,
                    const std::string& agent_id, const std::string& user_id, const std::string& request_id);
    void promoteRoomChat(PgSession& session, const std::string& project_id, const std::string& conversation_id);
    void promoteNextRoomChat();

    Config config_;
    Database db_;
};

} // namespace ws
