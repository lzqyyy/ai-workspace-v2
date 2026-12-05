#include "core.hpp"
#include "room_plugin_ipc.hpp"
#include <filesystem>
#include <fstream>
#include <regex>

namespace ws {
namespace {

constexpr auto read_document_tool = "read_room_document";
constexpr auto propose_document_tool = "propose_room_document_change";
constexpr auto recent_messages_tool = "read_recent_room_messages";
constexpr auto search_messages_tool = "search_room_messages";

bool room_manager(const std::string& role)
{
    return role == "owner" || role == "manager";
}

bool document_permission(PgSession& s, const std::string& room, const std::string& user,
                         const std::string& role, const std::string& scope)
{
    return role != "viewer" || s.query(
        "SELECT 1 FROM conversation_resource_grants g JOIN project_members pm USING(project_id,user_id) "
        "WHERE g.conversation_id=$1 AND g.user_id=$2 AND g.scope=$3 AND pm.role IN ('owner','editor')",
        {room, user, scope}).rows() == 1;
}

void set_room_member_permission(PgSession& s, const std::string& room, const std::string& project,
                                const std::string& creator, const std::string& target, const std::string& action,
                                const Json& body, Json& metadata)
{
    const bool set_role = action == "set_room_role";
    if (set_role) require_allowed_fields(body, {"action", "user_id", "room_role"});
    else require_allowed_fields(body, {"action", "user_id", "resource_scope"});
    auto member = s.query(
        "SELECT pm.role,(c.visibility='project' OR c.owner_id=pm.user_id OR COALESCE(i.accepted,false))::text,"
        "workspace_room_role(c.id,pm.user_id) FROM conversations c JOIN project_members pm ON pm.project_id=c.project_id "
        "JOIN users u ON u.id=pm.user_id AND u.status='active' LEFT JOIN conversation_invitations i "
        "ON i.conversation_id=c.id AND i.user_id=pm.user_id WHERE c.id=$1 AND pm.user_id=$2", {room, target});
    if (member.rows() != 1) throw ServiceError(403, "FORBIDDEN", "target must be an active project member");
    metadata["member_user_id"] = target;

    if (set_role) {
        const auto role = json_string(body, "room_role");
        if (role != "inherit" && role != "manager" && role != "editor" && role != "viewer")
            throw ServiceError(400, "VALIDATION_FAILED", "room_role must be inherit, manager, editor or viewer");
        if (target == creator || member.get(0, 0) == "owner" || member.get(0, 1) != "true")
            throw ServiceError(403, "FORBIDDEN", "target's room role cannot be changed");
        if (member.get(0, 0) == "viewer" && (role == "manager" || role == "editor"))
            throw ServiceError(403, "FORBIDDEN", "project viewers cannot receive a writable room role");
        if (role == "inherit") {
            s.query("DELETE FROM conversation_member_roles WHERE conversation_id=$1 AND user_id=$2", {room, target});
        } else {
            s.query("INSERT INTO conversation_member_roles(conversation_id,project_id,user_id,role) VALUES($1,$2,$3,$4) "
                    "ON CONFLICT (conversation_id,user_id) DO UPDATE SET role=EXCLUDED.role", {room, project, target, role});
        }
        if (role == "viewer") {
            s.query("UPDATE runs SET cancel_requested=true WHERE conversation_id=$1 AND initiated_by_user_id=$2 "
                    "AND status IN ('queued','running')", {room, target});
        }
        metadata["room_role"] = role;
        return;
    }

    const auto scope = json_string(body, "resource_scope");
    if (scope != "room.read" && scope != "doc.write" && scope != "doc.review")
        throw ServiceError(400, "VALIDATION_FAILED", "invalid resource_scope");
    if (action == "grant_resource") {
        if (scope != "room.read" && (member.is_null(0, 2) || member.get(0, 0) == "viewer"))
            throw ServiceError(403, "FORBIDDEN", "document grants require room access and project write permission");
        s.query("INSERT INTO conversation_resource_grants(conversation_id,project_id,user_id,scope) VALUES($1,$2,$3,$4) "
                "ON CONFLICT DO NOTHING", {room, project, target, scope});
    } else if (scope == "room.read" && member.get(0, 1) != "true") {
        // Losing the only room entry revokes permissions to its resources as well.
        s.query("DELETE FROM conversation_resource_grants WHERE conversation_id=$1 AND user_id=$2", {room, target});
        s.query("DELETE FROM conversation_member_plugin_grants WHERE conversation_id=$1 AND user_id=$2", {room, target});
    } else {
        s.query("DELETE FROM conversation_resource_grants WHERE conversation_id=$1 AND user_id=$2 AND scope=$3",
                {room, target, scope});
    }
    metadata["resource_scope"] = scope;
}
constexpr std::string_view plugin_scope_prefix = "plugin.";
constexpr std::string_view plugin_tool_prefix = "room_plugin_";
const std::regex plugin_id_pattern("^[a-z][a-z0-9-]{0,63}$");

bool agent_plugin_id(const std::string& id)
{
    return id.size() + plugin_tool_prefix.size() <= 64 && std::regex_match(id, plugin_id_pattern);
}

std::string proposal_insert(PgSession& s, const std::string& room, long long base, const std::string& content,
                            const std::string& author, std::optional<std::string> agent = {},
                            std::optional<std::string> run = {}, std::optional<std::string> call = {})
{
    const auto id = uuid4();
    s.query("INSERT INTO conversation_proposals(id,conversation_id,base_version,content,author_id,"
            "agent_id,agent_run_id,agent_call_index) VALUES($1,$2,$3,$4,$5,$6,$7,$8)",
            {id, room, std::to_string(base), content, author, agent, run, call});
    return id;
}

const Json& room_plugins()
{
    static const Json catalog = [] {
        const std::regex version_number("^[0-9]+\\.[0-9]+\\.[0-9]+$");
        const Json permissions = {{"doc-stats", "room.read"}, {"room-digest", "room.read"}, {"python", "room.read"},
                                  {"review-reminder", "room.write"}};
        Json items = Json::object();
        const auto discover = [&](const std::filesystem::path& root, bool deployed) {
          std::error_code error;
          for (auto entry = std::filesystem::directory_iterator(root, error);
               !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
            const auto id = entry->path().filename().string();
            std::error_code entry_error;
            if (!std::regex_match(id, plugin_id_pattern) || items.contains(id) ||
                !std::filesystem::is_directory(entry->symlink_status(entry_error))) continue;
            const auto bytes = read_room_plugin_file(entry->path() / "plugin.json", 4096);
            if (!bytes) continue;
            auto manifest = Json::parse(*bytes, nullptr, false);
            if (!manifest.is_object() || !manifest.contains("id") || manifest["id"] != id ||
                !manifest.contains("name") || !manifest["name"].is_string() ||
                !manifest.contains("version") || !manifest["version"].is_string() ||
                !manifest.contains("permission") ||
                (manifest.contains("handler") && !manifest["handler"].is_string())) continue;
            const auto name = manifest["name"].get<std::string>();
            const auto version = manifest["version"].get<std::string>();
            if (trim(name).empty() || name.size() > 240 || name.find('\0') != std::string::npos ||
                version.size() > 32 || !std::regex_match(version, version_number)) continue;
            const auto handler = manifest.value("handler", id);
            if (!permissions.contains(handler) || manifest["permission"] != permissions[handler] ||
                (permissions.contains(id) && handler != id) ||
                (handler == "review-reminder" && id != handler) || (handler == "python" && !deployed)) continue;
            const bool agent_tool = handler != "review-reminder" && agent_plugin_id(id) &&
                                    manifest.contains("agent_tool") && manifest["agent_tool"] == true;
            Json registration = {{"id", id}, {"name", name}, {"version", version}, {"permission", permissions[handler]},
                                 {"handler", handler}, {"agent_tool", agent_tool}, {"binding", handler}};
            if (handler == "python") {
                if (!manifest.contains("input") || !manifest["input"].is_string()) continue;
                const auto source = manifest["input"].get<std::string>();
                if (source != "document" && source != "recent_messages") continue;
                const auto script = read_room_plugin_file(entry->path() / "plugin.py", 64 * 1024);
                if (!script) continue;
                const auto digest = sha256_hex(*script);
                registration["input"] = source;
                registration["source_sha256"] = digest;
                registration["binding"] = handler + ":" + source + ":" + version + ":" + digest;
            }
            items[id] = std::move(registration);
          }
        };
        discover("room_plugins", false);
        if (const auto* root = std::getenv("ROOM_DEPLOYED_PLUGINS_DIR"); root && *root) discover(root, true);
        return items;
    }();
    return catalog;
}

const Json& require_room_plugin(const std::string& plugin)
{
    const auto found = room_plugins().find(plugin);
    if (found == room_plugins().end())
        throw ServiceError(404, "NOT_FOUND", "room plugin not found");
    return *found;
}

bool room_plugin_granted(PgSession& s, const std::string& conversation_id, const std::string& plugin)
{
    return room_plugins().contains(plugin) &&
        s.query("SELECT 1 FROM conversation_plugin_grants g JOIN project_room_plugins p USING(project_id,plugin_id) "
                "WHERE g.conversation_id=$1 AND g.plugin_id=$2 AND p.enabled", {conversation_id, plugin}).rows() == 1;
}

bool agent_plugin_available(PgSession& s, const std::string& room, const std::string& plugin,
                            const std::string& owner, const std::string& initiator)
{
    const auto manifest = room_plugins().find(plugin);
    return manifest != room_plugins().end() && (*manifest)["agent_tool"] == true && s.query(
        "SELECT 1 FROM conversation_member_plugin_grants g JOIN project_room_plugins p USING(project_id,plugin_id) "
        "WHERE g.conversation_id=$1 AND g.plugin_id=$2 AND p.handler=$3 AND p.enabled AND g.user_id IN ($4,$5) "
        "HAVING count(*)=CASE WHEN $4=$5 THEN 1 ELSE 2 END",
        {room, plugin, (*manifest)["binding"].get<std::string>(), owner, initiator}).rows() == 1;
}

Json room_digest(PgSession& s, const std::string& conversation_id, std::optional<std::string> cutoff)
{
    auto rows = s.query(
        "WITH recent AS (SELECT sender_id,sender_type,seq,content FROM messages WHERE conversation_id=$1 "
        "AND ($2::bigint IS NULL OR (seq<=$2 AND status='completed' AND review_proposal_id IS NULL)) "
        "ORDER BY seq DESC LIMIT 30), latest AS (SELECT DISTINCT ON (sender_type,sender_id) "
        "sender_type,sender_id,count(*) OVER (PARTITION BY sender_type,sender_id)::text AS count,"
        "left(replace(content,E'\\n',' '),120) AS excerpt,seq FROM recent ORDER BY sender_type,sender_id,seq DESC) "
        "SELECT COALESCE(u.display_name,a.name,l.sender_type),l.count,l.excerpt FROM latest l "
        "LEFT JOIN users u ON l.sender_type='user' AND u.id=l.sender_id "
        "LEFT JOIN agents a ON l.sender_type='agent' AND a.id=l.sender_id ORDER BY l.count::int DESC,l.seq DESC",
        {conversation_id, cutoff});
    Json participants = Json::array();
    int count = 0;
    for (int row = 0; row < rows.rows(); ++row) {
        const int messages = std::stoi(rows.get(row, 1));
        count += messages;
        participants.push_back({{"name", rows.get(row, 0)}, {"messages", messages}, {"excerpt", rows.get(row, 2)}});
    }
    auto pending = s.query("SELECT count(*)::text FROM conversation_proposals "
                           "WHERE conversation_id=$1 AND status='pending'", {conversation_id});
    return {{"messages", count}, {"participants", participants},
            {"pending_proposals", std::stoll(pending.get(0, 0))}};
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

Json run_read_plugin(PgSession& s, const std::string& room, const Json& manifest,
                     std::optional<std::string> cutoff = {})
{
    const auto& handler = manifest["handler"].get_ref<const std::string&>();
    if (handler == "doc-stats") {
        const auto document = s.query("SELECT content FROM conversation_document_versions WHERE conversation_id=$1 "
                                      "ORDER BY version DESC LIMIT 1", {room});
        return {{"document_stats", document_stats(document.rows() ? document.get(0, 0) : "")}};
    }
    if (handler == "room-digest") return {{"room_digest", room_digest(s, room, cutoff)}};
    if (handler == "python") {
        const auto& input = manifest["input"].get_ref<const std::string&>();
        Json snapshot;
        if (input == "document") {
            const auto document = s.query("SELECT version::text,left(content,8192),(char_length(content)>8192) "
                                          "FROM conversation_document_versions WHERE conversation_id=$1 "
                                          "ORDER BY version DESC LIMIT 1", {room});
            snapshot = {{"version", document.rows() ? std::stoll(document.get(0, 0)) : 0LL},
                        {"content", document.rows() ? document.get(0, 1) : ""},
                        {"truncated", document.rows() && document.get(0, 2) == "t"}};
        } else {
            const auto recent = s.query("SELECT seq::text,sender_type,left(content,512) FROM messages "
                                        "WHERE conversation_id=$1 AND ($2::bigint IS NULL OR seq<=$2) "
                                        "AND status='completed' AND review_proposal_id IS NULL ORDER BY seq DESC LIMIT 20",
                                        {room, cutoff});
            auto messages = Json::array();
            for (int row = recent.rows() - 1; row >= 0; --row)
                messages.push_back({{"seq", std::stoll(recent.get(row, 0))}, {"sender_type", recent.get(row, 1)},
                                    {"content", recent.get(row, 2)}});
            snapshot = {{"messages", std::move(messages)}};
        }
        return {{"plugin_output", invoke_deployed_room_plugin({{"id", manifest["id"]},
            {"source_sha256", manifest["source_sha256"]}, {"snapshot", std::move(snapshot)}})}};
    }
    throw ServiceError(403, "FORBIDDEN", "room plugin has no read handler");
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
    auto room = s.query(
        "SELECT c.project_id::text,c.owner_id::text,c.review_reminder_quiet_seconds::text,"
        "(a.owner_id=c.review_reminder_agent_owner_id)::text,a.owner_id::text "
        "FROM conversations c JOIN agents a ON a.id=c.agent_id WHERE c.id=$1", {conversation_id});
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
    if (reminders_only) return {{"reminders", reminders}, {"room_role", role}};
    const bool manager = room_manager(role);
    auto versions = s.query(
        "SELECT version::text,content FROM conversation_document_versions "
        "WHERE conversation_id=$1 ORDER BY version DESC LIMIT 50", {conversation_id});
    const std::string content = versions.rows() ? versions.get(0, 1) : "";
    const auto version = versions.rows() ? std::stoll(versions.get(0, 0)) : 0;
    Json history = Json::array();
    for (int row = 0; row < versions.rows(); ++row)
        history.push_back({{"version", std::stoll(versions.get(row, 0))}, {"content", versions.get(row, 1)}});
    auto proposals = s.query(
        "SELECT q.id::text,q.base_version::text,q.content,q.status,q.author_id::text,b.content,q.agent_id::text,a.name "
        "FROM conversation_proposals q LEFT JOIN conversation_document_versions b "
        "ON b.conversation_id=q.conversation_id AND b.version=q.base_version AND b.version < $2::bigint "
        "LEFT JOIN agents a ON a.id=q.agent_id "
        "WHERE q.conversation_id=$1 ORDER BY q.created_at DESC,q.id LIMIT 100",
        {conversation_id, versions.rows() ? versions.get(versions.rows() - 1, 0) : "0"});
    Json cards = Json::array();
    for (int row = 0; row < proposals.rows(); ++row) {
        cards.push_back({{"id", proposals.get(row, 0)}, {"base_version", std::stoll(proposals.get(row, 1))},
                         {"content", proposals.get(row, 2)}, {"status", proposals.get(row, 3)},
                         {"author_id", proposals.get(row, 4)}});
        if (!proposals.is_null(row, 5)) cards.back()["base_content"] = proposals.get(row, 5);
        if (!proposals.is_null(row, 6)) {
            cards.back()["agent_id"] = proposals.get(row, 6);
            cards.back()["agent_name"] = proposals.get(row, 7);
        }
    }
    Json tool_agents = Json::array();
    if (role != "viewer") {
        const auto agents = s.query(
            "SELECT a.id::text,a.name,(a.owner_id=$3)::text,g.scope,"
            "(extract(epoch FROM g.expires_at)*1000)::bigint::text,"
            "(g.expires_at IS NULL OR g.expires_at>clock_timestamp())::text "
            "FROM project_agents pa JOIN agents a ON a.id=pa.agent_id "
            "LEFT JOIN conversation_agent_tool_grants g ON g.conversation_id=$1 AND g.agent_id=a.id "
            "WHERE pa.project_id=$2 AND ((a.owner_id=$3 AND a.status='active') OR ($4::boolean AND g.scope IS NOT NULL)) "
            "ORDER BY a.name,a.id,g.scope", {conversation_id, room.get(0, 0), user_id, manager ? "true" : "false"});
        for (int row = 0; row < agents.rows(); ++row) {
            const auto id = agents.get(row, 0);
            if (tool_agents.empty() || tool_agents.back()["agent_id"] != id)
                tool_agents.push_back({{"agent_id", id}, {"name", agents.get(row, 1)},
                                       {"can_grant", agents.get(row, 2) == "true"}, {"grants", Json::array()}});
            if (!agents.is_null(row, 3))
                tool_agents.back()["grants"].push_back({{"scope", agents.get(row, 3)},
                    {"expires_at_unix_ms", agents.is_null(row, 4) ? Json(nullptr) : Json(std::stoll(agents.get(row, 4)))},
                    {"active", agents.get(row, 5) == "true"}});
        }
    }
    Json invitations = Json::array();
    Json grants = Json::array();
    Json member_grants = Json::object();
    Json callable = Json::array();
    Json permissions = Json::array();
    const auto grants_for_members = s.query(
        "SELECT g.plugin_id,g.user_id::text,p.handler,p.enabled::text FROM conversation_member_plugin_grants g "
        "JOIN project_room_plugins p USING(project_id,plugin_id) WHERE g.conversation_id=$1 "
        "AND (g.user_id=$2 OR $3::boolean) ORDER BY g.plugin_id,g.user_id",
        {conversation_id, user_id, manager ? "true" : "false"});
    for (int row = 0; row < grants_for_members.rows(); ++row) {
        const auto id = grants_for_members.get(row, 0);
        const auto member = grants_for_members.get(row, 1);
        const auto manifest = room_plugins().find(id);
        if (manifest == room_plugins().end() ||
            (*manifest)["binding"].get_ref<const std::string&>() != grants_for_members.get(row, 2)) continue;
        if (manager) member_grants[id].push_back(member);
        if (member == user_id && grants_for_members.get(row, 3) == "true") callable.push_back(id);
    }
    if (manager) {
        const auto acl = s.query(
            "SELECT pm.user_id::text,pm.role,r.role,workspace_room_role(c.id,pm.user_id),"
            "(pm.role<>'owner' AND c.owner_id<>pm.user_id AND (c.visibility='project' OR COALESCE(i.accepted,false)))::text,"
            "COALESCE((SELECT json_agg(g.scope ORDER BY g.scope)::text FROM conversation_resource_grants g "
            "WHERE g.conversation_id=c.id AND g.user_id=pm.user_id),'[]') "
            "FROM conversations c JOIN project_members pm ON pm.project_id=c.project_id "
            "JOIN users u ON u.id=pm.user_id AND u.status='active' "
            "LEFT JOIN conversation_invitations i ON i.conversation_id=c.id AND i.user_id=pm.user_id "
            "LEFT JOIN conversation_member_roles r ON r.conversation_id=c.id AND r.user_id=pm.user_id "
            "WHERE c.id=$1 ORDER BY pm.user_id", {conversation_id});
        for (int row = 0; row < acl.rows(); ++row) {
            permissions.push_back({{"user_id", acl.get(row, 0)}, {"project_role", acl.get(row, 1)},
                                   {"room_role", acl.is_null(row, 2) ? "inherit" : acl.get(row, 2)},
                                   {"effective_role", acl.is_null(row, 3) ? Json(nullptr) : Json(acl.get(row, 3))},
                                   {"can_set_role", acl.get(row, 4) == "true"},
                                   {"resource_grants", Json::parse(acl.get(row, 5))}});
        }
        auto members = s.query(
            "SELECT user_id::text,accepted::text,NULL::text FROM conversation_invitations WHERE conversation_id=$1 "
            "UNION ALL SELECT user_id::text,'false',to_char(expires_at AT TIME ZONE 'UTC','YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') "
            "FROM conversation_invitation_codes WHERE conversation_id=$1 ORDER BY 1", {conversation_id});
        for (int row = 0; row < members.rows(); ++row) {
            invitations.push_back({{"user_id", members.get(row, 0)}, {"accepted", members.get(row, 1) == "true"}});
            if (!members.is_null(row, 2)) invitations.back()["code_expires_at"] = members.get(row, 2);
        }
        auto plugins = s.query("SELECT plugin_id FROM conversation_plugin_grants WHERE conversation_id=$1 ORDER BY plugin_id",
                               {conversation_id});
        for (int row = 0; row < plugins.rows(); ++row) grants.push_back(plugins.get(row, 0));
    }
    return {{"document", {{"version", version}, {"content", content}}}, {"versions", history},
            {"proposals", cards}, {"reminders", reminders}, {"invitations", invitations},
            {"room_role", role}, {"can_manage", manager}, {"plugin_grants", grants},
            {"member_permissions", permissions},
            {"can_write_document", document_permission(s, conversation_id, user_id, role, "doc.write")},
            {"can_review", document_permission(s, conversation_id, user_id, role, "doc.review")},
            {"document_stats_grantees", member_grants.value("doc-stats", Json::array())},
            {"plugin_member_grants", member_grants}, {"callable_plugins", callable},
            {"tool_agents", tool_agents},
            {"can_invoke_doc_stats", std::find(callable.begin(), callable.end(), "doc-stats") != callable.end()},
            {"can_invoke_room_digest", std::find(callable.begin(), callable.end(), "room-digest") != callable.end()},
            {"review_reminder_quiet_seconds", std::stoi(room.get(0, 2))},
            {"review_reminder_in_chat", !room.is_null(0, 3) && room.get(0, 3) == "true"},
            {"can_authorize_review_agent", role != "viewer" && room.get(0, 4) == user_id}};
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
        if (action == "invoke_plugin" || action == "invoke_doc_stats" || action == "invoke_room_digest") {
            const bool generic = action == "invoke_plugin";
            if (generic) require_allowed_fields(body, {"action", "plugin_id"});
            else require_allowed_fields(body, {"action"});
            const auto plugin = generic ? json_string(body, "plugin_id") :
                action == "invoke_doc_stats" ? "doc-stats" : "room-digest";
            requireRoomRole(s, project_id, conversation_id, user_id, true, "room.read", request_id);
            const auto manifest = room_plugins().find(plugin);
            if (manifest == room_plugins().end())
                throw ServiceError(403, "FORBIDDEN", "room plugin is not available");
            const auto handler = (*manifest)["handler"].get<std::string>();
            const auto audit_action = handler == "doc-stats" ? "room.invoke_doc_stats" :
                handler == "room-digest" ? "room.invoke_digest" : "room.invoke_plugin";
            if (handler == "review-reminder" || s.query(
                    "SELECT 1 FROM conversation_member_plugin_grants g JOIN project_room_plugins p USING(project_id,plugin_id) "
                    "WHERE g.conversation_id=$1 AND g.user_id=$2 AND g.plugin_id=$3 AND p.handler=$4 AND p.enabled",
                    {conversation_id, user_id, plugin, (*manifest)["binding"].get<std::string>()}).rows() != 1) {
                audit(s, "user", user_id, "room.invoke_plugin", "conversation", conversation_id, "denied", request_id,
                      {{"plugin_id", plugin}});
                s.commit();
                throw ServiceError(403, "FORBIDDEN", "room plugin is not authorized for this member");
            }
            result.update(run_read_plugin(s, conversation_id, *manifest));
            audit(s, "user", user_id, audit_action, "conversation", conversation_id, "success", request_id,
                  {{"plugin_id", plugin}});
            s.commit();
            return result;
        }
        if (action == "accept_invitation") {
            require_allowed_fields(body, {"action"});
            requireProjectRole(s, project_id, user_id, true, "room.invitation.accept", request_id);
            auto accepted = s.query("UPDATE conversation_invitations SET accepted=true "
                                    "WHERE conversation_id=$1 AND user_id=$2 RETURNING user_id",
                                    {conversation_id, user_id});
            if (accepted.rows() != 1) throw ServiceError(403, "FORBIDDEN", "room invitation is not accessible");
        } else {
            const bool review = action == "accept_proposal" || action == "reject_proposal";
            const bool doc_action = review || action == "save_document" || action == "restore_document" || action == "propose";
            const auto role = requireRoomRole(s, project_id, conversation_id, user_id, true,
                                              doc_action ? "room.read" : "room.write", request_id);
            const bool manager = room_manager(role);
            if (action == "set_room_role" || action == "grant_resource" || action == "revoke_resource") {
                if (!manager) throw ServiceError(403, "FORBIDDEN", "room management is required");
                const auto target = json_string(body, "user_id");
                require_uuid(target, "user_id");
                set_room_member_permission(s, conversation_id, project_id, room.get(0, 1), target, action, body, metadata);
            } else if (action == "grant_agent_tool" || action == "revoke_agent_tool") {
                const bool grant = action == "grant_agent_tool";
                if (grant) require_allowed_fields(body, {"action", "agent_id", "scope", "ttl_seconds"});
                else require_allowed_fields(body, {"action", "agent_id", "scope"});
                const auto agent = json_string(body, "agent_id");
                const auto scope = json_string(body, "scope");
                const auto plugin = scope.starts_with(plugin_scope_prefix) ? scope.substr(plugin_scope_prefix.size()) : "";
                require_uuid(agent, "agent_id");
                if (scope != "doc.read" && scope != "change.propose" && scope != "room.read" && !agent_plugin_id(plugin))
                    throw ServiceError(400, "VALIDATION_FAILED", "unsupported Agent tool scope");
                const auto ownership = s.query(
                    "SELECT a.owner_id::text FROM agents a JOIN project_agents pa ON pa.agent_id=a.id "
                    "WHERE pa.project_id=$1 AND a.id=$2", {project_id, agent});
                if (ownership.rows() != 1 || (ownership.get(0, 0) != user_id && (grant || !manager)))
                    throw ServiceError(403, "FORBIDDEN", "Agent tool grant is not manageable");
                metadata = {{"agent_id", agent}, {"scope", scope}};
                if (grant) {
                    requireProjectAgent(s, project_id, agent, user_id, "room.grant_agent_tool", request_id, conversation_id);
                    if (!plugin.empty() && !agent_plugin_available(s, conversation_id, plugin, user_id, user_id))
                        throw ServiceError(403, "FORBIDDEN", "plugin is not available for this Agent owner");
                    std::optional<std::string> ttl;
                    if (body.contains("ttl_seconds")) {
                        const auto seconds = document_version(body, "ttl_seconds");
                        if (seconds < 1 || seconds > 31536000)
                            throw ServiceError(400, "VALIDATION_FAILED", "ttl_seconds must be between 1 and 31536000");
                        ttl = std::to_string(seconds);
                        metadata["ttl_seconds"] = seconds;
                    }
                    s.query("INSERT INTO conversation_agent_tool_grants(conversation_id,project_id,agent_id,scope,expires_at) "
                            "VALUES($1,$2,$3,$4,clock_timestamp()+make_interval(secs => $5::double precision)) "
                            "ON CONFLICT (conversation_id,agent_id,scope) DO UPDATE SET expires_at=EXCLUDED.expires_at",
                            {conversation_id, project_id, agent, scope, ttl});
                } else {
                    s.query("DELETE FROM conversation_agent_tool_grants WHERE conversation_id=$1 AND agent_id=$2 AND scope=$3",
                            {conversation_id, agent, scope});
                }
            } else if (action == "set_review_quiet_window") {
                require_allowed_fields(body, {"action", "quiet_seconds"});
                if (!manager) throw ServiceError(403, "FORBIDDEN", "room management is required");
                const auto seconds = document_version(body, "quiet_seconds");
                if (seconds > 86400) throw ServiceError(400, "VALIDATION_FAILED", "quiet_seconds must be at most 86400");
                s.query("UPDATE conversations SET review_reminder_quiet_seconds=$2 WHERE id=$1",
                        {conversation_id, std::to_string(seconds)});
                metadata["quiet_seconds"] = seconds;
            } else if (action == "authorize_review_agent") {
                require_allowed_fields(body, {"action", "enabled"});
                if (!body.contains("enabled") || !body["enabled"].is_boolean())
                    throw ServiceError(400, "VALIDATION_FAILED", "enabled must be a boolean");
                const bool enabled = body["enabled"].get<bool>();
                if (s.query("UPDATE conversations c SET review_reminder_agent_owner_id=CASE WHEN $3::boolean "
                            "THEN a.owner_id ELSE NULL END FROM agents a WHERE c.id=$1 AND a.id=c.agent_id "
                            "AND a.owner_id=$2 RETURNING c.id", {conversation_id, user_id, enabled ? "true" : "false"}).rows() != 1)
                    throw ServiceError(403, "FORBIDDEN", "the default agent owner must authorize chat reminders");
                metadata["enabled"] = enabled;
            } else if (action == "invite" || action == "issue_invitation_code" || action == "revoke_invitation") {
                require_allowed_fields(body, {"action", "user_id"});
                const auto target = json_string(body, "user_id");
                require_uuid(target, "user_id");
                metadata["member_user_id"] = target;
                if (!manager) throw ServiceError(403, "FORBIDDEN", "room management is required");
                if (room.get(0, 2) != "invited" || target == room.get(0, 1))
                    throw ServiceError(409, "CONFLICT", "this room invitation cannot be changed");
                if (action != "revoke_invitation") {
                    auto member = s.query("SELECT 1 FROM project_members WHERE project_id=$1 AND user_id=$2",
                                          {project_id, target});
                    if (member.rows() != 1) throw ServiceError(403, "FORBIDDEN", "invitee must be a project member");
                    if (action == "issue_invitation_code") {
                        const auto accepted = s.query(
                            "SELECT 1 FROM conversation_invitations WHERE conversation_id=$1 AND user_id=$2 AND accepted",
                            {conversation_id, target});
                        if (accepted.rows() != 0) throw ServiceError(409, "CONFLICT", "member has already joined the room");
                        const auto code = random_bytes_hex(32);
                        auto issued = s.query(
                            "INSERT INTO conversation_invitation_codes(conversation_id,project_id,user_id,code_hash,expires_at) "
                            "VALUES($1,$2,$3,$4,clock_timestamp()+interval '72 hours') "
                            "ON CONFLICT (conversation_id,user_id) DO UPDATE "
                            "SET code_hash=EXCLUDED.code_hash,expires_at=EXCLUDED.expires_at "
                            "RETURNING to_char(expires_at AT TIME ZONE 'UTC','YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"')",
                            {conversation_id, project_id, target, sha256_hex(code)});
                        s.query("DELETE FROM conversation_invitations WHERE conversation_id=$1 AND user_id=$2 AND NOT accepted",
                                {conversation_id, target});
                        result["code"] = code;
                        result["code_expires_at"] = issued.get(0, 0);
                    } else {
                        s.query("DELETE FROM conversation_invitation_codes WHERE conversation_id=$1 AND user_id=$2",
                                {conversation_id, target});
                        s.query("INSERT INTO conversation_invitations(conversation_id,project_id,user_id) "
                                "VALUES($1,$2,$3) ON CONFLICT DO NOTHING", {conversation_id, project_id, target});
                    }
                } else {
                    s.query("DELETE FROM conversation_invitation_codes WHERE conversation_id=$1 AND user_id=$2",
                            {conversation_id, target});
                    s.query("DELETE FROM conversation_invitations WHERE conversation_id=$1 AND user_id=$2",
                            {conversation_id, target});
                    s.query("DELETE FROM conversation_member_roles WHERE conversation_id=$1 AND user_id=$2",
                            {conversation_id, target});
                    s.query("DELETE FROM conversation_resource_grants WHERE conversation_id=$1 AND user_id=$2",
                            {conversation_id, target});
                    s.query("DELETE FROM conversation_member_plugin_grants WHERE conversation_id=$1 AND user_id=$2",
                            {conversation_id, target});
                    // Serialize with event appends and job completion through the Run row.
                    s.query("DELETE FROM conversation_agent_tool_grants g USING agents a "
                            "WHERE g.conversation_id=$1 AND g.agent_id=a.id AND a.owner_id=$2", {conversation_id, target});
                    s.query("UPDATE runs r SET cancel_requested=true FROM agents a "
                            "WHERE r.conversation_id=$1 AND r.agent_id=a.id "
                            "AND (r.initiated_by_user_id=$2 OR a.owner_id=$2) "
                            "AND r.status IN ('queued','running')", {conversation_id, target});
                }
            } else if (action == "grant_plugin" || action == "revoke_plugin") {
                const auto plugin = json_string(body, "plugin_id");
                const auto& manifest = require_room_plugin(plugin);
                const auto& binding = manifest["binding"].get_ref<const std::string&>();
                const bool by_member = manifest["handler"] != "review-reminder";
                if (by_member) require_allowed_fields(body, {"action", "plugin_id", "user_id"});
                else require_allowed_fields(body, {"action", "plugin_id"});
                metadata["plugin_id"] = plugin;
                if (!manager) throw ServiceError(403, "FORBIDDEN", "room management is required");
                const auto target = json_string(body, "user_id");
                if (by_member) {
                    require_uuid(target, "user_id");
                    metadata["member_user_id"] = target;
                }
                if (action == "grant_plugin") {
                    auto installed = s.query("SELECT 1 FROM project_room_plugins WHERE project_id=$1 AND plugin_id=$2 AND handler=$3",
                                             {project_id, plugin, binding});
                    if (installed.rows() != 1) throw ServiceError(409, "CONFLICT", "plugin must be installed first");
                    if (by_member) {
                        requireRoomRole(s, project_id, conversation_id, target, false, "room.read", request_id);
                        s.query("INSERT INTO conversation_member_plugin_grants(conversation_id,project_id,plugin_id,user_id) "
                                "VALUES($1,$2,$3,$4) ON CONFLICT DO NOTHING", {conversation_id, project_id, plugin, target});
                    } else {
                        s.query("INSERT INTO conversation_plugin_grants(conversation_id,project_id,plugin_id) "
                                "VALUES($1,$2,$3) ON CONFLICT DO NOTHING", {conversation_id, project_id, plugin});
                    }
                } else if (by_member) {
                    s.query("DELETE FROM conversation_member_plugin_grants WHERE conversation_id=$1 AND plugin_id=$2 AND user_id=$3",
                            {conversation_id, plugin, target});
                } else {
                    s.query("DELETE FROM conversation_plugin_grants WHERE conversation_id=$1 AND plugin_id=$2",
                            {conversation_id, plugin});
                }
            } else if (doc_action) {
                if (!document_permission(s, conversation_id, user_id, role, review ? "doc.review" : "doc.write"))
                    throw ServiceError(403, "FORBIDDEN", "room document permission is required");
                const auto current = std::stoll(s.query(
                    "SELECT COALESCE(MAX(version),0)::text FROM conversation_document_versions WHERE conversation_id=$1",
                    {conversation_id}).get(0, 0));
                long long base = current;
                std::string content;
                if (review) {
                    require_allowed_fields(body, {"action", "proposal_id"});
                    auto id = json_string(body, "proposal_id");
                    require_uuid(id, "proposal_id");
                    metadata["proposal_id"] = id;
                    auto proposal = s.query("SELECT base_version::text,content,status,author_id::text,agent_id IS NULL "
                                            "FROM conversation_proposals "
                                            "WHERE conversation_id=$1 AND id=$2 FOR UPDATE", {conversation_id, id});
                    if (proposal.rows() != 1) throw ServiceError(404, "NOT_FOUND", "proposal not found");
                    if (action == "accept_proposal" && proposal.get(0, 4) == "t" && proposal.get(0, 3) == user_id)
                        throw ServiceError(403, "FORBIDDEN", "cannot accept your own proposal");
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
                    const auto id = proposal_insert(s, conversation_id, base, content, user_id);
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
        appendConversationEvent(s, conversation_id, "room.workspace.changed", Json::object(), request_id);
        s.commit();
        return result;
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::redeemRoomInvitationCode(const std::string& user_id, const std::string& project_id,
                                           const Json& body, const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    require_allowed_fields(body, {"code"});
    const auto code = trim(json_string(body, "code"));
    if (code.size() != 64 || code.find_first_not_of("0123456789abcdef") != std::string::npos)
        throw ServiceError(400, "VALIDATION_FAILED", "invalid invitation code format");
    auto s = db_.session();
    s.begin();
    try {
        requireProjectRole(s, project_id, user_id, true, "room.invitation.accept", request_id);
        auto project = s.query("SELECT status FROM projects WHERE id=$1", {project_id});
        if (project.get(0, 0) != "active") throw ServiceError(409, "CONFLICT", "project is archived");
        auto consumed = s.query(
            "DELETE FROM conversation_invitation_codes k USING conversations c, users u "
            "WHERE k.project_id=$1 AND k.user_id=$2 AND k.code_hash=$3 AND k.expires_at>clock_timestamp() "
            "AND k.conversation_id=c.id AND c.visibility='invited' AND c.status='active' AND u.id=$2 AND u.status='active' "
            "RETURNING k.conversation_id::text", {project_id, user_id, sha256_hex(code)});
        if (consumed.rows() != 1) throw ServiceError(403, "FORBIDDEN", "room invitation code is not available");
        const auto conversation_id = consumed.get(0, 0);
        s.query("INSERT INTO conversation_invitations(conversation_id,project_id,user_id,accepted) "
                "VALUES($1,$2,$3,true) ON CONFLICT (conversation_id,user_id) DO UPDATE SET accepted=true",
                {conversation_id, project_id, user_id});
        audit(s, "user", user_id, "room.redeem_invitation_code", "conversation", conversation_id, "success", request_id);
        appendConversationEvent(s, conversation_id, "room.workspace.changed", Json::object(), request_id);
        s.commit();
        return {{"ok", true}, {"conversation_id", conversation_id}};
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::roomToolNames(PgSession& s, const std::string& conversation_id, const std::string& agent_id,
                               const std::string& initiator)
{
    auto grants = s.query(
        "SELECT g.scope,a.owner_id::text FROM conversation_agent_tool_grants g JOIN conversations c ON c.id=g.conversation_id "
        "JOIN projects p ON p.id=g.project_id JOIN agents a ON a.id=g.agent_id "
        "WHERE g.conversation_id=$1 AND g.agent_id=$2 AND c.status='active' AND p.status='active' AND a.status='active' "
        "AND (g.expires_at IS NULL OR g.expires_at>clock_timestamp()) ORDER BY g.scope",
        {conversation_id, agent_id});
    Json tools = Json::array();
    for (int i = 0; i < grants.rows(); ++i) {
        const auto scope = grants.get(i, 0);
        if (scope == "doc.read") tools.push_back(read_document_tool);
        else if (scope == "change.propose") tools.push_back(propose_document_tool);
        else if (scope == "room.read") {
            tools.push_back(recent_messages_tool);
            tools.push_back(search_messages_tool);
        } else if (scope.starts_with(plugin_scope_prefix)) {
            const auto plugin = scope.substr(plugin_scope_prefix.size());
            if (agent_plugin_available(s, conversation_id, plugin, grants.get(i, 1), initiator))
                tools.push_back(std::string(plugin_tool_prefix) + plugin);
        }
    }
    return tools;
}

Json CoreService::callRoomTool(const std::string& job_id, const std::string& run_id, const std::string& lease_token,
                               const std::string& name, const std::string& arguments, int index,
                               const std::string& request_id)
{
    require_uuid(job_id, "job_id");
    require_uuid(run_id, "run_id");
    const bool document = name == read_document_tool;
    const bool recent = name == recent_messages_tool;
    const bool search = name == search_messages_tool;
    const bool propose = name == propose_document_tool;
    const auto plugin = name.starts_with(plugin_tool_prefix) ? name.substr(plugin_tool_prefix.size()) : "";
    if ((!document && !recent && !search && !propose && !agent_plugin_id(plugin)) ||
        index < 1 || index > 8 || arguments.size() > 256000)
        throw ServiceError(400, "VALIDATION_FAILED", "invalid room tool request");
    auto args = Json::parse(arguments, nullptr, false);
    if (!args.is_object()) throw ServiceError(400, "VALIDATION_FAILED", "tool arguments must be a JSON object");
    if (recent) require_allowed_fields(args, {"limit"});
    else if (search) require_allowed_fields(args, {"query"});
    else if (propose) require_allowed_fields(args, {"base_version", "content"});
    else require_allowed_fields(args, {});
    const auto limit = recent && args.contains("limit") ? document_version(args, "limit") : 20;
    if (limit < 1 || limit > 50) throw ServiceError(400, "VALIDATION_FAILED", "limit must be between 1 and 50");
    const auto query = search ? trim(json_string(args, "query")) : "";
    if (search && (query.empty() || utf8_codepoint_length(query) > 128 || query.find('\0') != std::string::npos))
        throw ServiceError(400, "VALIDATION_FAILED", "query must contain 1-128 characters without NUL");
    const auto base = propose ? document_version(args, "base_version") : 0;
    const auto content = propose ? document_content(args) : "";
    auto s = db_.session();
    auto target = s.query(
        "SELECT c.project_id::text,c.id::text,r.agent_id::text,a.owner_id::text,r.initiated_by_user_id::text "
        "FROM jobs j JOIN runs r ON r.id=j.run_id JOIN conversations c ON c.id=r.conversation_id "
        "JOIN agents a ON a.id=r.agent_id WHERE j.id=$1 AND r.id=$2 AND j.lease_token=$3 "
        "AND j.status='running' AND j.lease_until>clock_timestamp()", {job_id, run_id, lease_token});
    if (target.rows() != 1) throw ServiceError(409, "JOB_LEASE_INVALID", "job lease is invalid or expired");
    const auto project = target.get(0, 0), room = target.get(0, 1), agent = target.get(0, 2);
    const auto owner = target.get(0, 3), initiator = target.get(0, 4);
    const std::string action = plugin.empty() ? "room.tool." + name : "room.tool.plugin";
    Json metadata = {{"agent_id", agent}, {"initiated_by_user_id", initiator}};
    if (!plugin.empty()) metadata["plugin_id"] = plugin;
    s.begin();
    try {
        // Match room writes: project before Run/Job locks. Recheck the lease after waiting.
        const auto permission = propose ? "room.write" : "room.read";
        requireRoomRole(s, project, room, initiator, true, permission, request_id);
        if (owner != initiator) requireRoomRole(s, project, room, owner, false, permission, request_id);
        requireProjectAgent(s, project, agent, owner, permission, request_id, room);
        auto lease = s.query(
            "SELECT r.cancel_requested,COALESCE(r.context_end_seq,trigger.seq)::text "
            "FROM jobs j JOIN runs r ON r.id=j.run_id LEFT JOIN messages trigger ON trigger.id=r.trigger_message_id "
            "WHERE j.id=$1 AND r.id=$2 AND j.lease_token=$3 AND j.status='running' "
            "AND j.lease_until>clock_timestamp() AND r.status='running' FOR UPDATE OF j,r",
            {job_id, run_id, lease_token});
        if (lease.rows() != 1) throw ServiceError(409, "JOB_LEASE_INVALID", "job lease is invalid or expired");
        if (lease.get(0, 0) == "t") throw ServiceError(409, "RUN_CANCELLED", "run cancellation requested");
        const auto tools = roomToolNames(s, room, agent, initiator);
        if (std::find(tools.begin(), tools.end(), name) == tools.end())
            throw ServiceError(403, "FORBIDDEN", "Agent tool is not authorized in this room");
        Json result;
        if (recent || search) {
            const std::string history =
                "FROM messages WHERE conversation_id=$1 AND seq<=$2 AND status='completed' AND review_proposal_id IS NULL "
                "ORDER BY seq DESC";
            // ponytail: bound literal search to the latest 2000 messages. Add indexed search if deeper history is needed.
            const auto messages = recent
                ? s.query("SELECT seq::text,sender_type,left(content,1000) FROM "
                          "(SELECT seq,sender_type,content " + history + " LIMIT $3) m ORDER BY seq",
                          {room, lease.get(0, 1), std::to_string(limit)})
                : s.query("SELECT seq::text,sender_type,substring(content FROM greatest(1,strpos(content,$3)-80) FOR 300) FROM "
                          "(SELECT seq,sender_type,content " + history + " LIMIT 2000) m "
                          "WHERE strpos(content,$3)>0 ORDER BY seq DESC LIMIT 20",
                          {room, lease.get(0, 1), query});
            Json items = Json::array();
            for (int row = 0; row < messages.rows(); ++row)
                items.push_back({{"seq", std::stoll(messages.get(row, 0))}, {"sender_type", messages.get(row, 1)},
                                 {"content", messages.get(row, 2)}});
            result = {{"count", messages.rows()}, {recent ? "messages" : "hits", items}};
        } else if (document) {
            auto doc = s.query("SELECT version::text,content FROM conversation_document_versions "
                                    "WHERE conversation_id=$1 ORDER BY version DESC LIMIT 1", {room});
            result = {{"version", doc.rows() ? std::stoll(doc.get(0, 0)) : 0LL},
                      {"content", doc.rows() ? doc.get(0, 1) : ""}};
        } else if (!plugin.empty()) {
            result = run_read_plugin(s, room, room_plugins().at(plugin), lease.get(0, 1));
        } else {
            auto prior = s.query(
                "SELECT id::text,status,(base_version=$3 AND content=$4) FROM conversation_proposals "
                "WHERE agent_run_id=$1 AND agent_call_index=$2",
                {run_id, std::to_string(index), std::to_string(base), content});
            if (prior.rows()) {
                if (prior.get(0, 2) != "t")
                    throw ServiceError(409, "CONFLICT", "tool call index already used with different arguments");
                result = {{"proposal_id", prior.get(0, 0)}, {"status", prior.get(0, 1)}};
            } else {
                auto current = s.query("SELECT COALESCE(MAX(version),0)::text FROM conversation_document_versions "
                                       "WHERE conversation_id=$1", {room});
                if (base != std::stoll(current.get(0, 0)))
                    throw ServiceError(409, "CONFLICT", "document version changed");
                const auto id = proposal_insert(s, room, base, content, owner, agent, run_id, std::to_string(index));
                appendConversationEvent(s, room, "room.workspace.changed", Json::object(), request_id);
                result = {{"proposal_id", id}, {"status", "pending"}};
            }
            metadata["proposal_id"] = result["proposal_id"];
        }
        audit(s, "worker", agent, action, "run", run_id, "success", request_id, metadata);
        s.commit();
        return result;
    } catch (const ServiceError& error) {
        s.rollback();
        if (error.code == "FORBIDDEN") audit(s, "worker", agent, action, "run", run_id, "denied", request_id, metadata);
        throw;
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
    auto rows = s.query("SELECT plugin_id,enabled::text,handler FROM project_room_plugins WHERE project_id=$1", {project_id});
    Json items = Json::array();
    for (const auto& [id, manifest] : room_plugins().items()) {
        auto item = manifest;
        const auto& binding = manifest["binding"].get_ref<const std::string&>();
        item.erase("binding");
        item.erase("source_sha256");
        item["installed"] = false;
        item["enabled"] = false;
        for (int row = 0; row < rows.rows(); ++row) {
            if (rows.get(row, 0) != id || rows.get(row, 2) != binding) continue;
            item["installed"] = true;
            item["enabled"] = rows.get(row, 1) == "true";
        }
        items.push_back(std::move(item));
    }
    return {{"items", items}};
}

Json CoreService::updateRoomPlugin(const std::string& user_id, const std::string& project_id,
                                   const std::string& plugin_id, const Json& body, const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    const auto binding = require_room_plugin(plugin_id)["binding"].get<std::string>();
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
            s.query("INSERT INTO project_room_plugins(project_id,plugin_id,handler) VALUES($1,$2,$3) ON CONFLICT DO NOTHING",
                    {project_id, plugin_id, binding});
            if (s.query("SELECT 1 FROM project_room_plugins WHERE project_id=$1 AND plugin_id=$2 AND handler=$3",
                        {project_id, plugin_id, binding}).rows() != 1)
                throw ServiceError(409, "CONFLICT", "plugin handler changed; deploy it under a new plugin ID");
        } else if (s.query("UPDATE project_room_plugins SET enabled=$4 WHERE project_id=$1 AND plugin_id=$2 AND handler=$3 "
                           "RETURNING enabled",
                           {project_id, plugin_id, binding, action == "enable" ? "true" : "false"}).rows() != 1) {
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
    if (!room_plugins().contains("review-reminder")) return;
    auto s = db_.session();
    const auto age = std::to_string(minimum_age_seconds);
    auto rooms = s.query(
        "SELECT c.id::text,c.project_id::text FROM conversation_proposals q JOIN conversations c ON c.id=q.conversation_id "
        "JOIN projects p ON p.id=c.project_id JOIN conversation_plugin_grants g ON g.conversation_id=c.id "
        "JOIN project_room_plugins i ON i.project_id=g.project_id AND i.plugin_id=g.plugin_id "
        "WHERE q.status='pending' AND q.reminded_at IS NULL AND p.status='active' AND c.status='active' "
        "AND i.plugin_id='review-reminder' AND i.enabled AND q.created_at<=now()-make_interval(secs=>$1::int) "
        "AND (c.review_reminder_agent_owner_id IS NULL OR NOT EXISTS (SELECT 1 FROM messages m "
        "WHERE m.conversation_id=c.id AND m.review_proposal_id IS NOT NULL "
        "AND m.created_at>now()-make_interval(secs=>c.review_reminder_quiet_seconds))) "
        "GROUP BY c.id,c.project_id ORDER BY MIN(q.created_at),c.id LIMIT 100", {age});
    for (int row = 0; row < rooms.rows(); ++row) {
        const auto room = rooms.get(row, 0);
        s.begin();
        try {
            // Project writes use the same lock for membership, plugin and proposal changes.
            auto project = s.query("SELECT id FROM projects WHERE id=$1 AND status='active' FOR UPDATE SKIP LOCKED",
                                   {rooms.get(row, 1)});
            if (project.rows() == 0 || !room_plugin_granted(s, room, "review-reminder")) {
                s.commit();
                continue;
            }
            auto due = s.query(
                "SELECT q.id::text,a.id::text FROM conversations c "
                "JOIN conversation_proposals q ON q.conversation_id=c.id "
                "LEFT JOIN agents a ON a.id=c.agent_id AND a.status='active' "
                "AND a.owner_id=c.review_reminder_agent_owner_id "
                "AND EXISTS (SELECT 1 FROM project_agents pa JOIN project_members pm USING(project_id) "
                "WHERE pa.project_id=c.project_id AND pa.agent_id=a.id AND pm.user_id=a.owner_id) "
                "AND workspace_room_role(c.id,a.owner_id)<>'viewer' "
                "WHERE c.id=$1 AND c.status='active' AND q.status='pending' AND q.reminded_at IS NULL "
                "AND q.created_at<=now()-make_interval(secs=>$2::int) "
                "AND (a.id IS NULL OR NOT EXISTS (SELECT 1 FROM messages m "
                "WHERE m.conversation_id=c.id AND m.review_proposal_id IS NOT NULL "
                "AND m.created_at>now()-make_interval(secs=>c.review_reminder_quiet_seconds))) "
                "ORDER BY q.created_at,q.id LIMIT 1 FOR UPDATE OF c,q",
                {room, age});
            if (due.rows() > 0) {
                const auto proposal = due.get(0, 0);
                s.query("UPDATE conversation_proposals SET reminded_at=now() WHERE id=$1", {proposal});
                if (!due.is_null(0, 1)) {
                    const auto agent = due.get(0, 1);
                    s.query("INSERT INTO messages(id,conversation_id,sender_type,sender_id,role,content,review_proposal_id) "
                            "VALUES($1,$2,'agent',$3,'assistant',$4,$5)",
                            {uuid4(), room, agent, "【主动提醒】有一条文档变更等待审阅。请打开房间协作查看。", proposal});
                    audit(s, "system", {}, "room.review_reminder", "conversation", room, "success", uuid4(),
                          {{"agent_id", agent}, {"proposal_id", proposal}});
                }
            }
            s.commit();
        } catch (...) {
            s.rollback();
            throw;
        }
    }
}

} // namespace ws
