#include "core.hpp"

namespace ws {
namespace {

bool can_invoke_doc_stats(PgSession& session, const std::string& conversation_id, const std::string& user_id)
{
    return session.query(
        "SELECT 1 FROM conversation_doc_stats_grants g JOIN project_room_plugins p USING(project_id) "
        "WHERE g.conversation_id=$1 AND g.user_id=$2 AND p.plugin_id='doc-stats' AND p.enabled",
        {conversation_id, user_id}).rows() == 1;
}

void require_room_plugin(const std::string& plugin)
{
    if (plugin != "doc-stats" && plugin != "review-reminder")
        throw ServiceError(404, "NOT_FOUND", "room plugin not found");
}

long long document_version(const Json& body, const std::string& field)
{
    auto value = body.find(field);
    if (value == body.end() || !value->is_number_integer() || *value < 0 || *value > 9007199254740991LL)
        throw ServiceError(400, "VALIDATION_FAILED", field + " must be a non-negative integer");
    return value->get<long long>();
}

std::string document_content(const Json& body)
{
    if (!body.contains("content") || !body["content"].is_string())
        throw ServiceError(400, "VALIDATION_FAILED", "content must be a string");
    auto content = body["content"].get<std::string>();
    if (content.find('\0') != std::string::npos || utf8_codepoint_length(content) > 32000)
        throw ServiceError(400, "VALIDATION_FAILED", "content must be at most 32000 characters without NUL");
    return content;
}

Json document_stats(const std::string& content)
{
    Json headings = Json::array();
    Json open_markers = Json::array();
    std::size_t heading_count = 0, todo_count = 0, body_characters = 0;
    for (std::size_t start = 0; start < content.size();) {
        const auto end = content.find_first_of("\r\n", start);
        const auto line = content.substr(start, end == std::string::npos ? end : end - start);
        const auto text = trim(line);
        if (text.starts_with('#')) {
            ++heading_count;
            if (headings.size() < 20) headings.push_back(text);
        } else {
            body_characters += utf8_codepoint_length(line);
        }
        if (text.find("TODO") != std::string::npos || text.find("待办") != std::string::npos ||
            text.starts_with("- [ ] ") || text.starts_with("* [ ] ") || text.starts_with("+ [ ] ")) {
            ++todo_count;
            if (open_markers.size() < 20) open_markers.push_back(text);
        }
        if (end == std::string::npos) break;
        start = end + 1;
        if (content[end] == '\r' && start < content.size() && content[start] == '\n') ++start;
    }
    return {{"characters", utf8_codepoint_length(content)},
            {"lines", content.empty() ? 0 : 1 + std::count(content.begin(), content.end(), '\n')},
            {"body_characters", body_characters}, {"heading_count", heading_count}, {"headings", headings},
            {"todo_count", todo_count}, {"open_markers", open_markers}};
}

} // namespace

Json CoreService::listRoomInvitations(const std::string& user_id, const std::string& project_id,
                                      const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    auto s = db_.session();
    requireProjectRole(s, project_id, user_id, false, "room.read", request_id);
    auto rows = s.query(
        "SELECT c.id::text,c.title FROM conversation_invitations i JOIN conversations c ON c.id=i.conversation_id "
        "WHERE i.project_id=$1 AND i.user_id=$2 AND NOT i.accepted ORDER BY c.created_at,c.id",
        {project_id, user_id});
    Json items = Json::array();
    for (int row = 0; row < rows.rows(); ++row)
        items.push_back({{"conversation_id", rows.get(row, 0)}, {"title", rows.get(row, 1)}});
    return {{"items", items}};
}

Json CoreService::getRoomWorkspace(const std::string& user_id, const std::string& conversation_id,
                                    const std::string& request_id, bool reminders_only)
{
    require_uuid(conversation_id, "conversation_id");
    auto s = db_.session();
    auto room = s.query("SELECT project_id::text,owner_id::text FROM conversations WHERE id=$1", {conversation_id});
    if (room.rows() != 1) throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
    auto role = requireRoomRole(s, room.get(0, 0), conversation_id, user_id, false, "room.read", request_id);
    auto due = s.query(
        "SELECT q.id::text FROM conversation_proposals q JOIN conversation_plugin_grants g USING(conversation_id) "
        "JOIN project_room_plugins p USING(project_id,plugin_id) "
        "WHERE q.conversation_id=$1 AND q.status='pending' AND q.reminded_at IS NOT NULL "
        "AND g.plugin_id='review-reminder' AND p.enabled ORDER BY q.created_at DESC,q.id LIMIT 100",
        {conversation_id});
    Json reminders = Json::array();
    for (int row = 0; row < due.rows(); ++row)
        reminders.push_back({{"proposal_id", due.get(row, 0)}, {"message", "有一条文档变更等待审阅"}});
    if (reminders_only) return {{"reminders", reminders}};
    const bool manager = role != "viewer" && (role == "owner" || room.get(0, 1) == user_id);
    auto versions = s.query(
        "SELECT version::text,content FROM conversation_document_versions "
        "WHERE conversation_id=$1 ORDER BY version DESC LIMIT 50", {conversation_id});
    const std::string content = versions.rows() ? versions.get(0, 1) : "";
    const auto version = versions.rows() ? std::stoll(versions.get(0, 0)) : 0;
    Json history = Json::array();
    for (int row = 0; row < versions.rows(); ++row)
        history.push_back({{"version", std::stoll(versions.get(row, 0))}, {"content", versions.get(row, 1)}});
    auto proposals = s.query(
        "SELECT q.id::text,q.base_version::text,q.content,q.status,q.author_id::text,b.content "
        "FROM conversation_proposals q LEFT JOIN conversation_document_versions b "
        "ON b.conversation_id=q.conversation_id AND b.version=q.base_version AND b.version < $2::bigint "
        "WHERE q.conversation_id=$1 ORDER BY q.created_at DESC,q.id LIMIT 100",
        {conversation_id, versions.rows() ? versions.get(versions.rows() - 1, 0) : "0"});
    Json cards = Json::array();
    for (int row = 0; row < proposals.rows(); ++row) {
        cards.push_back({{"id", proposals.get(row, 0)}, {"base_version", std::stoll(proposals.get(row, 1))},
                         {"content", proposals.get(row, 2)}, {"status", proposals.get(row, 3)},
                         {"author_id", proposals.get(row, 4)}});
        if (!proposals.is_null(row, 5)) cards.back()["base_content"] = proposals.get(row, 5);
    }
    Json invitations = Json::array();
    Json grants = Json::array();
    Json stats_grantees = Json::array();
    if (manager) {
        auto members = s.query("SELECT user_id::text,accepted::text FROM conversation_invitations "
                               "WHERE conversation_id=$1 ORDER BY user_id", {conversation_id});
        for (int row = 0; row < members.rows(); ++row)
            invitations.push_back({{"user_id", members.get(row, 0)}, {"accepted", members.get(row, 1) == "true"}});
        auto plugins = s.query("SELECT plugin_id FROM conversation_plugin_grants WHERE conversation_id=$1 ORDER BY plugin_id",
                               {conversation_id});
        for (int row = 0; row < plugins.rows(); ++row) grants.push_back(plugins.get(row, 0));
        auto stats = s.query("SELECT user_id::text FROM conversation_doc_stats_grants "
                             "WHERE conversation_id=$1 ORDER BY user_id", {conversation_id});
        for (int row = 0; row < stats.rows(); ++row) stats_grantees.push_back(stats.get(row, 0));
    }
    return {{"document", {{"version", version}, {"content", content}}}, {"versions", history},
            {"proposals", cards}, {"reminders", reminders}, {"invitations", invitations},
            {"can_manage", manager}, {"plugin_grants", grants}, {"document_stats_grantees", stats_grantees},
            {"can_invoke_doc_stats", can_invoke_doc_stats(s, conversation_id, user_id)}};
}

Json CoreService::updateRoomWorkspace(const std::string& user_id, const std::string& conversation_id,
                                       const Json& body, const std::string& request_id)
{
    require_uuid(conversation_id, "conversation_id");
    const auto action = json_string(body, "action");
    auto s = db_.session();
    s.begin();
    try {
        auto room = s.query("SELECT project_id::text,owner_id::text,visibility,status FROM conversations WHERE id=$1",
                            {conversation_id});
        if (room.rows() != 1) throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
        const auto project_id = room.get(0, 0);
        Json result = {{"ok", true}};
        Json metadata = Json::object();
        if (action == "invoke_doc_stats") {
            require_allowed_fields(body, {"action"});
            requireRoomRole(s, project_id, conversation_id, user_id, true, "room.read", request_id);
            if (!can_invoke_doc_stats(s, conversation_id, user_id))
                throw ServiceError(403, "FORBIDDEN", "document statistics are not authorized");
            auto document = s.query("SELECT content FROM conversation_document_versions WHERE conversation_id=$1 "
                                    "ORDER BY version DESC LIMIT 1", {conversation_id});
            const auto content = document.rows() ? document.get(0, 0) : "";
            audit(s, "user", user_id, "room.invoke_doc_stats", "conversation", conversation_id, "success", request_id,
                  {{"plugin_id", "doc-stats"}});
            s.commit();
            return {{"ok", true}, {"document_stats", document_stats(content)}};
        }
        if (action == "accept_invitation") {
            require_allowed_fields(body, {"action"});
            requireProjectRole(s, project_id, user_id, true, "room.invitation.accept", request_id);
            auto accepted = s.query("UPDATE conversation_invitations SET accepted=true "
                                    "WHERE conversation_id=$1 AND user_id=$2 RETURNING user_id",
                                    {conversation_id, user_id});
            if (accepted.rows() != 1) throw ServiceError(403, "FORBIDDEN", "room invitation is not accessible");
        } else {
            auto role = requireRoomRole(s, project_id, conversation_id, user_id, true, "room.write", request_id);
            const bool manager = role == "owner" || room.get(0, 1) == user_id;
            if (action == "invite" || action == "revoke_invitation") {
                require_allowed_fields(body, {"action", "user_id"});
                const auto target = json_string(body, "user_id");
                require_uuid(target, "user_id");
                metadata["member_user_id"] = target;
                if (!manager) throw ServiceError(403, "FORBIDDEN", "room management is required");
                if (room.get(0, 2) != "invited" || target == room.get(0, 1))
                    throw ServiceError(409, "CONFLICT", "this room invitation cannot be changed");
                if (action == "invite") {
                    auto member = s.query("SELECT 1 FROM project_members WHERE project_id=$1 AND user_id=$2",
                                          {project_id, target});
                    if (member.rows() != 1) throw ServiceError(403, "FORBIDDEN", "invitee must be a project member");
                    s.query("INSERT INTO conversation_invitations(conversation_id,project_id,user_id) "
                            "VALUES($1,$2,$3) ON CONFLICT DO NOTHING", {conversation_id, project_id, target});
                } else {
                    s.query("DELETE FROM conversation_invitations WHERE conversation_id=$1 AND user_id=$2",
                            {conversation_id, target});
                    s.query("DELETE FROM conversation_doc_stats_grants WHERE conversation_id=$1 AND user_id=$2",
                            {conversation_id, target});
                    // Serialize with event appends and job completion through the Run row.
                    s.query("UPDATE runs r SET cancel_requested=true FROM agents a "
                            "WHERE r.conversation_id=$1 AND r.agent_id=a.id "
                            "AND (r.initiated_by_user_id=$2 OR a.owner_id=$2) "
                            "AND r.status IN ('queued','running')", {conversation_id, target});
                }
            } else if (action == "grant_plugin" || action == "revoke_plugin") {
                const auto plugin = json_string(body, "plugin_id");
                if (plugin == "doc-stats") require_allowed_fields(body, {"action", "plugin_id", "user_id"});
                else require_allowed_fields(body, {"action", "plugin_id"});
                require_room_plugin(plugin);
                metadata["plugin_id"] = plugin;
                if (!manager) throw ServiceError(403, "FORBIDDEN", "room management is required");
                const auto target = json_string(body, "user_id");
                if (plugin == "doc-stats") {
                    require_uuid(target, "user_id");
                    metadata["member_user_id"] = target;
                }
                if (action == "grant_plugin") {
                    auto installed = s.query("SELECT 1 FROM project_room_plugins WHERE project_id=$1 AND plugin_id=$2",
                                             {project_id, plugin});
                    if (installed.rows() != 1) throw ServiceError(409, "CONFLICT", "plugin must be installed first");
                    if (plugin == "doc-stats") {
                        requireRoomRole(s, project_id, conversation_id, target, false, "room.read", request_id);
                        s.query("INSERT INTO conversation_doc_stats_grants(conversation_id,project_id,user_id) "
                                "VALUES($1,$2,$3) ON CONFLICT DO NOTHING", {conversation_id, project_id, target});
                    } else {
                        s.query("INSERT INTO conversation_plugin_grants(conversation_id,project_id,plugin_id) "
                                "VALUES($1,$2,$3) ON CONFLICT DO NOTHING", {conversation_id, project_id, plugin});
                    }
                } else if (plugin == "doc-stats") {
                    s.query("DELETE FROM conversation_doc_stats_grants WHERE conversation_id=$1 AND user_id=$2",
                            {conversation_id, target});
                } else {
                    s.query("DELETE FROM conversation_plugin_grants WHERE conversation_id=$1 AND plugin_id=$2",
                            {conversation_id, plugin});
                }
            } else if (action == "save_document" || action == "restore_document" || action == "propose" ||
                       action == "accept_proposal" || action == "reject_proposal") {
                const auto current = std::stoll(s.query(
                    "SELECT COALESCE(MAX(version),0)::text FROM conversation_document_versions WHERE conversation_id=$1",
                    {conversation_id}).get(0, 0));
                long long base = current;
                std::string content;
                if (action == "accept_proposal" || action == "reject_proposal") {
                    require_allowed_fields(body, {"action", "proposal_id"});
                    if (!manager) throw ServiceError(403, "FORBIDDEN", "room management is required");
                    auto id = json_string(body, "proposal_id");
                    require_uuid(id, "proposal_id");
                    metadata["proposal_id"] = id;
                    auto proposal = s.query("SELECT base_version::text,content,status FROM conversation_proposals "
                                            "WHERE conversation_id=$1 AND id=$2 FOR UPDATE", {conversation_id, id});
                    if (proposal.rows() != 1) throw ServiceError(404, "NOT_FOUND", "proposal not found");
                    if (proposal.get(0, 2) != "pending")
                        throw ServiceError(409, "CONFLICT", "proposal has already been reviewed");
                    base = std::stoll(proposal.get(0, 0));
                    content = proposal.get(0, 1);
                    s.query("UPDATE conversation_proposals SET status=$2 WHERE id=$1",
                            {id, action == "accept_proposal" ? "accepted" : "rejected"});
                } else if (action == "restore_document") {
                    require_allowed_fields(body, {"action", "base_version", "version"});
                    base = document_version(body, "base_version");
                    auto version = s.query("SELECT content FROM conversation_document_versions "
                                           "WHERE conversation_id=$1 AND version=$2",
                                           {conversation_id, std::to_string(document_version(body, "version"))});
                    if (version.rows() != 1) throw ServiceError(404, "NOT_FOUND", "document version not found");
                    content = version.get(0, 0);
                } else {
                    require_allowed_fields(body, {"action", "base_version", "content"});
                    base = document_version(body, "base_version");
                    content = document_content(body);
                }
                if (action != "reject_proposal" && base != current)
                    throw ServiceError(409, "CONFLICT", "document version changed");
                if (action == "propose") {
                    const auto id = uuid4();
                    s.query("INSERT INTO conversation_proposals(id,conversation_id,base_version,content,author_id) "
                            "VALUES($1,$2,$3,$4,$5)", {id, conversation_id, std::to_string(base), content, user_id});
                    result["id"] = id;
                    metadata["proposal_id"] = id;
                } else if (action != "reject_proposal") {
                    s.query("INSERT INTO conversation_document_versions(conversation_id,version,content,author_id) "
                            "VALUES($1,$2,$3,$4)", {conversation_id, std::to_string(current + 1), content, user_id});
                    result["version"] = current + 1;
                    metadata["version"] = current + 1;
                }
            } else {
                throw ServiceError(400, "VALIDATION_FAILED", "unknown room action");
            }
        }
        // The role check above holds the project row lock, including while rejecting archived writes.
        auto project = s.query("SELECT status FROM projects WHERE id=$1", {project_id});
        if (project.get(0, 0) != "active" || room.get(0, 3) != "active")
            throw ServiceError(409, "CONFLICT", "room is archived");
        audit(s, "user", user_id, "room." + action, "conversation", conversation_id, "success", request_id, metadata);
        s.commit();
        return result;
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::listRoomPlugins(const std::string& user_id, const std::string& project_id,
                                  const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    auto s = db_.session();
    requireProjectRole(s, project_id, user_id, false, "room.read", request_id);
    auto rows = s.query("SELECT catalog.id,(p.plugin_id IS NOT NULL)::text,COALESCE(p.enabled,false)::text "
                        "FROM (VALUES ('doc-stats'),('review-reminder')) AS catalog(id) "
                        "LEFT JOIN project_room_plugins p ON p.project_id=$1 AND p.plugin_id=catalog.id ORDER BY catalog.id",
                        {project_id});
    Json items = Json::array();
    for (int row = 0; row < rows.rows(); ++row)
        items.push_back({{"id", rows.get(row, 0)}, {"installed", rows.get(row, 1) == "true"},
                         {"enabled", rows.get(row, 2) == "true"}});
    return {{"items", items}};
}

Json CoreService::updateRoomPlugin(const std::string& user_id, const std::string& project_id,
                                   const std::string& plugin_id, const Json& body, const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    require_room_plugin(plugin_id);
    require_allowed_fields(body, {"action"});
    const auto action = json_string(body, "action");
    if (action != "install" && action != "enable" && action != "disable")
        throw ServiceError(400, "VALIDATION_FAILED", "plugin action must be install, enable or disable");
    auto s = db_.session();
    s.begin();
    try {
        requireProjectRole(s, project_id, user_id, true, "room.plugin.configure", request_id);
        if (s.query("SELECT status FROM projects WHERE id=$1", {project_id}).get(0, 0) != "active")
            throw ServiceError(409, "CONFLICT", "project is archived");
        if (action == "install") {
            s.query("INSERT INTO project_room_plugins(project_id,plugin_id) VALUES($1,$2) ON CONFLICT DO NOTHING",
                    {project_id, plugin_id});
        } else if (s.query("UPDATE project_room_plugins SET enabled=$3 WHERE project_id=$1 AND plugin_id=$2 RETURNING enabled",
                           {project_id, plugin_id, action == "enable" ? "true" : "false"}).rows() != 1) {
            throw ServiceError(409, "CONFLICT", "plugin must be installed first");
        }
        audit(s, "user", user_id, "room.plugin." + action, "project", project_id, "success", request_id,
              {{"plugin_id", plugin_id}});
        s.commit();
        return {{"ok", true}};
    } catch (...) {
        s.rollback();
        throw;
    }
}

void CoreService::createReviewReminders(int minimum_age_seconds)
{
    auto s = db_.session();
    s.query(
        "WITH due AS (SELECT q.id FROM conversation_proposals q JOIN conversations c ON c.id=q.conversation_id "
        "JOIN projects p ON p.id=c.project_id JOIN conversation_plugin_grants g ON g.conversation_id=c.id "
        "JOIN project_room_plugins i ON i.project_id=g.project_id AND i.plugin_id=g.plugin_id "
        "WHERE q.status='pending' AND q.reminded_at IS NULL AND p.status='active' AND c.status='active' "
        "AND i.plugin_id='review-reminder' AND i.enabled AND q.created_at<=now()-make_interval(secs=>$1::int) "
        "ORDER BY q.created_at,q.id LIMIT 100 FOR UPDATE OF q SKIP LOCKED) "
        "UPDATE conversation_proposals q SET reminded_at=now() FROM due WHERE q.id=due.id",
        {std::to_string(minimum_age_seconds)});
}

} // namespace ws
