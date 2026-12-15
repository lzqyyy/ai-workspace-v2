#include "core.hpp"
#include <set>

namespace ws {
void CoreService::checkRequestRate(const std::string& key, int limit)
{
    auto session = db_.session();
    auto result = session.query(
        "INSERT INTO request_rate_limits(scope_key,minute,hits) "
        "VALUES ($1,floor(extract(epoch FROM statement_timestamp()) / 60)::bigint,1) "
        "ON CONFLICT (scope_key,minute) DO UPDATE SET hits=request_rate_limits.hits+1 "
        "WHERE request_rate_limits.hits < $2::integer RETURNING hits",
        {key, std::to_string(limit)});
    if (result.rows() == 0)
        throw ServiceError(429, "RATE_LIMITED", "request rate exceeded", true);
}

void CoreService::pruneRequestRates()
{
    auto session = db_.session();
    session.query("DELETE FROM request_rate_limits "
                  "WHERE minute < floor(extract(epoch FROM statement_timestamp()) / 60)::bigint - 1");
}
namespace {

Json message_json(PgResult& r, int row)
{
    return {
        {"id", r.get(row, 0)}, {"conversation_id", r.get(row, 1)}, {"seq", std::stoll(r.get(row, 2))},
        {"sender_type", r.get(row, 3)}, {"sender_id", r.is_null(row, 4) ? Json(nullptr) : Json(r.get(row, 4))},
        {"role", r.get(row, 5)}, {"content", r.get(row, 6)},
        {"run_id", r.is_null(row, 7) ? Json(nullptr) : Json(r.get(row, 7))},
        {"status", r.get(row, 8)}, {"created_at", r.get(row, 9)}};
}

const char* kMessageColumns =
    "m.id::text, m.conversation_id::text, m.seq::text, m.sender_type, m.sender_id::text, "
    "m.role, m.content, m.run_id::text, m.status, to_char(m.created_at AT TIME ZONE 'UTC', "
    "'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"')";

Json run_json(PgResult& r, int row)
{
    return {
        {"id", r.get(row, 0)}, {"conversation_id", r.get(row, 1)}, {"status", r.get(row, 2)},
        {"cancel_requested", r.get(row, 3) == "t"},
        {"error_code", r.is_null(row, 4) ? Json(nullptr) : Json(r.get(row, 4))},
        {"created_at", r.get(row, 5)},
        {"started_at", r.is_null(row, 6) ? Json(nullptr) : Json(r.get(row, 6))},
        {"finished_at", r.is_null(row, 7) ? Json(nullptr) : Json(r.get(row, 7))},
        {"agent_id", r.get(row, 8)}, {"agent_owner_id", r.get(row, 9)},
        {"initiated_by_user_id", r.get(row, 10)}};
}

const char* kRunColumns =
    "r.id::text, r.conversation_id::text, r.status, r.cancel_requested, r.error_code, "
    "to_char(r.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'), "
    "CASE WHEN r.started_at IS NULL THEN NULL ELSE to_char(r.started_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"') END, "
    "CASE WHEN r.finished_at IS NULL THEN NULL ELSE to_char(r.finished_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"') END, "
    "r.agent_id::text, (SELECT a.owner_id::text FROM agents a WHERE a.id=r.agent_id), "
    "r.initiated_by_user_id::text";

const char* kProjectColumns =
    "p.id::text, p.name, p.description, p.status, p.created_by_user_id::text, "
    "to_char(p.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'), "
    "to_char(p.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"')";

const char* kProjectMemberColumns =
    "pm.project_id::text, pm.user_id::text, u.username, u.display_name, pm.role, pm.added_by_user_id::text, "
    "to_char(pm.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'), "
    "to_char(pm.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"')";

const char* kProjectAgentColumns =
    "pa.project_id::text, pa.agent_id::text, pa.added_by_user_id::text, "
    "to_char(pa.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'), "
    "a.name, a.avatar, a.system_prompt, a.status, "
    "to_char(a.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'), "
    "p.id::text, p.name, p.provider_type, p.model_name";

const char* kCapabilityGapColumns =
    "g.id::text, g.project_id::text, g.capability, g.related_deliverable, g.timeframe, g.priority, "
    "g.acceptance_criteria, g.source, g.draft_revision::text, g.confirmed_version::text, "
    "g.confirmed_draft_revision::text, g.created_by_user_id::text, g.updated_by_user_id::text, "
    "to_char(g.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'), "
    "to_char(g.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'), "
    "v.version::text, v.draft_revision::text, v.capability, v.related_deliverable, v.timeframe, v.priority, "
    "v.acceptance_criteria, v.source, v.confirmed_by_user_id::text, "
    "to_char(v.confirmed_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"')";

Json project_json(PgResult& r, int row)
{
    return {
        {"id", r.get(row, 0)}, {"name", r.get(row, 1)},
        {"description", r.is_null(row, 2) ? Json(nullptr) : Json(r.get(row, 2))},
        {"status", r.get(row, 3)}, {"created_by_user_id", r.get(row, 4)},
        {"created_at", r.get(row, 5)}, {"updated_at", r.get(row, 6)}};
}

constexpr const char* intake_fields[] = {"goal", "deliverables", "deadline", "existing_capabilities", "constraints"};

Json project_detail(PgSession& s, const std::string& project_id, const std::string& user_id)
{
    auto r = s.query(std::string("SELECT ") + kProjectColumns +
        ",p.goal,p.deliverables,to_char(p.deadline,'YYYY-MM-DD'),p.existing_capabilities,p.constraints,p.intake_revision "
        "FROM projects p JOIN project_members m ON m.project_id=p.id WHERE p.id=$1 AND m.user_id=$2",
        {project_id, user_id});
    if (!r.rows()) throw ServiceError(403, "FORBIDDEN", "project is not accessible");
    auto result = project_json(r, 0);
    bool complete = true;
    int column = 7;
    for (const auto* key : intake_fields) {
        const bool missing = r.is_null(0, column);
        result["intake"][key] = missing ? Json(nullptr) : Json(r.get(0, column));
        if (missing) complete = false;
        ++column;
    }
    result["intake_revision"] = std::stoi(r.get(0, column));
    result["intake_complete"] = complete;
    return result;
}

bool valid_deadline(const std::string& date)
{
    if (date.size() != 10 || date[4] != '-' || date[7] != '-') return false;
    for (size_t i = 0; i < date.size(); ++i)
        if (i != 4 && i != 7 && (date[i] < '0' || date[i] > '9')) return false;
    const auto year = std::stoi(date.substr(0, 4));
    return year > 0 && (std::chrono::year(year) / std::stoi(date.substr(5, 2)) / std::stoi(date.substr(8))).ok();
}

void apply_intake(Json& target, const Json& fields)
{
    if (!fields.is_object() || fields.empty())
        throw ServiceError(400, "VALIDATION_FAILED", "intake requires at least one field");
    for (const auto& [key, value] : fields.items()) {
        if (std::find(std::begin(intake_fields), std::end(intake_fields), key) == std::end(intake_fields))
            throw ServiceError(400, "VALIDATION_FAILED", "unknown intake field");
        if (!value.is_null()) {
            const auto text = json_string(fields, key);
            if (trim(text).empty() || text.find('\0') != std::string::npos || utf8_codepoint_length(text) > 2000)
                throw ServiceError(400, "VALIDATION_FAILED", key + " must contain 1 to 2000 characters");
            if (key == "deadline" && !valid_deadline(text))
                throw ServiceError(400, "VALIDATION_FAILED", "deadline must be a valid YYYY-MM-DD date");
        }
        target[key] = value;
    }
}

void save_intake(PgSession& s, const std::string& project_id, const Json& intake, int revision)
{
    s.query("UPDATE projects SET goal=$2::jsonb->>'goal',deliverables=$2::jsonb->>'deliverables',"
            "deadline=($2::jsonb->>'deadline')::date,existing_capabilities=$2::jsonb->>'existing_capabilities',"
            "constraints=$2::jsonb->>'constraints',intake_revision=$3,updated_at=now() WHERE id=$1",
            {project_id, intake.dump(), std::to_string(revision)});
}

Json project_member_json(PgResult& r, int row)
{
    return {
        {"project_id", r.get(row, 0)}, {"user_id", r.get(row, 1)}, {"username", r.get(row, 2)},
        {"display_name", r.get(row, 3)}, {"role", r.get(row, 4)},
        {"added_by_user_id", r.is_null(row, 5) ? Json(nullptr) : Json(r.get(row, 5))},
        {"created_at", r.get(row, 6)}, {"updated_at", r.get(row, 7)}};
}

Json project_agent_json(PgResult& r, int row)
{
    return {
        {"project_id", r.get(row, 0)}, {"agent_id", r.get(row, 1)}, {"added_by_user_id", r.get(row, 2)},
        {"created_at", r.get(row, 3)},
        {"agent", {{"id", r.get(row, 1)}, {"name", r.get(row, 4)},
                   {"avatar", r.is_null(row, 5) ? Json(nullptr) : Json(r.get(row, 5))},
                   {"system_prompt", r.get(row, 6)}, {"status", r.get(row, 7)}, {"created_at", r.get(row, 8)},
                   {"model_provider", {{"id", r.get(row, 9)}, {"name", r.get(row, 10)},
                                       {"provider_type", r.get(row, 11)}, {"model_name", r.get(row, 12)}}}}}};
}

Json capability_gap_json(PgResult& r, int row)
{
    const int draft_revision = std::stoi(r.get(row, 8));
    const int confirmed_version = std::stoi(r.get(row, 9));
    const int confirmed_draft_revision = std::stoi(r.get(row, 10));
    Json confirmed = nullptr;
    if (!r.is_null(row, 15)) {
        confirmed = {
            {"version", std::stoi(r.get(row, 15))}, {"draft_revision", std::stoi(r.get(row, 16))},
            {"capability", r.get(row, 17)},
            {"related_deliverable", r.is_null(row, 18) ? Json(nullptr) : Json(r.get(row, 18))},
            {"timeframe", r.is_null(row, 19) ? Json(nullptr) : Json(r.get(row, 19))},
            {"priority", r.get(row, 20)}, {"acceptance_criteria", r.get(row, 21)},
            {"source", r.get(row, 22)}, {"confirmed_by_user_id", r.get(row, 23)},
            {"confirmed_at", r.get(row, 24)}};
    }
    return {
        {"id", r.get(row, 0)}, {"project_id", r.get(row, 1)}, {"capability", r.get(row, 2)},
        {"related_deliverable", r.is_null(row, 3) ? Json(nullptr) : Json(r.get(row, 3))},
        {"timeframe", r.is_null(row, 4) ? Json(nullptr) : Json(r.get(row, 4))},
        {"priority", r.get(row, 5)}, {"acceptance_criteria", r.get(row, 6)}, {"source", r.get(row, 7)},
        {"state", confirmed_version > 0 && draft_revision == confirmed_draft_revision ? "confirmed" : "draft"},
        {"draft_revision", draft_revision}, {"confirmed_version", confirmed_version}, {"confirmed", confirmed},
        {"created_by_user_id", r.get(row, 11)}, {"updated_by_user_id", r.get(row, 12)},
        {"created_at", r.get(row, 13)}, {"updated_at", r.get(row, 14)}};
}

struct GapDraftInput {
    std::string capability;
    std::optional<std::string> related_deliverable;
    std::optional<std::string> timeframe;
    std::string priority;
    std::string acceptance_criteria;
};

std::optional<std::string> optional_gap_text(const Json& body, const std::string& field, std::size_t max_length)
{
    if (!body.contains(field) || body[field].is_null()) return std::nullopt;
    if (!body[field].is_string()) throw ServiceError(400, "VALIDATION_FAILED", field + " must be a string or null");
    const std::string value = trim(body[field].get<std::string>());
    if (utf8_codepoint_length(value) > max_length)
        throw ServiceError(400, "VALIDATION_FAILED", field + " is too long");
    return value.empty() ? std::nullopt : std::optional<std::string>(value);
}

GapDraftInput parse_gap_draft(const Json& body)
{
    GapDraftInput input;
    input.capability = json_string(body, "capability");
    input.related_deliverable = optional_gap_text(body, "related_deliverable", 500);
    input.timeframe = optional_gap_text(body, "timeframe", 200);
    input.priority = json_string(body, "priority");
    input.acceptance_criteria = json_string(body, "acceptance_criteria");
    if (trim(input.capability).empty())
        throw ServiceError(400, "VALIDATION_FAILED", "capability is required");
    if (utf8_codepoint_length(input.capability) > 200)
        throw ServiceError(400, "VALIDATION_FAILED", "capability is too long");
    if (trim(input.acceptance_criteria).empty())
        throw ServiceError(400, "VALIDATION_FAILED", "acceptance_criteria is required");
    if (utf8_codepoint_length(input.acceptance_criteria) > 4000)
        throw ServiceError(400, "VALIDATION_FAILED", "acceptance_criteria is too long");
    if (input.priority != "low" && input.priority != "medium" && input.priority != "high" &&
        input.priority != "critical")
        throw ServiceError(400, "VALIDATION_FAILED", "priority must be low, medium, high, or critical");
    return input;
}

int expected_gap_revision(const Json& body)
{
    if (!body.contains("expected_draft_revision") || !body["expected_draft_revision"].is_number_integer())
        throw ServiceError(400, "VALIDATION_FAILED", "expected_draft_revision must be a positive integer");
    const int value = body["expected_draft_revision"].get<int>();
    if (value <= 0)
        throw ServiceError(400, "VALIDATION_FAILED", "expected_draft_revision must be a positive integer");
    return value;
}

Json load_capability_gap(PgSession& session, const std::string& project_id, const std::string& gap_id)
{
    auto gap = session.query(
        std::string("SELECT ") + kCapabilityGapColumns +
            " FROM capability_gaps g LEFT JOIN capability_gap_versions v "
            "ON v.gap_id=g.id AND v.version=g.confirmed_version WHERE g.project_id=$1 AND g.id=$2",
        {project_id, gap_id});
    if (gap.rows() != 1) throw ServiceError(404, "NOT_FOUND", "capability gap not found");
    return capability_gap_json(gap, 0);
}

const char* kConversationColumns =
    "c.id::text, c.project_id::text, c.owner_id::text, c.agent_id::text, a.name, c.title, c.status, "
    "to_char(c.created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'), "
    "to_char(c.updated_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'), c.visibility";

// Callers provide a SQL parameter or a column expression and bind user input separately.
std::string room_member_visible_to(const std::string& user)
{
    return "(c.visibility='project' OR c.owner_id=" + user +
           " OR EXISTS (SELECT 1 FROM conversation_invitations ci "
           "WHERE ci.conversation_id=c.id AND ci.user_id=" + user + " AND ci.accepted))";
}

std::string room_role_for(const std::string& user)
{
    return "workspace_room_role(c.id," + user + ")";
}

std::string room_visible_to(const std::string& user)
{
    return room_role_for(user) + " IS NOT NULL";
}

Json conversation_json(PgResult& r, int row)
{
    return {{"id", r.get(row, 0)}, {"project_id", r.get(row, 1)}, {"owner_id", r.get(row, 2)},
            {"agent_id", r.get(row, 3)}, {"agent_name", r.get(row, 4)}, {"title", r.get(row, 5)},
            {"status", r.get(row, 6)}, {"created_at", r.get(row, 7)}, {"updated_at", r.get(row, 8)},
            {"visibility", r.get(row, 9)}, {"room_role", r.get(row, 10)}};
}

Json audit_event_json(PgResult& r, int row)
{
    return {{"id", r.get(row, 0)}, {"actor_type", r.get(row, 1)},
            {"actor_id", r.get(row, 2).empty() ? Json(nullptr) : Json(r.get(row, 2))},
            {"action", r.get(row, 3)}, {"resource_type", r.get(row, 4)},
            {"resource_id", r.get(row, 5).empty() ? Json(nullptr) : Json(r.get(row, 5))},
            {"result", r.get(row, 6)}, {"request_id", r.get(row, 7)},
            {"metadata", Json::parse(r.get(row, 8))}, {"created_at", r.get(row, 9)}};
}

const std::string audit_event_columns =
    "ae.id::text,ae.actor_type,COALESCE(ae.actor_id,''),ae.action,ae.resource_type, "
    "COALESCE(ae.resource_id,''),ae.result,ae.request_id, "
    "jsonb_strip_nulls(jsonb_build_object("
    "'attempted_action',ae.metadata_jsonb->'attempted_action',"
    "'role',ae.metadata_jsonb->'role',"
    "'agent_id',ae.metadata_jsonb->'agent_id',"
    "'member_user_id',ae.metadata_jsonb->'member_user_id',"
    "'proposal_id',ae.metadata_jsonb->'proposal_id',"
    "'scope',ae.metadata_jsonb->'scope',"
    "'plugin_id',ae.metadata_jsonb->'plugin_id',"
    "'conversation_id',ae.metadata_jsonb->'conversation_id',"
    "'source_run_id',ae.metadata_jsonb->'source_run_id',"
    "'initiated_by_user_id',ae.metadata_jsonb->'initiated_by_user_id',"
    "'removed_agent_count',ae.metadata_jsonb->'removed_agent_count',"
    "'draft_revision',ae.metadata_jsonb->'draft_revision',"
    "'from_draft_revision',ae.metadata_jsonb->'from_draft_revision',"
    "'version',ae.metadata_jsonb->'version'))::text, "
    "to_char(ae.created_at AT TIME ZONE 'UTC','YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"') ";

Json audit_items(PgResult& rows)
{
    Json items = Json::array();
    for (int row = 0; row < rows.rows(); ++row) items.push_back(audit_event_json(rows, row));
    return items;
}

void require_project_role_value(const std::string& role)
{
    if (role != "owner" && role != "editor" && role != "viewer")
        throw ServiceError(400, "VALIDATION_FAILED", "role must be owner, editor, or viewer");
}

bool project_role_allows(std::string_view role, std::string_view action)
{
    unsigned mask = 0;
    if (action == "project.read" || action == "project.member.list" || action == "project.agent.list" ||
        action == "conversation.list" || action == "conversation.read" || action == "conversation.events" ||
        action == "message.list" || action == "run.read" || action == "run.events" || action == "agent.read" ||
        action == "capability_gap.list" || action == "room.read" || action == "room.invitation.accept") {
        mask = 0b111;
    } else if (action == "project.member.add" || action == "project.member.role_change" ||
               action == "project.member.remove" || action == "project.archive" ||
               action == "project.audit.read" || action == "audit.read" || action == "project.intake.update" ||
               action == "capability_gap.create" || action == "capability_gap.update" ||
               action == "capability_gap.confirm" || action == "candidate.match" || action == "room.plugin.configure") {
        mask = 0b001;
    } else if (action == "project.agent.add" || action == "project.agent.remove" ||
               action == "conversation.create" || action == "message.send" ||
               action == "run.start" || action == "run.retry" || action == "run.cancel" ||
               action == "agent.use" || action == "room.write") {
        mask = 0b011;
    }
    const unsigned role_bit = role == "owner" ? 0b001 : role == "editor" ? 0b010 : role == "viewer" ? 0b100 : 0;
    return (mask & role_bit) != 0;
}

bool project_action_changes_state(std::string_view action)
{
    return action == "project.intake.update" || action == "project.member.add" || action == "project.member.role_change" ||
           action == "project.member.remove" || action == "project.agent.add" ||
           action == "project.agent.remove" || action == "project.archive" ||
           action == "conversation.create" || action == "message.send" ||
           action == "run.start" || action == "run.retry" || action == "run.cancel" ||
           action == "agent.use" || action == "room.write" || action == "room.invitation.accept" ||
           action == "room.plugin.configure" ||
           action == "capability_gap.create" || action == "capability_gap.update" ||
           action == "capability_gap.confirm" || action == "candidate.match";
}

bool room_role_allows(std::string_view role, std::string_view action)
{
    if (action == "audit.read") return role == "owner";
    if (action == "room.write" || action == "message.send" || action == "run.start" ||
        action == "run.cancel" || action == "run.retry" || action == "agent.use")
        return role != "viewer";
    return true;
}

void require_active_project(PgSession& session, const std::string& project_id)
{
    auto project = session.query("SELECT status FROM projects WHERE id=$1", {project_id});
    if (project.rows() != 1)
        throw ServiceError(404, "NOT_FOUND", "project not found");
    if (project.get(0, 0) != "active")
        throw ServiceError(409, "CONFLICT", "project is archived");
}

std::string ensure_legacy_project(PgSession& s, const std::string& user_id, const std::string& agent_id)
{
    const std::string project_id = s.query(
        "SELECT md5('ai-workspace-v2:legacy-project:' || $1::text)::uuid", {user_id}).get(0, 0);
    s.query(
        "INSERT INTO projects(id,name,description,status,created_by_user_id) "
        "SELECT md5('ai-workspace-v2:legacy-project:' || u.id::text)::uuid, "
        "left('Legacy project - ' || COALESCE(NULLIF(btrim(u.display_name), ''), u.username), 120), "
        "'Auto-created for legacy single-user conversation compatibility.', 'active', u.id "
        "FROM users u WHERE u.id=$1 ON CONFLICT (id) DO NOTHING",
        {user_id});
    s.query(
        "INSERT INTO project_members(project_id,user_id,role,added_by_user_id) VALUES($1,$2,'owner',$2) "
        "ON CONFLICT (project_id,user_id) DO NOTHING",
        {project_id, user_id});
    s.query(
        "INSERT INTO project_agents(project_id,agent_id,added_by_user_id) VALUES($1,$2,$3) "
        "ON CONFLICT (project_id,agent_id) DO NOTHING",
        {project_id, agent_id, user_id});
    return project_id;
}

} // namespace

CoreService::CoreService(Config config)
    : config_(std::move(config)),
      db_(config_.database_url, config_.db_pool_size, config_.db_acquire_timeout_ms,
          config_.db_connect_timeout_seconds, config_.db_idle_validate_seconds) {}

void CoreService::require_uuid(const std::string& value, const std::string& field)
{
    bool valid = value.size() == 36;
    for (std::size_t i = 0; valid && i < value.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) valid = value[i] == '-';
        else valid = std::isxdigit(static_cast<unsigned char>(value[i])) != 0;
    }
    if (!valid) throw ServiceError(400, "VALIDATION_FAILED", field + " must be a UUID");
}

void CoreService::require_text(const std::string& value, const std::string& field, std::size_t max_length)
{
    if (trim(value).empty()) throw ServiceError(400, "VALIDATION_FAILED", field + " is required");
    if (utf8_codepoint_length(value) > max_length) throw ServiceError(400, "VALIDATION_FAILED", field + " is too long");
}

bool CoreService::retryable_error(const std::string& code)
{
    return code == "MODEL_TIMEOUT" || code == "MODEL_PROVIDER_ERROR" || code == "INTERNAL";
}

void CoreService::appendRunAvailable(PgSession& session, const std::string& conversation_id,
                                     const std::string& run_id, const std::string& target_agent_id,
                                     const std::string& initiated_by_user_id, const std::string& status,
                                     const std::string& request_id)
{
    appendConversationEvent(session, conversation_id, "run.available",
        {{"run_id", run_id}, {"target_agent_id", target_agent_id},
         {"initiated_by_user_id", initiated_by_user_id}, {"status", status}}, request_id);
}

void CoreService::appendConversationEvent(PgSession& session, const std::string& conversation_id,
                                          const std::string& type, const Json& payload, const std::string& request_id)
{
    // All writers hold the owning project lock until commit.
    session.query(
        "INSERT INTO conversation_events(conversation_id,seq,event_type,payload_jsonb,request_id) "
        "SELECT $1,COALESCE(MAX(seq),0)+1,$2,$3::jsonb,$4 FROM conversation_events WHERE conversation_id=$1",
        {conversation_id, type, payload.dump(), request_id});
}

void CoreService::audit(PgSession& s, const std::string& actor_type, const std::string& actor_id,
                        const std::string& action, const std::string& resource_type, const std::string& resource_id,
                        const std::string& result, const std::string& request_id, const Json& metadata)
{
    s.query(
        "INSERT INTO audit_events(actor_type,actor_id,action,resource_type,resource_id,result,request_id,metadata_jsonb) "
        "VALUES($1,$2,$3,$4,$5,$6,$7,$8::jsonb)",
        {actor_type, actor_id.empty() ? std::nullopt : std::optional<std::string>(actor_id), action,
         resource_type, resource_id.empty() ? std::nullopt : std::optional<std::string>(resource_id),
         result, request_id, metadata.dump()});
}

void CoreService::auditDenied(const std::string& user_id, const std::string& attempted_action,
                              const std::string& project_id, const std::string& request_id, const std::string& role)
{
    auto session = db_.session();
    Json metadata = {{"attempted_action", attempted_action}};
    if (!role.empty()) metadata["role"] = role;
    audit(session, "user", user_id, "permission.denied", "project", project_id, "denied", request_id, metadata);
}

std::string CoreService::requireProjectRole(PgSession& session, const std::string& project_id,
                                            const std::string& user_id, bool lock_project,
                                            const std::string& attempted_action, const std::string& request_id)
{
    auto r = lock_project
                 ? session.query(
                       "SELECT m.role FROM projects p JOIN project_members m ON m.project_id=p.id "
                       "WHERE p.id=$1 AND m.user_id=$2 FOR UPDATE OF p,m",
                       {project_id, user_id})
                 : session.query("SELECT role FROM project_members WHERE project_id=$1 AND user_id=$2",
                                 {project_id, user_id});
    if (r.rows() != 1) {
        auditDenied(user_id, attempted_action, project_id, request_id);
        throw ServiceError(403, "FORBIDDEN", "project is not accessible");
    }
    const std::string role = r.get(0, 0);
    if (!project_role_allows(role, attempted_action)) {
        auditDenied(user_id, attempted_action, project_id, request_id, role);
        throw ServiceError(403, "FORBIDDEN", "project role does not permit this action");
    }
    return role;
}

std::string CoreService::requireRoomRole(PgSession& session, const std::string& project_id,
                                        const std::string& conversation_id, const std::string& user_id,
                                        bool lock_project, const std::string& action, const std::string& request_id)
{
    (void)requireProjectRole(session, project_id, user_id, lock_project, action, request_id);
    auto access = session.query(
        "SELECT " + room_role_for("$3") + " FROM conversations c WHERE c.id=$1 AND c.project_id=$2",
        {conversation_id, project_id, user_id});
    if (access.rows() != 1 || access.is_null(0, 0))
        throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
    const auto role = access.get(0, 0);
    if (!room_role_allows(role, action)) throw ServiceError(403, "FORBIDDEN", "room role does not permit this action");
    return role;
}

std::string CoreService::requireProjectAgent(PgSession& session, const std::string& project_id,
                                             const std::string& agent_id, const std::string& user_id,
                                             const std::string& attempted_action, const std::string& request_id,
                                             const std::string& conversation_id)
{
    auto r = session.query(
        "SELECT a.model_provider_id::text FROM project_agents pa "
        "JOIN agents a ON a.id=pa.agent_id "
        "JOIN project_members owner_pm ON owner_pm.project_id=pa.project_id AND owner_pm.user_id=a.owner_id "
        "WHERE pa.project_id=$1 AND pa.agent_id=$2 AND a.status='active' AND "
        "(NULLIF($3,'') IS NULL OR EXISTS (SELECT 1 FROM conversations c "
        "WHERE c.id=NULLIF($3,'')::uuid AND c.project_id=pa.project_id AND " + room_member_visible_to("a.owner_id") + "))",
        {project_id, agent_id, conversation_id});
    if (r.rows() != 1) {
        auditDenied(user_id, attempted_action, project_id, request_id);
        throw ServiceError(403, "FORBIDDEN", "target agent is not active in this project");
    }
    return r.get(0, 0);
}

namespace {

std::string account_username(const Json& body)
{
    const auto username = trim(json_string(body, "username"));
    if (username.size() < 3 || username.size() > 80 ||
        username.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-")
            != std::string::npos || username.front() == '.' || username.front() == '_' || username.front() == '-')
        throw ServiceError(400, "VALIDATION_FAILED", "username must start with a letter or digit and contain 3-80 username characters");
    return username;
}

bool account_bootstrap_pending(PgSession& session)
{
    return session.query(
        "SELECT 1 FROM web_account_bootstrap WHERE singleton AND completed_at IS NULL "
        "AND NOT EXISTS (SELECT 1 FROM users WHERE id NOT IN "
        "('00000000-0000-4000-8000-000000000101','00000000-0000-4000-8000-000000000102'))").rows() == 1;
}

Json account_invitation(const PgResult& row, int index)
{
    return {{"id", row.get(index, 0)}, {"username", row.get(index, 1)}, {"role", row.get(index, 2)},
            {"expires_at", row.get(index, 3)}};
}

constexpr auto account_invitation_columns =
    "id::text,username,role,to_char(expires_at AT TIME ZONE 'UTC','YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"')";

} // namespace

Json CoreService::createAccount(PgSession& s, const Json& body)
{
    const auto username = account_username(body);
    const auto display_name = trim(json_string(body, "display_name", username));
    const auto password = json_string(body, "password");
    require_text(display_name, "display_name", 120);
    require_text(password, "password", 200);
    if (display_name.find('\0') != std::string::npos || password.find('\0') != std::string::npos ||
        utf8_codepoint_length(password) < 8)
        throw ServiceError(400, "VALIDATION_FAILED", "invalid display name or password");
    const auto id = uuid4();
    const auto inserted = s.query(
        "INSERT INTO users(id,username,display_name,password_hash) VALUES($1,$2,$3,$4) "
        "ON CONFLICT DO NOTHING RETURNING id", {id, username, display_name, hash_password(password)});
    if (inserted.rows() != 1) throw ServiceError(409, "CONFLICT", "username is already in use");
    return {{"id", id}, {"username", username}, {"display_name", display_name}};
}

Json CoreService::provisionUser(const Json& body)
{
    require_allowed_fields(body, {"username", "display_name", "password"});
    auto s = db_.session();
    s.begin();
    auto user = createAccount(s, body);
    audit(s, "system", {}, "auth.provision_user", "user", user["id"].get<std::string>(), "success", uuid4());
    s.commit();
    return user;
}

Json CoreService::openAccountSession(PgSession& s, const Json& user)
{
    const auto token = random_bytes_hex(32);
    s.query("INSERT INTO sessions(id,user_id,token_hash,expires_at) VALUES($1,$2,$3,now()+($4||' seconds')::interval)",
            {uuid4(), user["id"].get<std::string>(), sha256_hex(token), std::to_string(config_.session_ttl_seconds)});
    return {{"user", user}, {"token", token}};
}

Json CoreService::accountBootstrapStatus()
{
    if (config_.account_bootstrap_key.empty()) return {{"available", false}};
    auto s = db_.session();
    return {{"available", account_bootstrap_pending(s)}};
}

Json CoreService::bootstrapAccount(const Json& body, const std::string& request_id)
{
    require_allowed_fields(body, {"username", "display_name", "password", "project_name", "code"});
    const auto project_name = trim(json_string(body, "project_name"));
    require_text(project_name, "project_name", 120);
    if (project_name.find('\0') != std::string::npos)
        throw ServiceError(400, "VALIDATION_FAILED", "project name contains an invalid character");
    const auto code = trim(json_string(body, "code"));
    if (config_.account_bootstrap_key.empty())
        throw ServiceError(403, "FORBIDDEN", "web account setup is disabled");
    auto s = db_.session();
    if (code.size() != config_.account_bootstrap_key.size() ||
        CRYPTO_memcmp(code.data(), config_.account_bootstrap_key.data(), code.size()) != 0) {
        audit(s, "system", {}, "auth.bootstrap", "user", {}, "denied", request_id);
        throw ServiceError(403, "FORBIDDEN", "web account setup code is invalid");
    }
    s.begin();
    // Serialize setup with other account inserts, including the operator CLI.
    s.query("LOCK TABLE users IN SHARE ROW EXCLUSIVE MODE");
    if (!account_bootstrap_pending(s))
        throw ServiceError(409, "CONFLICT", "web account setup is already closed");
    const auto user = createAccount(s, body);
    const auto id = user["id"].get<std::string>();
    const auto project_id = insertOwnedProject(s, id, project_name, std::nullopt, request_id);
    auto result = openAccountSession(s, user);
    result["project_id"] = project_id;
    s.query("UPDATE web_account_bootstrap SET completed_at=clock_timestamp() WHERE singleton");
    audit(s, "user", id, "auth.bootstrap", "project", project_id, "success", request_id);
    s.commit();
    return result;
}

Json CoreService::listAccountInvitations(const std::string& user_id, const std::string& project_id,
                                        const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    auto s = db_.session();
    requireProjectRole(s, project_id, user_id, false, "project.member.add", request_id);
    const auto rows = s.query(std::string("SELECT ") + account_invitation_columns +
        " FROM project_account_invitations WHERE project_id=$1 AND expires_at>clock_timestamp() "
        "ORDER BY expires_at DESC,id LIMIT 100", {project_id});
    Json items = Json::array();
    for (int row = 0; row < rows.rows(); ++row) items.push_back(account_invitation(rows, row));
    return {{"items", items}};
}

Json CoreService::issueAccountInvitation(const std::string& user_id, const std::string& project_id, const Json& body,
                                        const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    require_allowed_fields(body, {"username", "role"});
    const auto username = lower(account_username(body));
    const auto role = json_string(body, "role");
    if (role != "editor" && role != "viewer")
        throw ServiceError(400, "VALIDATION_FAILED", "role must be editor or viewer");
    auto s = db_.session();
    s.begin();
    requireProjectRole(s, project_id, user_id, true, "project.member.add", request_id);
    require_active_project(s, project_id);
    if (s.query("SELECT 1 FROM users WHERE lower(username)=$1", {username}).rows() != 0)
        throw ServiceError(409, "CONFLICT", "this username already has an account");
    const auto code = random_bytes_hex(32);
    auto invite = s.query(
        "INSERT INTO project_account_invitations(id,project_id,username,role,issuer_id,code_hash,expires_at) "
        "VALUES($1,$2,$3,$4,$5,$6,clock_timestamp()+interval '72 hours') "
        "ON CONFLICT (project_id,username) DO UPDATE SET role=excluded.role,issuer_id=excluded.issuer_id,"
        "code_hash=excluded.code_hash,expires_at=excluded.expires_at RETURNING " + std::string(account_invitation_columns),
        {uuid4(), project_id, username, role, user_id, sha256_hex(code)});
    auto result = account_invitation(invite, 0);
    result["code"] = code;
    audit(s, "user", user_id, "project.account_invitation.issue", "project", project_id, "success", request_id, {{"role", role}});
    s.commit();
    return result;
}

void CoreService::revokeAccountInvitation(const std::string& user_id, const std::string& project_id,
                                         const std::string& invitation_id, const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    require_uuid(invitation_id, "invitation_id");
    auto s = db_.session();
    s.begin();
    requireProjectRole(s, project_id, user_id, true, "project.member.add", request_id);
    require_active_project(s, project_id);
    if (s.query("DELETE FROM project_account_invitations WHERE id=$1 AND project_id=$2 RETURNING id",
                {invitation_id, project_id}).rows() != 1)
        throw ServiceError(404, "NOT_FOUND", "account invitation is not available");
    audit(s, "user", user_id, "project.account_invitation.revoke", "project", project_id, "success", request_id);
    s.commit();
}

Json CoreService::acceptAccountInvitation(const Json& body, const std::string& request_id)
{
    require_allowed_fields(body, {"code", "username", "display_name", "password"});
    const auto username = lower(account_username(body));
    const auto code = trim(json_string(body, "code"));
    if (code.size() != 64 || code.find_first_not_of("0123456789abcdef") != std::string::npos)
        throw ServiceError(400, "VALIDATION_FAILED", "invalid account invitation code format");
    const auto hash = sha256_hex(code);
    auto s = db_.session();
    s.begin();
    try {
        const auto project = s.query(
            "SELECT p.id::text FROM projects p JOIN project_account_invitations i ON i.project_id=p.id "
            "WHERE i.code_hash=$1 AND i.username=$2 AND p.status='active' FOR UPDATE OF p", {hash, username});
        if (project.rows() != 1) throw ServiceError(403, "FORBIDDEN", "account invitation is not available");
        const auto project_id = project.get(0, 0);
        const auto invite = s.query(
            "DELETE FROM project_account_invitations i USING project_members m,users u "
            "WHERE i.project_id=$1 AND i.code_hash=$2 AND i.username=$3 AND i.expires_at>clock_timestamp() "
            "AND m.project_id=i.project_id AND m.user_id=i.issuer_id AND m.role='owner' "
            "AND u.id=i.issuer_id AND u.status='active' RETURNING i.issuer_id::text,i.role",
            {project_id, hash, username});
        if (invite.rows() != 1) throw ServiceError(403, "FORBIDDEN", "account invitation is not available");
        const auto user = createAccount(s, body);
        const auto id = user["id"].get<std::string>();
        const auto role = invite.get(0, 1);
        s.query("INSERT INTO project_members(project_id,user_id,role,added_by_user_id) VALUES($1,$2,$3,$4)",
                {project_id, id, role, invite.get(0, 0)});
        auto result = openAccountSession(s, user);
        result["project_id"] = project_id;
        audit(s, "user", id, "project.account_invitation.redeem", "project", project_id, "success", request_id, {{"role", role}});
        s.commit();
        return result;
    } catch (const ServiceError& error) {
        s.rollback();
        if (error.http_status == 403)
            audit(s, "system", {}, "auth.account_invitation.redeem", "user", {}, "denied", request_id);
        throw;
    }
}

Json CoreService::login(const std::string& username, const std::string& password, const std::string& request_id)
{
    require_text(username, "username", 80);
    require_text(password, "password", 200);
    if (utf8_codepoint_length(password) < 8) throw ServiceError(400, "VALIDATION_FAILED", "password must be at least 8 characters");
    auto s = db_.session();
    auto r = s.query("SELECT id::text,password_hash,display_name,status FROM users WHERE lower(username)=lower($1) LIMIT 1", {username});
    if (r.rows() != 1 || r.get(0, 3) != "active" || !verify_password(password, r.get(0, 1))) {
        audit(s, "system", {}, "auth.login", "session", {}, "denied", request_id);
        throw ServiceError(401, "AUTH_INVALID", "invalid username or password");
    }
    const std::string user_id = r.get(0, 0);
    auto result = openAccountSession(s, {{"id", user_id}, {"username", username}, {"display_name", r.get(0, 2)}});
    audit(s, "user", user_id, "auth.login", "session", {}, "success", request_id);
    return result;
}

void CoreService::logout(const std::string& token, const std::string& user_id, const std::string& request_id)
{
    if (token.empty()) throw ServiceError(401, "AUTH_REQUIRED", "authentication required");
    auto s = db_.session();
    s.query("WITH revoked AS (UPDATE sessions SET revoked_at=now() "
            "WHERE token_hash=$1 AND revoked_at IS NULL RETURNING id) "
            "SELECT pg_notify('workspace_events','session:' || id::text) FROM revoked", {sha256_hex(token)});
    audit(s, "user", user_id, "auth.logout", "session", {}, "success", request_id);
}

AuthSession CoreService::authenticate(const std::string& token, bool touch)
{
    if (token.empty()) throw ServiceError(401, "AUTH_REQUIRED", "authentication required");
    auto s = db_.session();
    auto r = s.query(
        "SELECT u.id::text,u.username,u.display_name,to_char(s.expires_at AT TIME ZONE 'UTC','YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'),s.id::text "
        "FROM sessions s JOIN users u ON u.id=s.user_id WHERE s.token_hash=$1 AND s.revoked_at IS NULL "
        "AND s.expires_at>now() AND u.status='active' LIMIT 1", {sha256_hex(token)});
    if (r.rows() != 1) throw ServiceError(401, "AUTH_REQUIRED", "session expired or invalid");
    if (touch) s.query("UPDATE sessions SET last_seen_at=now() WHERE token_hash=$1", {sha256_hex(token)});
    return {r.get(0, 0), r.get(0, 1), r.get(0, 2), token, r.get(0, 3), r.get(0, 4)};
}

Json CoreService::currentUser(const std::string& user_id)
{
    auto s = db_.session();
    auto r = s.query("SELECT id::text,username,display_name FROM users WHERE id=$1 AND status='active'", {user_id});
    if (r.rows() != 1) throw ServiceError(401, "AUTH_REQUIRED", "user unavailable");
    return {{"id", r.get(0, 0)}, {"username", r.get(0, 1)}, {"display_name", r.get(0, 2)}};
}
Json CoreService::listAgents(const std::string& user_id, const std::string&)
{
    auto s = db_.session();
    auto r = s.query(
        "SELECT a.id::text,a.name,a.avatar,a.system_prompt,a.status,"
        "to_char(a.created_at AT TIME ZONE 'UTC','YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"'),"
        "p.id::text,p.name,p.provider_type,p.model_name FROM agents a "
        "JOIN model_providers p ON p.id=a.model_provider_id WHERE a.owner_id=$1 ORDER BY a.created_at DESC", {user_id});
    Json items = Json::array();
    for (int row = 0; row < r.rows(); ++row) {
        items.push_back({
            {"id", r.get(row, 0)}, {"name", r.get(row, 1)},
            {"avatar", r.is_null(row, 2) ? Json(nullptr) : Json(r.get(row, 2))},
            {"system_prompt", r.get(row, 3)}, {"status", r.get(row, 4)}, {"created_at", r.get(row, 5)},
            {"model_provider", {{"id", r.get(row, 6)}, {"name", r.get(row, 7)},
                                {"provider_type", r.get(row, 8)}, {"model_name", r.get(row, 9)}}}});
    }
    return {{"items", items}};
}

Json CoreService::createAgent(const std::string& user_id, const Json& body, const std::string& request_id)
{
    require_allowed_fields(body, {"name", "avatar", "system_prompt", "model_provider_id"});
    const std::string name = json_string(body, "name");
    const std::string system_prompt = json_string(body, "system_prompt");
    require_text(name, "name", 80);
    if (utf8_codepoint_length(system_prompt) > 8000) throw ServiceError(400, "VALIDATION_FAILED", "system_prompt is too long");
    if (body.contains("avatar") && !body["avatar"].is_null() && !body["avatar"].is_string())
        throw ServiceError(400, "VALIDATION_FAILED", "avatar must be a string or null");
    const std::string avatar = body.contains("avatar") && body["avatar"].is_string() ? body["avatar"].get<std::string>() : "";
    if (utf8_codepoint_length(avatar) > 500000) throw ServiceError(400, "VALIDATION_FAILED", "avatar is too long");
    auto s = db_.session();
    PgResult provider;
    if (body.contains("model_provider_id") && !body["model_provider_id"].is_null()) {
        const std::string provider_id = json_string(body, "model_provider_id");
        require_uuid(provider_id, "model_provider_id");
        provider = s.query("SELECT id::text FROM model_providers WHERE id=$1 AND enabled=true", {provider_id});
    } else {
        provider = s.query("SELECT id::text FROM model_providers WHERE enabled=true ORDER BY created_at LIMIT 1");
    }
    if (provider.rows() != 1) throw ServiceError(400, "VALIDATION_FAILED", "model provider is unavailable");
    const std::string agent_id = uuid4();
    s.begin();
    try {
        s.query("INSERT INTO agents(id,owner_id,name,avatar,system_prompt,model_provider_id) VALUES($1,$2,$3,$4,$5,$6)",
                {agent_id, user_id, name, avatar.empty() ? std::nullopt : std::optional<std::string>(avatar),
                 system_prompt, provider.get(0, 0)});
        audit(s, "user", user_id, "agent.create", "agent", agent_id, "success", request_id);
        s.commit();
    } catch (...) {
        s.rollback();
        throw;
    }
    auto items = listAgents(user_id, request_id)["items"];
    for (const auto& item : items) if (item["id"] == agent_id) return item;
    throw ServiceError(500, "INTERNAL", "agent created but unavailable", true);
}

Json CoreService::listProjects(const std::string& user_id, const std::string&)
{
    auto s = db_.session();
    auto r = s.query(
        std::string("SELECT ") + kProjectColumns +
            " FROM projects p JOIN project_members m ON m.project_id=p.id "
            "WHERE m.user_id=$1 ORDER BY p.updated_at DESC, p.id",
        {user_id});
    Json items = Json::array();
    for (int row = 0; row < r.rows(); ++row) items.push_back(project_json(r, row));
    return {{"items", items}};
}

Json CoreService::createProject(const std::string& user_id, const Json& body, const std::string& request_id)
{
    require_allowed_fields(body, {"name", "description", "intake"});
    Json intake = Json::object();
    if (body.contains("intake")) apply_intake(intake, body["intake"]);
    const std::string name = json_string(body, "name");
    require_text(name, "name", 120);
    Json description = nullptr;
    if (body.contains("description") && !body["description"].is_null()) {
        if (!body["description"].is_string())
            throw ServiceError(400, "VALIDATION_FAILED", "description must be a string or null");
        description = body["description"].get<std::string>();
        if (utf8_codepoint_length(description.get<std::string>()) > 20000)
            throw ServiceError(400, "VALIDATION_FAILED", "description is too long");
    }

    auto s = db_.session();
    s.begin();
    try {
        const auto project_id = insertOwnedProject(s, user_id, name,
            description.is_null() ? std::nullopt : std::optional<std::string>(description.get<std::string>()), request_id);
        if (!intake.empty()) save_intake(s, project_id, intake, 1);
        auto project = s.query(std::string("SELECT ") + kProjectColumns + " FROM projects p WHERE p.id=$1",
                               {project_id});
        s.commit();
        return project_json(project, 0);
    } catch (...) {
        s.rollback();
        throw;
    }
}

std::string CoreService::insertOwnedProject(PgSession& s, const std::string& user_id, const std::string& name,
                                           const std::optional<std::string>& description, const std::string& request_id)
{
    const auto id = uuid4();
    s.query("INSERT INTO projects(id,name,description,created_by_user_id) VALUES($1,$2,$3,$4)",
            {id, name, description, user_id});
    s.query("INSERT INTO project_members(project_id,user_id,role,added_by_user_id) VALUES($1,$2,'owner',$2)", {id, user_id});
    audit(s, "user", user_id, "project.create", "project", id, "success", request_id);
    return id;
}

Json CoreService::getProject(const std::string& user_id, const std::string& project_id,
                             const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    auto s = db_.session();
    requireProjectRole(s, project_id, user_id, false, "project.read", request_id);
    return project_detail(s, project_id, user_id);
}

Json CoreService::updateProjectIntake(const std::string& user_id, const std::string& project_id,
                                      const Json& body, const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    auto s = db_.session();
    s.begin();
    try {
        requireProjectRole(s, project_id, user_id, true, "project.intake.update", request_id);
        require_active_project(s, project_id);
        require_allowed_fields(body, {"intake", "expected_intake_revision"});
        const auto expected = body.find("expected_intake_revision");
        if (!body.contains("intake") || expected == body.end() || !expected->is_number_integer() ||
            *expected < 1 || *expected > INT32_MAX)
            throw ServiceError(400, "VALIDATION_FAILED", "intake and positive expected_intake_revision required");
        auto current = project_detail(s, project_id, user_id);
        if (*expected != current["intake_revision"])
            throw ServiceError(409, "CONFLICT", "project intake has changed");
        auto intake = current["intake"];
        apply_intake(intake, body["intake"]);
        if (intake != current["intake"]) {
            save_intake(s, project_id, intake, expected->get<int>() + 1);
            audit(s, "user", user_id, "project.intake.update", "project", project_id, "success", request_id);
            current = project_detail(s, project_id, user_id);
        }
        s.commit();
        return current;
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::archiveProject(const std::string& user_id, const std::string& project_id,
                            const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    auto s = db_.session();
    s.begin();
    try {
        requireProjectRole(s, project_id, user_id, true, "project.archive", request_id);
        auto status = s.query("SELECT status FROM projects WHERE id=$1", {project_id});
        if (status.rows() != 1)
            throw ServiceError(404, "NOT_FOUND", "project not found");
        if (status.get(0, 0) == "archived") {
            auto project = s.query(std::string("SELECT ") + kProjectColumns + " FROM projects p WHERE p.id=$1",
                                   {project_id});
            s.commit();
            return project_json(project, 0);
        }
        auto active = s.query(
            "SELECT 1 FROM runs r JOIN conversations c ON c.id=r.conversation_id "
            "WHERE c.project_id=$1 AND r.status IN ('queued','running') LIMIT 1",
            {project_id});
        if (active.rows() == 1)
            throw ServiceError(409, "CONFLICT", "project has an active run");
        s.query("UPDATE projects SET status='archived',updated_at=now() WHERE id=$1", {project_id});
        audit(s, "user", user_id, "project.archive", "project", project_id, "success", request_id);
        auto project = s.query(std::string("SELECT ") + kProjectColumns + " FROM projects p WHERE p.id=$1",
                               {project_id});
        s.commit();
        return project_json(project, 0);
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::listProjectMembers(const std::string& user_id, const std::string& project_id,
                                     const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    auto s = db_.session();
    requireProjectRole(s, project_id, user_id, false,
                       "project.member.list", request_id);
    auto r = s.query(
        std::string("SELECT ") + kProjectMemberColumns +
            " FROM project_members pm JOIN users u ON u.id=pm.user_id "
            "WHERE pm.project_id=$1 ORDER BY CASE pm.role WHEN 'owner' THEN 0 WHEN 'editor' THEN 1 ELSE 2 END, "
            "pm.created_at, pm.user_id",
        {project_id});
    Json items = Json::array();
    for (int row = 0; row < r.rows(); ++row) items.push_back(project_member_json(r, row));
    return {{"items", items}};
}

Json CoreService::listProjectAuditEvents(const std::string& user_id, const std::string& project_id, int limit,
                                         const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    if (limit < 1 || limit > 100)
        throw ServiceError(400, "VALIDATION_FAILED", "limit must be between 1 and 100");
    auto s = db_.session();
    requireProjectRole(s, project_id, user_id, false, "audit.read", request_id);
    auto r = s.query(
        "SELECT " + audit_event_columns +
        "FROM audit_events ae WHERE "
        "(ae.resource_type='project' AND ae.resource_id=$1::text) OR "
        "(ae.resource_type='conversation' AND EXISTS (SELECT 1 FROM conversations c "
        "WHERE c.id::text=ae.resource_id AND c.project_id=$1::uuid AND " + room_member_visible_to("$3") + ")) OR "
        "(ae.resource_type='run' AND EXISTS (SELECT 1 FROM runs r JOIN conversations c ON c.id=r.conversation_id "
        "WHERE r.id::text=ae.resource_id AND c.project_id=$1::uuid AND " + room_member_visible_to("$3") + ")) OR "
        "(ae.resource_type='capability_gap' AND EXISTS (SELECT 1 FROM capability_gaps g "
        "WHERE g.id::text=ae.resource_id AND g.project_id=$1::uuid)) "
        "ORDER BY ae.created_at DESC,ae.id DESC LIMIT $2::int",
        {project_id, std::to_string(limit), user_id});
    return {{"items", audit_items(r)}};
}

Json CoreService::listRoomAuditEvents(const std::string& user_id, const std::string& conversation_id, int limit,
                                     const std::string& request_id)
{
    require_uuid(conversation_id, "conversation_id");
    if (limit < 1 || limit > 100)
        throw ServiceError(400, "VALIDATION_FAILED", "limit must be between 1 and 100");
    auto s = db_.session();
    s.begin();
    try {
        s.query("SET TRANSACTION ISOLATION LEVEL REPEATABLE READ READ ONLY");
        s.query("SET LOCAL statement_timeout='5s'");
        const auto room = s.query("SELECT project_id::text FROM conversations WHERE id=$1", {conversation_id});
        if (room.rows() != 1) throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
        requireRoomRole(s, room.get(0, 0), conversation_id, user_id, false, "audit.read", request_id);
        const std::string room_scope =
            "((ae.resource_type='conversation' AND ae.resource_id=$1::uuid::text) OR "
            "(ae.resource_type='run' AND ae.resource_id IN (SELECT id::text FROM runs WHERE conversation_id=$1::uuid)))";
        auto rows = s.query("SELECT " + audit_event_columns + "FROM audit_events ae WHERE " + room_scope +
                            " ORDER BY ae.created_at DESC,ae.id DESC LIMIT $2::int", {conversation_id, std::to_string(limit)});
        // ponytail: this on-demand global scan has a statement timeout. Use a verified checkpoint if chain size outgrows it.
        auto chain = s.query(
            "SELECT d.reason,ae.id::text FROM audit_chain_diagnostics() d "
            "LEFT JOIN audit_events ae ON ae.id=d.event_id AND " + room_scope, {conversation_id});
        if (chain.rows() != 1) throw ServiceError(500, "INTERNAL", "audit diagnosis is unavailable", true);
        auto result = Json{{"items", audit_items(rows)}, {"chain", {
            {"scope", "global"}, {"ok", chain.is_null(0, 0)},
            {"reason", chain.is_null(0, 0) ? Json(nullptr) : Json(chain.get(0, 0))},
            {"break_at_event_id", chain.is_null(0, 1) ? Json(nullptr) : Json(chain.get(0, 1))}
        }}};
        s.commit();
        return result;
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::addProjectMember(const std::string& user_id, const std::string& project_id, const Json& body,
                                   const std::string& request_id)
{
    require_allowed_fields(body, {"user_id", "role"});
    const std::string target_user_id = json_string(body, "user_id");
    const std::string role = json_string(body, "role");
    require_uuid(project_id, "project_id");
    require_uuid(target_user_id, "user_id");
    require_project_role_value(role);

    auto s = db_.session();
    s.begin();
    try {
        requireProjectRole(s, project_id, user_id, true, "project.member.add", request_id);
        require_active_project(s, project_id);
        auto target = s.query("SELECT id::text FROM users WHERE id=$1 AND status='active'", {target_user_id});
        if (target.rows() != 1) throw ServiceError(404, "NOT_FOUND", "user not found");
        if (s.query("SELECT 1 FROM candidate_results r JOIN candidate_matches m ON m.id=r.match_id "
                    "JOIN candidate_profiles c ON c.id=r.profile_id WHERE m.project_id=$1 AND c.user_id=$2 "
                    "AND c.kind<>'resource' AND r.shown LIMIT 1", {project_id,target_user_id}).rows())
        {
            s.rollback();
            audit(s, "user", user_id, "project.member.add", "project", project_id, "denied", request_id);
            throw ServiceError(409, "CONFLICT", "direct membership is unavailable, use bilateral invitation");
        }
        auto inserted = s.query(
            "INSERT INTO project_members(project_id,user_id,role,added_by_user_id) VALUES($1,$2,$3,$4) "
            "ON CONFLICT (project_id,user_id) DO NOTHING RETURNING user_id::text",
            {project_id, target_user_id, role, user_id});
        if (inserted.rows() == 0) throw ServiceError(409, "CONFLICT", "user is already a project member");
        audit(s, "user", user_id, "project.member.add", "project", project_id, "success", request_id,
              {{"member_user_id", target_user_id}, {"role", role}});
        auto member = s.query(
            std::string("SELECT ") + kProjectMemberColumns +
                " FROM project_members pm JOIN users u ON u.id=pm.user_id WHERE pm.project_id=$1 AND pm.user_id=$2",
            {project_id, target_user_id});
        s.commit();
        return project_member_json(member, 0);
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::updateProjectMember(const std::string& user_id, const std::string& project_id,
                                      const std::string& target_user_id, const Json& body,
                                      const std::string& request_id)
{
    require_allowed_fields(body, {"role"});
    const std::string role = json_string(body, "role");
    require_uuid(project_id, "project_id");
    require_uuid(target_user_id, "user_id");
    require_project_role_value(role);

    auto s = db_.session();
    s.begin();
    try {
        requireProjectRole(s, project_id, user_id, true, "project.member.role_change", request_id);
        require_active_project(s, project_id);
        auto target = s.query(
            "SELECT pm.role,u.username,u.display_name FROM project_members pm JOIN users u ON u.id=pm.user_id "
            "WHERE pm.project_id=$1 AND pm.user_id=$2 FOR UPDATE OF pm",
            {project_id, target_user_id});
        if (target.rows() != 1) throw ServiceError(404, "NOT_FOUND", "project member not found");
        const std::string current_role = target.get(0, 0);
        if (current_role == "owner" && role != "owner") {
            auto owners = s.query("SELECT count(*)::text FROM project_members WHERE project_id=$1 AND role='owner'",
                                  {project_id});
            if (std::stoi(owners.get(0, 0)) <= 1)
                throw ServiceError(409, "CONFLICT", "cannot downgrade the last project owner");
            s.query("UPDATE candidate_matches SET revoked=true WHERE project_id=$1 AND owner_id=$2", {project_id, target_user_id});
        }
        s.query("UPDATE project_members SET role=$1,updated_at=now() WHERE project_id=$2 AND user_id=$3",
                {role, project_id, target_user_id});
        audit(s, "user", user_id, "project.member.role_change", "project", project_id, "success", request_id,
              {{"member_user_id", target_user_id}, {"from_role", current_role}, {"to_role", role}});
        auto member = s.query(
            std::string("SELECT ") + kProjectMemberColumns +
                " FROM project_members pm JOIN users u ON u.id=pm.user_id WHERE pm.project_id=$1 AND pm.user_id=$2",
            {project_id, target_user_id});
        s.commit();
        return project_member_json(member, 0);
    } catch (...) {
        s.rollback();
        throw;
    }
}

void CoreService::removeProjectMember(const std::string& user_id, const std::string& project_id,
                                      const std::string& target_user_id, const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    require_uuid(target_user_id, "user_id");
    auto s = db_.session();
    s.begin();
    try {
        requireProjectRole(s, project_id, user_id, true, "project.member.remove", request_id);
        require_active_project(s, project_id);
        auto target = s.query(
            "SELECT pm.role FROM project_members pm WHERE pm.project_id=$1 AND pm.user_id=$2 FOR UPDATE OF pm",
            {project_id, target_user_id});
        if (target.rows() != 1) throw ServiceError(404, "NOT_FOUND", "project member not found");
        if (target.get(0, 0) == "owner") {
            auto owners = s.query("SELECT count(*)::text FROM project_members WHERE project_id=$1 AND role='owner'",
                                  {project_id});
            if (std::stoi(owners.get(0, 0)) <= 1)
                throw ServiceError(409, "CONFLICT", "cannot remove the last project owner");
        }
        auto active = s.query(
            "SELECT 1 FROM runs r JOIN conversations c ON c.id=r.conversation_id "
            "JOIN agents a ON a.id=r.agent_id "
            "WHERE c.project_id=$1 AND (r.initiated_by_user_id=$2 OR a.owner_id=$2) "
            "AND r.status IN ('queued','running') LIMIT 1",
            {project_id, target_user_id});
        if (active.rows() == 1)
            throw ServiceError(409, "CONFLICT", "member has an active run in this project");
        if (target.get(0, 0) == "owner")
            s.query("UPDATE candidate_matches SET revoked=true WHERE project_id=$1 AND owner_id=$2", {project_id, target_user_id});
        auto removed_agents = s.query(
            "DELETE FROM project_agents pa USING agents a "
            "WHERE pa.project_id=$1 AND pa.agent_id=a.id AND a.owner_id=$2 RETURNING pa.agent_id::text",
            {project_id, target_user_id});
        auto invited_rooms = s.query("SELECT conversation_id::text FROM conversation_invitations "
                                     "WHERE project_id=$1 AND user_id=$2", {project_id, target_user_id});
        s.query("DELETE FROM project_members WHERE project_id=$1 AND user_id=$2", {project_id, target_user_id});
        for (int row = 0; row < invited_rooms.rows(); ++row)
            appendConversationEvent(s, invited_rooms.get(row, 0), "room.workspace.changed", Json::object(), request_id);
        audit(s, "user", user_id, "project.member.remove", "project", project_id, "success", request_id,
              {{"member_user_id", target_user_id}, {"removed_agent_count", removed_agents.rows()}});
        s.commit();
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::listProjectAgents(const std::string& user_id, const std::string& project_id,
                                    const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    auto s = db_.session();
    requireProjectRole(s, project_id, user_id, false,
                       "project.agent.list", request_id);
    auto r = s.query(
        std::string("SELECT ") + kProjectAgentColumns +
            " FROM project_agents pa JOIN agents a ON a.id=pa.agent_id "
            "JOIN model_providers p ON p.id=a.model_provider_id "
            "WHERE pa.project_id=$1 ORDER BY pa.created_at, pa.agent_id",
        {project_id});
    Json items = Json::array();
    for (int row = 0; row < r.rows(); ++row) items.push_back(project_agent_json(r, row));
    return {{"items", items}};
}

Json CoreService::addProjectAgent(const std::string& user_id, const std::string& project_id, const Json& body,
                                  const std::string& request_id)
{
    require_allowed_fields(body, {"agent_id"});
    const std::string agent_id = json_string(body, "agent_id");
    require_uuid(project_id, "project_id");
    require_uuid(agent_id, "agent_id");

    auto s = db_.session();
    s.begin();
    try {
        const std::string role = requireProjectRole(s, project_id, user_id, true,
                                                     "project.agent.add", request_id);
        require_active_project(s, project_id);
        auto agent = s.query("SELECT owner_id::text,status FROM agents WHERE id=$1", {agent_id});
        if (agent.rows() != 1 || agent.get(0, 0) != user_id || agent.get(0, 1) != "active") {
            auditDenied(user_id, "project.agent.add", project_id, request_id, role);
            throw ServiceError(403, "FORBIDDEN", "only the active owner may add this agent");
        }
        auto inserted = s.query(
            "INSERT INTO project_agents(project_id,agent_id,added_by_user_id) VALUES($1,$2,$3) "
            "ON CONFLICT (project_id,agent_id) DO NOTHING RETURNING agent_id::text",
            {project_id, agent_id, user_id});
        if (inserted.rows() == 0) throw ServiceError(409, "CONFLICT", "agent is already in this project");
        audit(s, "user", user_id, "project.agent.add", "project", project_id, "success", request_id,
              {{"agent_id", agent_id}});
        auto project_agent = s.query(
            std::string("SELECT ") + kProjectAgentColumns +
                " FROM project_agents pa JOIN agents a ON a.id=pa.agent_id "
                "JOIN model_providers p ON p.id=a.model_provider_id WHERE pa.project_id=$1 AND pa.agent_id=$2",
            {project_id, agent_id});
        s.commit();
        return project_agent_json(project_agent, 0);
    } catch (...) {
        s.rollback();
        throw;
    }
}

void CoreService::removeProjectAgent(const std::string& user_id, const std::string& project_id,
                                     const std::string& agent_id, const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    require_uuid(agent_id, "agent_id");
    auto s = db_.session();
    s.begin();
    try {
        const std::string role = requireProjectRole(s, project_id, user_id, true,
                                                     "project.agent.remove", request_id);
        require_active_project(s, project_id);
        auto agent = s.query(
            "SELECT a.owner_id::text FROM project_agents pa JOIN agents a ON a.id=pa.agent_id "
            "WHERE pa.project_id=$1 AND pa.agent_id=$2 FOR UPDATE OF pa",
            {project_id, agent_id});
        if (agent.rows() != 1) throw ServiceError(404, "NOT_FOUND", "project agent not found");
        if (role == "editor" && agent.get(0, 0) != user_id) {
            auditDenied(user_id, "project.agent.remove", project_id, request_id, role);
            throw ServiceError(403, "FORBIDDEN", "editors may only remove their own agents");
        }
        auto active = s.query(
            "SELECT 1 FROM runs r JOIN conversations c ON c.id=r.conversation_id "
            "WHERE c.project_id=$1 AND r.agent_id=$2 AND r.status IN ('queued','running') LIMIT 1",
            {project_id, agent_id});
        if (active.rows() == 1)
            throw ServiceError(409, "CONFLICT", "agent has an active run in this project");
        s.query("DELETE FROM project_agents WHERE project_id=$1 AND agent_id=$2", {project_id, agent_id});
        audit(s, "user", user_id, "project.agent.remove", "project", project_id, "success", request_id,
              {{"agent_id", agent_id}});
        s.commit();
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::listCapabilityGaps(const std::string& user_id, const std::string& project_id,
                                     const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    auto s = db_.session();
    requireProjectRole(s, project_id, user_id, false, "capability_gap.list", request_id);
    auto gaps = s.query(
        std::string("SELECT ") + kCapabilityGapColumns +
            " FROM capability_gaps g LEFT JOIN capability_gap_versions v "
            "ON v.gap_id=g.id AND v.version=g.confirmed_version "
            "WHERE g.project_id=$1 ORDER BY g.created_at,g.id",
        {project_id});
    Json items = Json::array();
    for (int row = 0; row < gaps.rows(); ++row) items.push_back(capability_gap_json(gaps, row));
    return {{"items", items}};
}

Json CoreService::createCapabilityGap(const std::string& user_id, const std::string& project_id,
                                      const Json& body, const std::string& request_id)
{
    require_allowed_fields(body, {"capability", "related_deliverable", "timeframe", "priority",
                                  "acceptance_criteria"});
    require_uuid(project_id, "project_id");
    const GapDraftInput input = parse_gap_draft(body);
    const std::string gap_id = uuid4();
    auto s = db_.session();
    s.begin();
    try {
        requireProjectRole(s, project_id, user_id, true, "capability_gap.create", request_id);
        require_active_project(s, project_id);
        s.query(
            "INSERT INTO capability_gaps(id,project_id,capability,related_deliverable,timeframe,priority,"
            "acceptance_criteria,created_by_user_id,updated_by_user_id) VALUES($1,$2,$3,$4,$5,$6,$7,$8,$8)",
            {gap_id, project_id, input.capability, input.related_deliverable, input.timeframe, input.priority,
             input.acceptance_criteria, user_id});
        audit(s, "user", user_id, "capability_gap.create", "capability_gap", gap_id, "success", request_id,
              {{"project_id", project_id}, {"draft_revision", 1}});
        Json result = load_capability_gap(s, project_id, gap_id);
        s.commit();
        return result;
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::updateCapabilityGap(const std::string& user_id, const std::string& project_id,
                                      const std::string& gap_id, const Json& body,
                                      const std::string& request_id)
{
    require_allowed_fields(body, {"capability", "related_deliverable", "timeframe", "priority",
                                  "acceptance_criteria", "expected_draft_revision"});
    require_uuid(project_id, "project_id");
    require_uuid(gap_id, "gap_id");
    const GapDraftInput input = parse_gap_draft(body);
    const int expected_revision = expected_gap_revision(body);
    auto s = db_.session();
    s.begin();
    try {
        requireProjectRole(s, project_id, user_id, true, "capability_gap.update", request_id);
        require_active_project(s, project_id);
        auto current = s.query(
            "SELECT draft_revision::text FROM capability_gaps WHERE project_id=$1 AND id=$2 FOR UPDATE",
            {project_id, gap_id});
        if (current.rows() != 1) throw ServiceError(404, "NOT_FOUND", "capability gap not found");
        if (std::stoi(current.get(0, 0)) != expected_revision)
            throw ServiceError(409, "CONFLICT", "capability gap draft has changed");
        const int next_revision = expected_revision + 1;
        s.query(
            "UPDATE capability_gaps SET capability=$1,related_deliverable=$2,timeframe=$3,priority=$4,"
            "acceptance_criteria=$5,draft_revision=$6,updated_by_user_id=$7,updated_at=now() "
            "WHERE project_id=$8 AND id=$9",
            {input.capability, input.related_deliverable, input.timeframe, input.priority,
             input.acceptance_criteria, std::to_string(next_revision), user_id, project_id, gap_id});
        audit(s, "user", user_id, "capability_gap.update", "capability_gap", gap_id, "success", request_id,
              {{"project_id", project_id}, {"from_draft_revision", expected_revision},
               {"draft_revision", next_revision}});
        Json result = load_capability_gap(s, project_id, gap_id);
        s.commit();
        return result;
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::confirmCapabilityGap(const std::string& user_id, const std::string& project_id,
                                       const std::string& gap_id, const Json& body,
                                       const std::string& request_id)
{
    require_allowed_fields(body, {"expected_draft_revision"});
    require_uuid(project_id, "project_id");
    require_uuid(gap_id, "gap_id");
    const int expected_revision = expected_gap_revision(body);
    auto s = db_.session();
    s.begin();
    try {
        requireProjectRole(s, project_id, user_id, true, "capability_gap.confirm", request_id);
        require_active_project(s, project_id);
        auto current = s.query(
            "SELECT draft_revision::text,confirmed_version::text,confirmed_draft_revision::text "
            "FROM capability_gaps WHERE project_id=$1 AND id=$2 FOR UPDATE",
            {project_id, gap_id});
        if (current.rows() != 1) throw ServiceError(404, "NOT_FOUND", "capability gap not found");
        const int draft_revision = std::stoi(current.get(0, 0));
        const int confirmed_version = std::stoi(current.get(0, 1));
        const int confirmed_draft_revision = std::stoi(current.get(0, 2));
        if (draft_revision != expected_revision)
            throw ServiceError(409, "CONFLICT", "capability gap draft has changed");
        if (confirmed_version == 0 || confirmed_draft_revision != draft_revision) {
            const int next_version = confirmed_version + 1;
            s.query(
                "INSERT INTO capability_gap_versions(gap_id,version,draft_revision,capability,related_deliverable,"
                "timeframe,priority,acceptance_criteria,source,confirmed_by_user_id) "
                "SELECT id,$1,draft_revision,capability,related_deliverable,timeframe,priority,acceptance_criteria,"
                "source,$2 FROM capability_gaps WHERE project_id=$3 AND id=$4",
                {std::to_string(next_version), user_id, project_id, gap_id});
            s.query(
                "UPDATE capability_gaps SET confirmed_version=$1,confirmed_draft_revision=draft_revision,"
                "updated_at=now() WHERE project_id=$2 AND id=$3",
                {std::to_string(next_version), project_id, gap_id});
            audit(s, "user", user_id, "capability_gap.confirm", "capability_gap", gap_id, "success", request_id,
                  {{"project_id", project_id}, {"version", next_version}, {"draft_revision", draft_revision}});
        }
        Json result = load_capability_gap(s, project_id, gap_id);
        s.commit();
        return result;
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::listConversations(const std::string& user_id, const std::string&)
{
    auto s = db_.session();
    auto r = s.query(
        std::string("SELECT ") + kConversationColumns + "," + room_role_for("$1") +
            " FROM conversations c JOIN agents a ON a.id=c.agent_id "
            "JOIN project_members pm ON pm.project_id=c.project_id "
            "WHERE pm.user_id=$1 AND " + room_visible_to("$1") + " ORDER BY c.updated_at DESC, c.id",
        {user_id});
    Json items = Json::array();
    for (int row = 0; row < r.rows(); ++row) items.push_back(conversation_json(r, row));
    return {{"items", items}};
}

Json CoreService::listProjectConversations(const std::string& user_id, const std::string& project_id,
                                           const std::string& request_id)
{
    require_uuid(project_id, "project_id");
    auto s = db_.session();
    requireProjectRole(s, project_id, user_id, false,
                       "conversation.list", request_id);
    auto r = s.query(
        std::string("SELECT ") + kConversationColumns + "," + room_role_for("$2") +
            " FROM conversations c JOIN agents a ON a.id=c.agent_id "
            "WHERE c.project_id=$1 AND " + room_visible_to("$2") + " ORDER BY c.updated_at DESC, c.id",
        {project_id, user_id});
    Json items = Json::array();
    for (int row = 0; row < r.rows(); ++row) items.push_back(conversation_json(r, row));
    return {{"items", items}};
}

Json CoreService::createConversation(const std::string& user_id, const Json& body, const std::string& request_id)
{
    require_allowed_fields(body, {"agent_id", "title"});
    const std::string agent_id = json_string(body, "agent_id");
    require_uuid(agent_id, "agent_id");
    std::string title = json_string(body, "title");
    if (trim(title).empty()) title = "New conversation";
    require_text(title, "title", 200);

    auto s = db_.session();
    auto agent = s.query("SELECT id::text FROM agents WHERE id=$1 AND owner_id=$2 AND status='active'",
                         {agent_id, user_id});
    if (agent.rows() != 1) throw ServiceError(403, "FORBIDDEN", "agent is not accessible");
    const std::string id = uuid4();
    s.begin();
    try {
        const std::string project_id = ensure_legacy_project(s, user_id, agent_id);
        require_active_project(s, project_id);
        s.query(
            "INSERT INTO conversations(id,owner_id,agent_id,project_id,title) VALUES($1,$2,$3,$4,$5)",
            {id, user_id, agent_id, project_id, title});
        auto conversation = s.query(
            std::string("SELECT ") + kConversationColumns + "," + room_role_for("$2") +
                " FROM conversations c JOIN agents a ON a.id=c.agent_id WHERE c.id=$1",
            {id, user_id});
        audit(s, "user", user_id, "conversation.create", "conversation", id, "success", request_id,
              {{"project_id", project_id}, {"agent_id", agent_id}});
        s.commit();
        return conversation_json(conversation, 0);
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::createProjectConversation(const std::string& user_id, const std::string& project_id,
                                            const Json& body, const std::string& request_id)
{
    require_allowed_fields(body, {"agent_id", "title", "visibility"});
    const auto visibility = json_string(body, "visibility", "project");
    if (visibility != "project" && visibility != "invited")
        throw ServiceError(400, "VALIDATION_FAILED", "visibility must be project or invited");
    const std::string agent_id = json_string(body, "agent_id");
    require_uuid(project_id, "project_id");
    require_uuid(agent_id, "agent_id");
    std::string title = json_string(body, "title");
    if (trim(title).empty()) title = "New conversation";
    require_text(title, "title", 200);

    auto s = db_.session();
    s.begin();
    try {
        const std::string role = requireProjectRole(s, project_id, user_id, true,
                                                     "conversation.create", request_id);
        auto project = s.query("SELECT status FROM projects WHERE id=$1", {project_id});
        if (project.rows() != 1 || project.get(0, 0) != "active")
            throw ServiceError(409, "CONFLICT", "project is archived");
        (void)requireProjectAgent(s, project_id, agent_id, user_id, "conversation.create", request_id);

        const std::string id = uuid4();
        s.query(
            "INSERT INTO conversations(id,owner_id,agent_id,project_id,title,visibility) VALUES($1,$2,$3,$4,$5,$6)",
            {id, user_id, agent_id, project_id, title, visibility});
        auto conversation = s.query(
            std::string("SELECT ") + kConversationColumns + "," + room_role_for("$2") +
                " FROM conversations c JOIN agents a ON a.id=c.agent_id WHERE c.id=$1",
            {id, user_id});
        audit(s, "user", user_id, "conversation.create", "conversation", id, "success", request_id,
              {{"project_id", project_id}, {"agent_id", agent_id}, {"role", role}});
        s.commit();
        return conversation_json(conversation, 0);
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::listMessages(const std::string& user_id, const std::string& conversation_id,
                               long long after_seq, int limit, const std::string& request_id)
{
    require_uuid(conversation_id, "conversation_id");
    auto s = db_.session();
    auto conversation = s.query("SELECT project_id::text FROM conversations WHERE id=$1", {conversation_id});
    if (conversation.rows() != 1) throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
    requireRoomRole(s, conversation.get(0, 0), conversation_id, user_id, false,
                       "message.list", request_id);
    auto r = s.query(std::string("SELECT ") + kMessageColumns +
                         " FROM messages m WHERE m.conversation_id=$1 AND m.seq>$2 "
                         "ORDER BY m.seq LIMIT $3::int",
                     {conversation_id, std::to_string(after_seq), std::to_string(limit + 1)});
    Json items = Json::array();
    const int returned = std::min(limit, r.rows());
    for (int row = 0; row < returned; ++row) items.push_back(message_json(r, row));
    long long next_after_seq = after_seq;
    if (returned > 0) next_after_seq = std::stoll(r.get(returned - 1, 2));
    return {{"items", items}, {"has_more", r.rows() > limit}, {"next_after_seq", next_after_seq}};
}

Json CoreService::sendMessage(const std::string& user_id, const std::string& conversation_id, const Json& body,
                              const std::string& client_request_id, const std::string& request_id)
{
    require_allowed_fields(body, {"content", "client_request_id", "target_agent_id"});
    require_uuid(conversation_id, "conversation_id");
    const std::string content = json_string(body, "content");
    const std::string target_agent_id = json_string(body, "target_agent_id");
    require_text(content, "content", 32000);
    require_uuid(target_agent_id, "target_agent_id");
    if (client_request_id.empty())
        throw ServiceError(400, "VALIDATION_FAILED", "client_request_id is required");
    if (utf8_codepoint_length(client_request_id) < 8 || utf8_codepoint_length(client_request_id) > 100)
        throw ServiceError(400, "VALIDATION_FAILED", "client_request_id must be 8-100 characters");

    auto s = db_.session();
    s.begin();
    try {
        const std::string duplicate_sql = std::string("SELECT ") + kMessageColumns +
            ",r.id::text,r.status,r.agent_id::text FROM messages m JOIN runs r ON r.id=m.run_id "
            "WHERE m.conversation_id=$1 AND m.sender_id=$2 AND m.client_request_id=$3 "
            "AND m.sender_type='user' AND m.chat_mentions IS NULL LIMIT 1";
        auto duplicate_json = [](PgResult& existing) {
            return Json{{"message", message_json(existing, 0)}, {"run_id", existing.get(0, 10)},
                        {"status", existing.get(0, 11)}, {"target_agent_id", existing.get(0, 12)},
                        {"events_url", "/api/v1/runs/" + existing.get(0, 10) + "/events"},
                        {"duplicate", true}};
        };

        auto conversation_project = s.query("SELECT project_id::text FROM conversations WHERE id=$1",
                                            {conversation_id});
        if (conversation_project.rows() != 1)
            throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
        const std::string project_id = conversation_project.get(0, 0);
        // ponytail: project row lock serializes conversation writes with member/agent removal;
        // narrow to per-conversation locks if project-level write throughput becomes a problem.
        const std::string role = requireRoomRole(s, project_id, conversation_id, user_id, true,
                                                     "message.send", request_id);
        auto project = s.query("SELECT status FROM projects WHERE id=$1", {project_id});
        if (project.rows() != 1 || project.get(0, 0) != "active")
            throw ServiceError(409, "CONFLICT", "project is archived");
        auto conversation = s.query(
            "SELECT status FROM conversations WHERE id=$1 AND project_id=$2 FOR UPDATE",
            {conversation_id, project_id});
        if (conversation.rows() != 1)
            throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
        if (conversation.get(0, 0) != "active")
            throw ServiceError(409, "CONFLICT", "conversation is archived");

        auto existing = s.query(duplicate_sql, {conversation_id, user_id, client_request_id});
        if (existing.rows() == 1) {
            s.commit();
            return duplicate_json(existing);
        }
        if (s.query("SELECT 1 FROM messages WHERE conversation_id=$1 AND sender_id=$2 AND client_request_id=$3 "
                    "AND sender_type='user' AND chat_mentions IS NOT NULL", {conversation_id, user_id, client_request_id}).rows())
            throw ServiceError(409, "CONFLICT", "client_request_id is already used by room chat");

        const std::string provider_id = requireProjectAgent(
            s, project_id, target_agent_id, user_id, "message.send", request_id, conversation_id);
        auto active = s.query(
            "SELECT 1 FROM runs WHERE conversation_id=$1 AND status IN ('queued','running') LIMIT 1",
            {conversation_id});
        if (active.rows() == 1)
            throw ServiceError(409, "CONFLICT", "conversation already has an active run");

        const std::string message_id = uuid4();
        const std::string run_id = uuid4();
        auto msg = s.query(
            "INSERT INTO messages(id,conversation_id,sender_type,sender_id,role,content,status,client_request_id) "
            "VALUES($1,$2,'user',$3,'user',$4,'completed',$5) "
            "ON CONFLICT (conversation_id,sender_id,client_request_id) "
            "WHERE sender_type='user' AND sender_id IS NOT NULL AND client_request_id IS NOT NULL "
            "DO NOTHING RETURNING id::text,conversation_id::text,seq::text,"
            "sender_type,sender_id::text,role,content,run_id::text,status,"
            "to_char(created_at AT TIME ZONE 'UTC','YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"')",
            {message_id, conversation_id, user_id, content, client_request_id});
        if (msg.rows() == 0) {
            auto existing = s.query(duplicate_sql, {conversation_id, user_id, client_request_id});
            if (existing.rows() != 1)
                throw ServiceError(500, "INTERNAL", "duplicate message is unavailable", true);
            s.commit();
            return duplicate_json(existing);
        }
        s.query("INSERT INTO runs(id,conversation_id,agent_id,trigger_message_id,model_provider_id,status,initiated_by_user_id) "
                "VALUES($1,$2,$3,$4,$5,'queued',$6)",
                {run_id, conversation_id, target_agent_id, message_id, provider_id, user_id});
        s.query("UPDATE messages SET run_id=$1 WHERE id=$2", {run_id, message_id});
        enqueueRun(s, conversation_id, run_id, target_agent_id, user_id, request_id);
        audit(s, "user", user_id, "message.send", "run", run_id, "success", request_id,
              {{"conversation_id", conversation_id}, {"agent_id", target_agent_id}, {"role", role},
               {"initiated_by_user_id", user_id}});
        audit(s, "user", user_id, "run.start", "run", run_id, "success", request_id,
              {{"conversation_id", conversation_id}, {"agent_id", target_agent_id},
               {"initiated_by_user_id", user_id}});
        s.commit();
        Json message = message_json(msg, 0);
        message["run_id"] = run_id;
        return {{"message", message}, {"run_id", run_id}, {"status", "queued"},
                {"target_agent_id", target_agent_id},
                {"events_url", "/api/v1/runs/" + run_id + "/events"}, {"duplicate", false}};
    } catch (...) {
        s.rollback();
        throw;
    }
}

void CoreService::enqueueRun(PgSession& s, const std::string& conversation_id, const std::string& run_id,
                              const std::string& agent_id, const std::string& user_id, const std::string& request_id)
{
    s.query("INSERT INTO jobs(id,run_id,status) VALUES($1,$2,'queued')", {uuid4(), run_id});
    appendRunAvailable(s, conversation_id, run_id, agent_id, user_id, "queued", request_id);
    s.query("UPDATE conversations SET updated_at=now() WHERE id=$1", {conversation_id});
}

Json CoreService::postRoomChat(const std::string& user_id, const std::string& conversation_id, const Json& body,
                               const std::string& request_id)
{
    require_uuid(conversation_id, "conversation_id");
    require_allowed_fields(body, {"content", "client_request_id", "mentioned_agent_ids"});
    const auto content = json_string(body, "content");
    const auto key = json_string(body, "client_request_id");
    require_text(content, "content", 32000);
    if (content.find('\0') != std::string::npos || key.find('\0') != std::string::npos ||
        utf8_codepoint_length(key) < 8 || utf8_codepoint_length(key) > 100)
        throw ServiceError(400, "VALIDATION_FAILED", "invalid chat content or client_request_id");
    auto mentions = body.value("mentioned_agent_ids", Json::array());
    if (!mentions.is_array() || mentions.size() > 8)
        throw ServiceError(400, "VALIDATION_FAILED", "mentioned_agent_ids must be an array of at most 8 Agent IDs");
    std::unordered_set<std::string> unique;
    for (auto& id : mentions) {
        if (!id.is_string()) throw ServiceError(400, "VALIDATION_FAILED", "mentioned Agent ID must be a UUID");
        const auto agent = lower(id.get<std::string>());
        require_uuid(agent, "mentioned_agent_ids");
        if (!unique.insert(agent).second)
            throw ServiceError(400, "VALIDATION_FAILED", "mentioned Agent IDs must be unique");
        id = agent;
    }
    auto s = db_.session();
    s.begin();
    try {
        const auto room = s.query("SELECT project_id::text,status FROM conversations WHERE id=$1", {conversation_id});
        if (!room.rows()) throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
        const auto project = room.get(0, 0);
        requireRoomRole(s, project, conversation_id, user_id, true, "message.send", request_id);
        require_active_project(s, project);
        if (room.get(0, 1) != "active") throw ServiceError(409, "CONFLICT", "conversation is archived");
        const auto find_message = [&]() {
            return s.query(std::string("SELECT ") + kMessageColumns + ",m.chat_mentions::text FROM messages m "
                           "WHERE m.conversation_id=$1 AND m.sender_id=$2 AND m.client_request_id=$3 AND m.sender_type='user'",
                           {conversation_id, user_id, key});
        };
        auto message = find_message();
        const bool duplicate = message.rows() == 1;
        if (duplicate) {
            if (message.is_null(0, 10) || message.get(0, 6) != content || Json::parse(message.get(0, 10)) != mentions)
                throw ServiceError(409, "CONFLICT", "client_request_id is already used by another message");
        } else {
            if (!mentions.empty()) {
                const auto pending = s.query("SELECT count(*)::text FROM conversation_chat_targets "
                                             "WHERE conversation_id=$1 AND run_id IS NULL AND NOT skipped", {conversation_id});
                if (std::stoul(pending.get(0, 0)) + mentions.size() > 32)
                    throw ServiceError(409, "CONFLICT", "too many pending Agent mentions in this room");
                for (const auto& agent : mentions)
                    requireProjectAgent(s, project, agent.get<std::string>(), user_id, "message.send", request_id, conversation_id);
            }
            const auto id = uuid4();
            s.query("INSERT INTO messages(id,conversation_id,sender_type,sender_id,role,content,client_request_id,chat_mentions) "
                    "VALUES($1,$2,'user',$3,'user',$4,$5,$6::jsonb)", {id, conversation_id, user_id, content, key, mentions.dump()});
            int position = 0;
            for (const auto& agent : mentions)
                s.query("INSERT INTO conversation_chat_targets(conversation_id,message_id,position,agent_id,request_id) "
                        "VALUES($1,$2,$3,$4,$5)", {conversation_id, id, std::to_string(++position), agent.get<std::string>(), request_id});
            s.query("UPDATE conversations SET updated_at=now() WHERE id=$1", {conversation_id});
            appendConversationEvent(s, conversation_id, "chat.message.created", Json::object(), request_id);
            audit(s, "user", user_id, "chat.message.create", "conversation", conversation_id, "success", request_id,
                  {{"message_id", id}, {"mention_count", mentions.size()}});
            if (!mentions.empty()) promoteRoomChat(s, project, conversation_id);
            message = find_message();
        }
        auto rows = s.query("SELECT t.agent_id::text,t.run_id::text,COALESCE(r.status,CASE WHEN t.skipped THEN 'skipped' ELSE 'pending' END) "
                            "FROM conversation_chat_targets t LEFT JOIN runs r ON r.id=t.run_id "
                            "WHERE t.message_id=$1 ORDER BY t.position", {message.get(0, 0)});
        Json targets = Json::array();
        for (int row = 0; row < rows.rows(); ++row)
            targets.push_back({{"agent_id", rows.get(row, 0)}, {"run_id", rows.is_null(row, 1) ? Json(nullptr) : Json(rows.get(row, 1))},
                               {"status", rows.get(row, 2)}});
        auto result = Json{{"message", message_json(message, 0)}, {"targets", targets}, {"duplicate", duplicate}};
        s.commit();
        return result;
    } catch (...) {
        s.rollback();
        throw;
    }
}

void CoreService::promoteRoomChat(PgSession& s, const std::string& project, const std::string& room)
{
    // Callers hold the project row lock. Only the first eligible pending mention can become an active Run.
    const auto target = s.query(
        "SELECT t.message_id::text,m.sender_id::text,t.agent_id::text,t.request_id "
        "FROM conversation_chat_targets t JOIN messages m ON m.id=t.message_id "
        "WHERE t.conversation_id=$1 AND t.run_id IS NULL AND NOT t.skipped AND NOT EXISTS ("
        "SELECT 1 FROM runs WHERE conversation_id=$1 AND status IN ('queued','running')) "
        "ORDER BY m.seq,t.position LIMIT 1", {room});
    if (!target.rows()) return;
    const auto message = target.get(0, 0), user = target.get(0, 1), agent = target.get(0, 2), request = target.get(0, 3);
    std::string provider;
    try {
        requireRoomRole(s, project, room, user, false, "message.send", request);
        provider = requireProjectAgent(s, project, agent, user, "message.send", request, room);
    } catch (const ServiceError& error) {
        if (error.code != "FORBIDDEN") throw;
        s.query("UPDATE conversation_chat_targets SET skipped=true WHERE message_id=$1 AND agent_id=$2", {message, agent});
        audit(s, "user", user, "chat.mention.skip", "conversation", room, "denied", request,
              {{"message_id", message}, {"agent_id", agent}});
        return;
    }
    const auto id = uuid4();
    s.query("INSERT INTO runs(id,conversation_id,agent_id,trigger_message_id,model_provider_id,status,initiated_by_user_id) "
            "VALUES($1,$2,$3,$4,$5,'queued',$6)", {id, room, agent, message, provider, user});
    s.query("UPDATE conversation_chat_targets SET run_id=$1 WHERE message_id=$2 AND agent_id=$3", {id, message, agent});
    s.query("UPDATE messages SET run_id=$1 WHERE id=$2", {id, message});
    enqueueRun(s, room, id, agent, user, request);
    audit(s, "user", user, "run.start", "run", id, "success", request,
          {{"conversation_id", room}, {"agent_id", agent}, {"initiated_by_user_id", user}});
}

void CoreService::promoteNextRoomChat()
{
    auto s = db_.session();
    s.begin();
    try {
        const auto room = s.query(
            "SELECT p.id::text,c.id::text FROM conversation_chat_targets t JOIN messages m ON m.id=t.message_id "
            "JOIN conversations c ON c.id=t.conversation_id JOIN projects p ON p.id=c.project_id "
            "WHERE t.run_id IS NULL AND NOT t.skipped AND c.status='active' AND p.status='active' AND NOT EXISTS ("
            "SELECT 1 FROM runs WHERE conversation_id=c.id AND status IN ('queued','running')) "
            "ORDER BY m.seq,t.position LIMIT 1 FOR UPDATE OF p SKIP LOCKED");
        if (room.rows()) promoteRoomChat(s, room.get(0, 0), room.get(0, 1));
        s.commit();
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::startRoomRun(const std::string& user_id, const std::string& conversation_id,
                               const Json& body, const std::string& request_id)
{
    require_uuid(conversation_id, "conversation_id");
    require_allowed_fields(body, {"target_agent_id", "client_request_id", "prompt"});
    const auto agent = json_string(body, "target_agent_id");
    const auto key = json_string(body, "client_request_id");
    const auto prompt = json_string(body, "prompt");
    require_uuid(agent, "target_agent_id");
    require_text(prompt, "prompt", 32000);
    require_text(key, "client_request_id", 100);
    if (utf8_codepoint_length(key) < 8 || key.find('\0') != std::string::npos || prompt.find('\0') != std::string::npos)
        throw ServiceError(400, "VALIDATION_FAILED", "invalid Run prompt or client_request_id");
    auto s = db_.session();
    s.begin();
    try {
        const auto room = s.query("SELECT project_id::text FROM conversations WHERE id=$1", {conversation_id});
        if (room.rows() != 1) throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
        const auto project = room.get(0, 0);
        requireRoomRole(s, project, conversation_id, user_id, true, "run.start", request_id);
        require_active_project(s, project);
        const auto status = s.query("SELECT status FROM conversations WHERE id=$1 FOR UPDATE", {conversation_id});
        if (status.rows() != 1 || status.get(0, 0) != "active")
            throw ServiceError(409, "CONFLICT", "conversation is archived");
        auto response = [](const std::string& id, const std::string& state, const std::string& target, bool duplicate) {
            return Json{{"run_id", id}, {"status", state}, {"target_agent_id", target}, {"duplicate", duplicate},
                        {"events_url", "/api/v1/runs/" + id + "/events"}};
        };
        const auto existing = s.query(
            "SELECT id::text,status,agent_id::text FROM runs "
            "WHERE conversation_id=$1 AND initiated_by_user_id=$2 AND standalone_request_id=$3",
            {conversation_id, user_id, key});
        if (existing.rows()) {
            s.commit();
            return response(existing.get(0, 0), existing.get(0, 1), existing.get(0, 2), true);
        }
        const auto provider = requireProjectAgent(s, project, agent, user_id, "run.start", request_id, conversation_id);
        const auto active = s.query(
            "SELECT 1 FROM runs WHERE conversation_id=$1 AND status IN ('queued','running') LIMIT 1", {conversation_id});
        if (active.rows()) throw ServiceError(409, "CONFLICT", "conversation already has an active run");
        const auto id = uuid4();
        s.query("INSERT INTO runs(id,conversation_id,agent_id,model_provider_id,initiated_by_user_id,"
                "standalone_request_id,standalone_prompt,context_end_seq) "
                "VALUES($1,$2,$3,$4,$5,$6,$7,(SELECT COALESCE(MAX(seq),0) FROM messages WHERE conversation_id=$2))",
                {id, conversation_id, agent, provider, user_id, key, prompt});
        enqueueRun(s, conversation_id, id, agent, user_id, request_id);
        audit(s, "user", user_id, "run.start", "run", id, "success", request_id,
              {{"conversation_id", conversation_id}, {"agent_id", agent}, {"initiated_by_user_id", user_id}});
        s.commit();
        return response(id, "queued", agent, false);
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::retryRun(const std::string& user_id, const std::string& run_id,
                            const std::string& idempotency_key, const std::string& request_id)
{
    require_uuid(run_id, "run_id");
    if (!idempotency_key.empty() && (utf8_codepoint_length(idempotency_key) < 8 || utf8_codepoint_length(idempotency_key) > 100))
        throw ServiceError(400, "VALIDATION_FAILED", "Idempotency-Key must be 8-100 characters");

    auto s = db_.session();
    s.begin();
    try {
        auto initial = s.query(
            "SELECT c.project_id::text,c.id::text,r.initiated_by_user_id::text FROM runs r "
            "JOIN conversations c ON c.id=r.conversation_id WHERE r.id=$1",
            {run_id});
        if (initial.rows() != 1)
            throw ServiceError(403, "FORBIDDEN", "run is not accessible");
        const std::string project_id = initial.get(0, 0);
        const std::string conversation_id = initial.get(0, 1);
        const std::string role = requireRoomRole(s, project_id, conversation_id, user_id, true,
                                                     "run.retry", request_id);
        auto project = s.query("SELECT status FROM projects WHERE id=$1", {project_id});
        if (project.rows() != 1 || project.get(0, 0) != "active")
            throw ServiceError(409, "CONFLICT", "project is archived");
        auto conversation = s.query(
            "SELECT status FROM conversations WHERE id=$1 AND project_id=$2 FOR UPDATE",
            {conversation_id, project_id});
        if (conversation.rows() != 1)
            throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
        if (conversation.get(0, 0) != "active")
            throw ServiceError(409, "CONFLICT", "conversation is archived");

        auto old = s.query(
            "SELECT r.agent_id::text,r.model_provider_id::text,r.trigger_message_id::text,r.status,"
            "r.initiated_by_user_id::text FROM runs r "
            "WHERE r.id=$1 AND r.conversation_id=$2 FOR UPDATE OF r",
            {run_id, conversation_id});
        if (old.rows() != 1)
            throw ServiceError(403, "FORBIDDEN", "run is not accessible");
        if (role == "editor" && old.get(0, 4) != user_id) {
            auditDenied(user_id, "run.retry", project_id, request_id, role);
            throw ServiceError(403, "FORBIDDEN", "editors may only retry their own runs");
        }

        auto add_message = [&](PgSession& session, Json response, const std::string& message_id) {
            if (message_id.empty()) return response;
            auto message = session.query(std::string("SELECT ") + kMessageColumns +
                                         " FROM messages m WHERE m.id=$1", {message_id});
            if (message.rows() != 1)
                throw ServiceError(500, "INTERNAL", "retry source message is unavailable", true);
            response["message"] = message_json(message, 0);
            response["message"]["run_id"] = response["run_id"];
            return response;
        };
        auto duplicate_response = [&](PgSession& session) {
            auto existing = session.query(
                "SELECT r.id::text,r.status,r.trigger_message_id::text,r.agent_id::text FROM retry_idempotency i "
                "JOIN runs r ON r.id=i.run_id "
                "WHERE i.user_id=$1 AND i.operation='retry_run' AND i.key=$2 AND i.source_run_id=$3",
                {user_id, idempotency_key, run_id});
            if (existing.rows() != 1)
                throw ServiceError(409, "CONFLICT", "idempotency key is already in use");
            return add_message(session, Json{{"run_id", existing.get(0, 0)}, {"status", existing.get(0, 1)},
                        {"target_agent_id", existing.get(0, 3)},
                        {"events_url", "/api/v1/runs/" + existing.get(0, 0) + "/events"},
                        {"duplicate", true}}, existing.get(0, 2));
        };

        if (!idempotency_key.empty()) {
            auto existing = s.query(
                "SELECT 1 FROM retry_idempotency WHERE user_id=$1 AND operation='retry_run' AND key=$2",
                {user_id, idempotency_key});
            if (existing.rows() == 1) {
                auto response = duplicate_response(s);
                s.commit();
                return response;
            }
        }
        if (old.get(0, 3) != "failed" && old.get(0, 3) != "cancelled")
            throw ServiceError(409, "CONFLICT", "only failed or cancelled runs can be retried");

        const std::string provider_id = requireProjectAgent(
            s, project_id, old.get(0, 0), user_id, "run.retry", request_id, conversation_id);
        auto active = s.query(
            "SELECT 1 FROM runs WHERE conversation_id=$1 AND status IN ('queued','running') LIMIT 1",
            {conversation_id});
        if (active.rows() == 1)
            throw ServiceError(409, "CONFLICT", "conversation already has an active run");

        const std::string new_run_id = uuid4();
        s.query("INSERT INTO runs(id,conversation_id,agent_id,trigger_message_id,model_provider_id,initiated_by_user_id,"
                "standalone_prompt,context_end_seq) "
                "SELECT $1,conversation_id,agent_id,trigger_message_id,$2,$3,standalone_prompt,context_end_seq FROM runs WHERE id=$4",
                {new_run_id, provider_id, user_id, run_id});
        if (!old.is_null(0, 2))
            s.query("UPDATE messages SET run_id=$1 WHERE id=$2", {new_run_id, old.get(0, 2)});
        enqueueRun(s, conversation_id, new_run_id, old.get(0, 0), user_id, request_id);
        if (!idempotency_key.empty()) {
            auto claimed = s.query(
                "INSERT INTO retry_idempotency(user_id,operation,key,run_id,source_run_id) "
                "VALUES($1,'retry_run',$2,$3,$4) ON CONFLICT (user_id,operation,key) DO NOTHING "
                "RETURNING run_id::text",
                {user_id, idempotency_key, new_run_id, run_id});
            if (claimed.rows() == 0) {
                s.rollback();
                return duplicate_response(s);
            }
        }
        audit(s, "user", user_id, "run.retry", "run", new_run_id, "success", request_id,
              {{"source_run_id", run_id}, {"conversation_id", conversation_id},
               {"agent_id", old.get(0, 0)}, {"role", role}, {"initiated_by_user_id", user_id}});
        auto result = add_message(s, {{"run_id", new_run_id}, {"status", "queued"},
                                     {"target_agent_id", old.get(0, 0)},
                                     {"events_url", "/api/v1/runs/" + new_run_id + "/events"}, {"duplicate", false}},
                                  old.get(0, 2));
        s.commit();
        return result;
    } catch (...) {
        s.rollback();
        throw;
    }
}

Json CoreService::cancelRun(const std::string& user_id, const std::string& run_id, const std::string& request_id)
{
    require_uuid(run_id, "run_id");
    auto s = db_.session();
    s.begin();
    try {
        auto access = s.query(
            "SELECT c.project_id::text,c.id::text FROM runs r JOIN conversations c ON c.id=r.conversation_id "
            "WHERE r.id=$1",
            {run_id});
        if (access.rows() != 1)
            throw ServiceError(403, "FORBIDDEN", "run is not accessible");
        const std::string project_id = access.get(0, 0);
        const std::string role = requireRoomRole(s, project_id, access.get(0, 1), user_id, true,
                                                     "run.cancel", request_id);
        auto r = s.query(
            std::string("SELECT ") + kRunColumns +
                ",j.status,r.initiated_by_user_id::text FROM runs r "
                "JOIN conversations c ON c.id=r.conversation_id "
                "JOIN jobs j ON j.run_id=r.id "
                "WHERE r.id=$1 AND c.project_id=$2 FOR UPDATE OF r,j",
            {run_id, project_id});
        if (r.rows() != 1)
            throw ServiceError(403, "FORBIDDEN", "run is not accessible");
        if (role == "editor" && r.get(0, 12) != user_id) {
            auditDenied(user_id, "run.cancel", project_id, request_id, role);
            throw ServiceError(403, "FORBIDDEN", "editors may only cancel their own runs");
        }
        const std::string status = r.get(0, 2);
        if (status == "succeeded" || status == "failed" || status == "cancelled")
            throw ServiceError(409, "RUN_NOT_CANCELLABLE", "run is already terminal");
        if (r.get(0, 11) == "queued") {
            const std::string next_seq = std::to_string(std::stoll(s.query(
                "SELECT COALESCE(MAX(seq),0)+1 FROM run_events WHERE run_id=$1", {run_id}).get(0, 0)));
            s.query("UPDATE jobs SET status='cancelled',lease_token=NULL,lease_until=NULL,updated_at=now() "
                    "WHERE run_id=$1", {run_id});
            s.query("UPDATE runs SET status='cancelled',error_code='RUN_CANCELLED',cancel_requested=true,"
                    "finished_at=now() WHERE id=$1", {run_id});
            s.query("INSERT INTO run_events(run_id,seq,event_type,payload_jsonb,request_id) "
                    "VALUES($1,$2,'run.cancelled',$3::jsonb,$4) ON CONFLICT (run_id,event_type) "
                    "WHERE event_type IN ('run.started','message.completed','run.failed','run.cancelled') "
                    "DO NOTHING",
                    {run_id, next_seq, Json{{"reason", "user_requested"}}.dump(), request_id});
        } else {
            s.query("UPDATE runs SET cancel_requested=true WHERE id=$1", {run_id});
        }
        audit(s, "user", user_id, "run.cancel", "run", run_id, "success", request_id,
              {{"project_id", project_id}, {"role", role}});
        s.commit();
    } catch (...) {
        s.rollback();
        throw;
    }
    return getRun(user_id, run_id, request_id);
}

Json CoreService::getRun(const std::string& user_id, const std::string& run_id,
                         const std::string& request_id)
{
    require_uuid(run_id, "run_id");
    auto s = db_.session();
    auto access = s.query(
        "SELECT c.project_id::text,c.id::text FROM runs r JOIN conversations c ON c.id=r.conversation_id "
        "WHERE r.id=$1",
        {run_id});
    if (access.rows() != 1)
        throw ServiceError(403, "FORBIDDEN", "run is not accessible");
    requireRoomRole(s, access.get(0, 0), access.get(0, 1), user_id, false,
                       "run.read", request_id);
    auto r = s.query(std::string("SELECT ") + kRunColumns + " FROM runs r WHERE r.id=$1", {run_id});
    if (r.rows() != 1)
        throw ServiceError(403, "FORBIDDEN", "run is not accessible");
    return run_json(r, 0);
}

Json CoreService::listRunEvents(const std::string& user_id, const std::string& run_id, long long after_seq,
                                const std::string& request_id)
{
    require_uuid(run_id, "run_id");
    auto s = db_.session();
    auto access = s.query(
        "SELECT c.project_id::text,c.id::text FROM runs r JOIN conversations c ON c.id=r.conversation_id "
        "WHERE r.id=$1",
        {run_id});
    if (access.rows() != 1)
        throw ServiceError(403, "FORBIDDEN", "run is not accessible");
    requireRoomRole(s, access.get(0, 0), access.get(0, 1), user_id, false,
                       "run.events", request_id);
    auto r = s.query(
        "SELECT seq::text,event_type,payload_jsonb::text,request_id,"
        "to_char(created_at AT TIME ZONE 'UTC','YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"') "
        "FROM run_events WHERE run_id=$1 AND seq>$2 ORDER BY run_events.seq LIMIT 200",
        {run_id, std::to_string(after_seq)});
    Json items = Json::array();
    for (int row = 0; row < r.rows(); ++row) {
        Json payload = Json::parse(r.get(row, 2));
        items.push_back({{"schema_version", "1.0"}, {"request_id", r.get(row, 3)}, {"run_id", run_id},
                         {"seq", std::stoll(r.get(row, 0))}, {"type", r.get(row, 1)},
                         {"occurred_at", r.get(row, 4)}, {"payload", payload}});
    }
    return {{"items", items}};
}

Json CoreService::listConversationEvents(const std::string& user_id, const std::string& conversation_id,
                                         long long after_seq, const std::string& request_id)
{
    require_uuid(conversation_id, "conversation_id");
    auto s = db_.session();
    auto conversation = s.query("SELECT project_id::text FROM conversations WHERE id=$1", {conversation_id});
    if (conversation.rows() != 1)
        throw ServiceError(403, "FORBIDDEN", "conversation is not accessible");
    requireRoomRole(s, conversation.get(0, 0), conversation_id, user_id, false,
                       "conversation.events", request_id);
    const std::string tail = s.query(
        "SELECT COALESCE(MAX(seq),0) FROM conversation_events WHERE conversation_id=$1",
        {conversation_id}).get(0, 0);
    auto r = s.query(
        "SELECT seq::text,event_type,payload_jsonb::text,request_id,"
        "to_char(created_at AT TIME ZONE 'UTC','YYYY-MM-DD\"T\"HH24:MI:SS.MS\"Z\"') "
        "FROM conversation_events WHERE conversation_id=$1 AND seq>$2 "
        "ORDER BY conversation_events.seq LIMIT 200",
        {conversation_id, std::to_string(after_seq)});
    Json items = Json::array();
    for (int row = 0; row < r.rows(); ++row) {
        items.push_back({{"schema_version", "1.0"}, {"request_id", r.get(row, 3)},
                         {"conversation_id", conversation_id}, {"seq", std::stoll(r.get(row, 0))},
                         {"type", r.get(row, 1)},
                         {"occurred_at", r.get(row, 4)}, {"payload", Json::parse(r.get(row, 2))}});
    }
    return {{"items", items}, {"cursor", std::stoll(tail)}};
}

Json CoreService::health()
{
    const bool ok = db_.healthy();
    return {{"status", ok ? "ok" : "degraded"}, {"database", ok ? "ok" : "unavailable"}, {"version", "1.0.0"}};
}
Json CoreService::claimNextJob(const std::string& worker_id, const std::string& request_id)
{
    if (trim(worker_id).empty()) throw ServiceError(400, "VALIDATION_FAILED", "worker_id is required");
    promoteNextRoomChat();
    for (int loop = 0; loop < 5; ++loop) {
        auto s = db_.session();
        s.begin();
        try {
            auto r = s.query(
                "SELECT j.id::text,j.run_id::text,j.attempt_count,j.max_attempts,j.status,"
                "COALESCE(j.lease_until<now(),false) AS expired,r.cancel_requested FROM jobs j "
                "JOIN runs r ON r.id=j.run_id WHERE j.status='queued' OR "
                "(j.status='running' AND j.lease_until<now()) ORDER BY j.created_at "
                "FOR UPDATE OF j SKIP LOCKED LIMIT 1");
            if (r.rows() == 0) {
                s.commit();
                return {{"has_job", false}, {"poll_after_ms", 750}};
            }
            const std::string job_id = r.get(0, 0);
            const std::string run_id = r.get(0, 1);
            const int attempt = std::stoi(r.get(0, 2));
            const int max_attempts = std::stoi(r.get(0, 3));
            const std::string status = r.get(0, 4);
            if (r.get(0, 6) == "t") {
                auto next = s.query("SELECT COALESCE(MAX(seq),0)+1 FROM run_events WHERE run_id=$1", {run_id});
                s.query("UPDATE jobs SET status='cancelled',lease_token=NULL,lease_until=NULL,updated_at=now() WHERE id=$1", {job_id});
                s.query("UPDATE runs SET status='cancelled',error_code='RUN_CANCELLED',cancel_requested=true,finished_at=now() WHERE id=$1", {run_id});
                s.query("INSERT INTO run_events(run_id,seq,event_type,payload_jsonb,request_id) VALUES($1,$2,'run.cancelled',$3::jsonb,$4) "
                        "ON CONFLICT (run_id,event_type) WHERE event_type IN ('run.started','message.completed','run.failed','run.cancelled') DO NOTHING",
                        {run_id, next.get(0, 0), Json{{"reason", "user_requested"}}.dump(), request_id});
                audit(s, "worker", worker_id, "job.cancel", "job", job_id, "success", request_id, {{"run_id", run_id}});
                s.commit();
                continue;
            }
            if (status == "running") {
                if (attempt >= max_attempts) {
                    auto next = s.query("SELECT COALESCE(MAX(seq),0)+1 FROM run_events WHERE run_id=$1", {run_id});
                    s.query("UPDATE jobs SET status='failed',last_error_code='MODEL_TIMEOUT',lease_token=NULL,lease_until=NULL,updated_at=now() WHERE id=$1", {job_id});
                    s.query("UPDATE runs SET status='failed',error_code='MODEL_TIMEOUT',finished_at=now() WHERE id=$1", {run_id});
                    s.query("INSERT INTO run_events(run_id,seq,event_type,payload_jsonb,request_id) VALUES($1,$2,'run.failed',$3::jsonb,$4) "
                            "ON CONFLICT (run_id,event_type) WHERE event_type IN ('run.started','message.completed','run.failed','run.cancelled') DO NOTHING",
                            {run_id, next.get(0, 0), Json{{"error_code", "MODEL_TIMEOUT"}, {"message", "worker lease expired"}, {"retryable", false}}.dump(), request_id});
                } else {
                    s.query("UPDATE jobs SET status='queued',lease_token=NULL,lease_until=NULL,updated_at=now() WHERE id=$1", {job_id});
                    s.query("UPDATE runs SET status='queued' WHERE id=$1", {run_id});
                }
                s.commit();
                continue;
            }
            const std::string lease = random_bytes_hex(32);
            auto leased = s.query(
                "UPDATE jobs SET status='running',lease_token=$2,lease_until=now()+'30 seconds'::interval,"
                "attempt_count=attempt_count+1,updated_at=now() WHERE id=$1 "
                "RETURNING attempt_count,(extract(epoch FROM lease_until)*1000)::bigint::text", {job_id, lease});
            s.query("UPDATE runs SET status='running',started_at=COALESCE(started_at,now()) WHERE id=$1", {run_id});
            auto next = s.query("SELECT COALESCE(MAX(seq),0)+1 FROM run_events WHERE run_id=$1", {run_id});
            s.query("INSERT INTO run_events(run_id,seq,event_type,payload_jsonb,request_id) VALUES($1,$2,'run.started',$3::jsonb,$4) "
                    "ON CONFLICT (run_id,event_type) WHERE event_type IN ('run.started','message.completed','run.failed','run.cancelled') DO NOTHING",
                    {run_id, next.get(0, 0), Json{{"job_id", job_id}, {"attempt", std::stoi(leased.get(0, 0))}}.dump(), request_id});
            audit(s, "worker", worker_id, "job.claim", "job", job_id, "success", request_id, {{"run_id", run_id}});
            s.commit();
            return {{"has_job", true}, {"job", {{"job_id", job_id}, {"run_id", run_id}, {"worker_id", worker_id},
                    {"lease_token", lease}, {"lease_expires_at_unix_ms", std::stoll(leased.get(0, 1))},
                    {"attempt", std::stoi(leased.get(0, 0))}, {"max_attempts", max_attempts}, {"status", "running"}}},
                    {"poll_after_ms", 0}};
        } catch (...) {
            s.rollback();
            throw;
        }
    }
    return {{"has_job", false}, {"poll_after_ms", 1000}};
}

Json CoreService::getExecutionContext(const std::string& job_id, const std::string& run_id,
                                      const std::string& lease_token, const std::string&)
{
    require_uuid(job_id, "job_id");
    require_uuid(run_id, "run_id");
    auto s = db_.session();
    auto r = s.query(
        "SELECT r.agent_id::text,r.conversation_id::text,a.system_prompt,p.provider_type,p.model_name,"
        "COALESCE(p.base_url,''),COALESCE(p.secret_ref,''),r.trigger_message_id::text,"
        "(extract(epoch FROM j.lease_until)*1000)::bigint::text,j.attempt_count,j.max_attempts,"
        "c.project_id::text,a.owner_id::text,r.initiated_by_user_id::text,r.cancel_requested,"
        "COALESCE(r.standalone_prompt,''),COALESCE(r.context_end_seq,0)::text "
        "FROM jobs j JOIN runs r ON r.id=j.run_id JOIN conversations c ON c.id=r.conversation_id "
        "JOIN agents a ON a.id=r.agent_id "
        "JOIN model_providers p ON p.id=r.model_provider_id WHERE j.id=$1 AND r.id=$2 "
        "AND j.lease_token=$3 AND j.status='running' AND j.lease_until>now() "
        "AND (r.cancel_requested OR (" + room_role_for("r.initiated_by_user_id") + " <> 'viewer' AND "
        + room_visible_to("a.owner_id") + " AND " + room_member_visible_to("a.owner_id") + "))",
        {job_id, run_id, lease_token});
    if (r.rows() != 1) throw ServiceError(409, "JOB_LEASE_INVALID", "job lease is invalid or expired", true);
    if (r.get(0, 14) == "t") throw ServiceError(409, "RUN_CANCELLED", "run cancellation requested");
    auto history = s.query(
        "SELECT m.id::text,m.role,m.sender_type,m.content,m.seq::text FROM messages m "
        "LEFT JOIN messages trigger ON trigger.id=NULLIF($2,'')::uuid "
        "WHERE m.conversation_id=$1 AND m.seq<=COALESCE(trigger.seq,$4::bigint) "
        "AND m.status='completed' AND m.review_proposal_id IS NULL "
        "AND (m.run_id IS NULL OR m.run_id<>$3 OR m.id=trigger.id) ORDER BY m.seq",
        {r.get(0, 1), r.get(0, 7), run_id, r.get(0, 16)});
    auto next = s.query("SELECT COALESCE(MAX(seq),0)+1 FROM run_events WHERE run_id=$1", {run_id});
    Json messages = Json::array();
    for (int row = 0; row < history.rows(); ++row) {
        messages.push_back({{"message_id", history.get(row, 0)}, {"role", history.get(row, 1)},
                            {"sender_type", history.get(row, 2)}, {"content", history.get(row, 3)},
                            {"seq", std::stoll(history.get(row, 4))}});
    }
    return {{"run_id", run_id}, {"job_id", job_id}, {"agent_id", r.get(0, 0)},
            {"conversation_id", r.get(0, 1)}, {"system_prompt", r.get(0, 2)},
            {"provider_type", r.get(0, 3)}, {"model_name", r.get(0, 4)},
            {"base_url", r.get(0, 5)}, {"secret_ref", r.get(0, 6)}, {"messages", messages},
            {"next_event_seq", std::stoll(next.get(0, 0))}, {"lease_expires_at_unix_ms", std::stoll(r.get(0, 8))},
            {"project_id", r.get(0, 11)}, {"agent_owner_id", r.get(0, 12)},
            {"initiated_by_user_id", r.get(0, 13)}, {"room_tools", roomToolNames(s, r.get(0, 1), r.get(0, 0), r.get(0, 13))},
            {"standalone_prompt", r.get(0, 15)}};
}
Json CoreService::heartbeat(const std::string& job_id, const std::string& run_id,
                            const std::string& lease_token, int lease_seconds, const std::string&)
{
    require_uuid(job_id, "job_id");
    require_uuid(run_id, "run_id");
    const int seconds = std::clamp(lease_seconds <= 0 ? 20 : lease_seconds, 10, 60);
    auto s = db_.session();
    auto r = s.query(
        "SELECT r.cancel_requested,r.status,j.status FROM jobs j JOIN runs r ON r.id=j.run_id "
        "WHERE j.id=$1 AND r.id=$2 AND j.lease_token=$3 AND j.status='running' AND j.lease_until>now()",
        {job_id, run_id, lease_token});
    if (r.rows() != 1) return {{"lease_valid", false}, {"cancel_requested", false}, {"job_status", "failed"},
                               {"lease_expires_at_unix_ms", 0}};
    auto updated = s.query("UPDATE jobs SET lease_until=now()+($2||' seconds')::interval,updated_at=now() "
                           "WHERE id=$1 RETURNING (extract(epoch FROM lease_until)*1000)::bigint::text",
                           {job_id, std::to_string(seconds)});
    return {{"lease_valid", true}, {"cancel_requested", r.get(0, 0) == "t"}, {"job_status", r.get(0, 2)},
            {"lease_expires_at_unix_ms", std::stoll(updated.get(0, 0))}};
}

Json CoreService::appendEvent(const std::string& job_id, const std::string& run_id,
                              const std::string& lease_token, long long event_seq,
                              const std::string& event_type, const std::string& payload_json,
                              const std::string& request_id)
{
    require_uuid(job_id, "job_id");
    require_uuid(run_id, "run_id");
    if (event_seq <= 0) throw ServiceError(400, "VALIDATION_FAILED", "event_seq must be positive");
    if (event_type != "message.delta") throw ServiceError(400, "VALIDATION_FAILED", "unsupported worker event type");
    if (payload_json.size() > 65536) throw ServiceError(400, "VALIDATION_FAILED", "event payload is too large");
    Json payload;
    try { payload = Json::parse(payload_json); } catch (...) { throw ServiceError(400, "VALIDATION_FAILED", "payload_json is invalid"); }
    if (!payload.is_object()) throw ServiceError(400, "VALIDATION_FAILED", "payload_json must be an object");
    auto s = db_.session();
    s.begin();
    try {
        auto lease = s.query(
            "SELECT r.cancel_requested FROM jobs j JOIN runs r ON r.id=j.run_id WHERE j.id=$1 AND r.id=$2 "
            "AND j.lease_token=$3 AND j.status='running' AND j.lease_until>now() FOR UPDATE OF j,r",
            {job_id, run_id, lease_token});
        if (lease.rows() != 1)
            throw ServiceError(409, "JOB_LEASE_INVALID", "job lease is invalid or expired", true);
        if (lease.get(0, 0) == "t")
            throw ServiceError(409, "RUN_CANCELLED", "run cancellation requested");
        auto inserted = s.query(
            "INSERT INTO run_events(run_id,seq,event_type,payload_jsonb,request_id) "
            "SELECT $1,$2,$3,$4::jsonb,$5 "
            "WHERE $2::bigint=(SELECT COALESCE(MAX(seq),0)+1 FROM run_events WHERE run_id=$1) "
            "ON CONFLICT (run_id,seq) DO NOTHING RETURNING seq::text",
            {run_id, std::to_string(event_seq), event_type, payload.dump(), request_id});
        bool duplicate = inserted.rows() == 0;
        if (duplicate) {
            auto old = s.query("SELECT event_type,payload_jsonb=$3::jsonb FROM run_events WHERE run_id=$1 AND seq=$2",
                               {run_id, std::to_string(event_seq), payload.dump()});
            if (old.rows() != 1)
                throw ServiceError(409, "CONFLICT", "event sequence must be contiguous");
            if (old.get(0, 0) != event_type || old.get(0, 1) != "t")
                throw ServiceError(409, "CONFLICT", "event sequence already used with different content");
        }
        s.query("UPDATE jobs SET lease_until=now()+'20 seconds'::interval,updated_at=now() WHERE id=$1", {job_id});
        auto next = s.query("SELECT COALESCE(MAX(seq),0)+1 FROM run_events WHERE run_id=$1", {run_id});
        s.commit();
        return {{"accepted", true}, {"duplicate", duplicate}, {"stored_seq", event_seq},
                {"next_seq", std::stoll(next.get(0, 0))}};
    } catch (...) {
        s.rollback();
        throw;
    }
}
const std::unordered_set<std::string> kAllowedErrors = {"MODEL_TIMEOUT", "MODEL_PROVIDER_ERROR", "RUN_CANCELLED", "INTERNAL"};

Json CoreService::updateJobStatus(const std::string& job_id, const std::string& run_id, const std::string& lease_token,
                                  const std::string& status, const std::string& error_code, const std::string&,
                                  const std::string& final_content, const std::string& usage_json,
                                  const std::string& request_id)
{
    require_uuid(job_id, "job_id");
    require_uuid(run_id, "run_id");
    if (status != "succeeded" && status != "failed" && status != "cancelled")
        throw ServiceError(400, "VALIDATION_FAILED", "unsupported terminal job status");
    if (status == "failed" && !kAllowedErrors.contains(error_code))
        throw ServiceError(400, "VALIDATION_FAILED", "unsupported worker error code");
    if (utf8_codepoint_length(final_content) > 200000)
        throw ServiceError(400, "VALIDATION_FAILED", "final content is too large");
    Json usage = Json::object();
    if (!usage_json.empty()) {
        try { usage = Json::parse(usage_json); } catch (...) { throw ServiceError(400, "VALIDATION_FAILED", "usage_json is invalid"); }
        if (!usage.is_object()) throw ServiceError(400, "VALIDATION_FAILED", "usage_json must be an object");
    }

    auto s = db_.session();
    s.begin();
    try {
        auto r = s.query(
            "SELECT j.status,j.attempt_count,j.max_attempts,r.status,r.cancel_requested,r.agent_id::text,j.lease_token,"
            "COALESCE(j.lease_until>now(),false) "
            "FROM jobs j JOIN runs r ON r.id=j.run_id WHERE j.id=$1 AND r.id=$2 "
            "FOR UPDATE OF j,r", {job_id, run_id});
        if (r.rows() != 1) throw ServiceError(409, "JOB_LEASE_INVALID", "job lease is invalid", true);
        if (r.get(0, 3) == "succeeded" || r.get(0, 3) == "failed" || r.get(0, 3) == "cancelled")
            return {{"accepted", true}, {"duplicate", true}, {"run_status", r.get(0, 3)}, {"final_event_seq", 0}};
        if (r.get(0, 0) != "running" || lease_token.empty() || r.get(0, 6) != lease_token || r.get(0, 7) != "t")
            throw ServiceError(409, "JOB_LEASE_INVALID", "job lease is invalid or expired", true);

        std::string effective = status;
        if (r.get(0, 4) == "t") effective = "cancelled";
        if (effective == "succeeded" && trim(final_content).empty())
            throw ServiceError(400, "VALIDATION_FAILED", "successful runs require final content");
        if (effective == "failed" && retryable_error(error_code) &&
            std::stoi(r.get(0, 1)) < std::stoi(r.get(0, 2))) {
            s.query("UPDATE jobs SET status='queued',lease_token=NULL,lease_until=NULL,last_error_code=$2,updated_at=now() WHERE id=$1",
                    {job_id, error_code});
            s.query("UPDATE runs SET status='queued',error_code=$2 WHERE id=$1", {run_id, error_code});
            audit(s, "worker", {}, "job.retry", "job", job_id, "failure", request_id,
                  {{"run_id", run_id}, {"error_code", error_code}, {"attempt", std::stoi(r.get(0, 1))}});
            s.commit();
            return {{"accepted", true}, {"duplicate", false}, {"run_status", "queued"}, {"final_event_seq", 0}};
        }

        auto next = s.query("SELECT COALESCE(MAX(seq),0)+1 FROM run_events WHERE run_id=$1", {run_id});
        const long long final_seq = std::stoll(next.get(0, 0));
        if (effective == "succeeded") {
            auto inserted = s.query(
                "INSERT INTO messages(id,conversation_id,sender_type,sender_id,role,content,run_id,status) "
                "SELECT $1,r.conversation_id,'agent',$2,'assistant',$3,$4,'completed' FROM runs r WHERE r.id=$4 "
                "ON CONFLICT (run_id) WHERE sender_type='agent' AND run_id IS NOT NULL DO NOTHING RETURNING id::text",
                {uuid4(), r.get(0, 5), final_content, run_id});
            std::string message_id;
            if (inserted.rows() == 1) message_id = inserted.get(0, 0);
            else message_id = s.query("SELECT id::text FROM messages WHERE run_id=$1 AND sender_type='agent'", {run_id}).get(0, 0);
            s.query("INSERT INTO run_events(run_id,seq,event_type,payload_jsonb,request_id) VALUES($1,$2,'message.completed',$3::jsonb,$4)",
                    {run_id, std::to_string(final_seq), Json{{"message_id", message_id}, {"content", final_content}, {"usage", usage}}.dump(), request_id});
            s.query("UPDATE jobs SET status='succeeded',lease_token=NULL,lease_until=NULL,updated_at=now() WHERE id=$1", {job_id});
            s.query("UPDATE runs SET status='succeeded',finished_at=now(),error_code=NULL WHERE id=$1", {run_id});
        } else if (effective == "failed") {
            s.query("INSERT INTO run_events(run_id,seq,event_type,payload_jsonb,request_id) VALUES($1,$2,'run.failed',$3::jsonb,$4)",
                    {run_id, std::to_string(final_seq), Json{{"error_code", error_code}, {"message", "model execution failed"}, {"retryable", false}}.dump(), request_id});
            s.query("UPDATE jobs SET status='failed',last_error_code=$2,lease_token=NULL,lease_until=NULL,updated_at=now() WHERE id=$1",
                    {job_id, error_code});
            s.query("UPDATE runs SET status='failed',error_code=$2,finished_at=now() WHERE id=$1", {run_id, error_code});
        } else {
            s.query("INSERT INTO run_events(run_id,seq,event_type,payload_jsonb,request_id) VALUES($1,$2,'run.cancelled',$3::jsonb,$4)",
                    {run_id, std::to_string(final_seq), Json{{"reason", "worker_cancelled"}}.dump(), request_id});
            s.query("UPDATE jobs SET status='cancelled',lease_token=NULL,lease_until=NULL,updated_at=now() WHERE id=$1", {job_id});
            s.query("UPDATE runs SET status='cancelled',error_code='RUN_CANCELLED',cancel_requested=true,finished_at=now() WHERE id=$1", {run_id});
        }
        audit(s, "worker", {}, "job." + effective, "job", job_id, effective == "succeeded" ? "success" : "failure",
              request_id, {{"run_id", run_id}, {"error_code", effective == "succeeded" ? "" : error_code}});
        s.commit();
        return {{"accepted", true}, {"duplicate", false}, {"run_status", effective}, {"final_event_seq", final_seq}};
    } catch (...) {
        s.rollback();
        throw;
    }
}
std::pair<bool, std::string> CoreService::checkPermission(const std::string& actor_user_id,
                                                          const std::string& project_id,
                                                          const std::string& resource_type,
                                                          const std::string& resource_id,
                                                          const std::string& action)
{
    require_uuid(actor_user_id, "actor_user_id");
    require_uuid(project_id, "project_id");
    require_uuid(resource_id, "resource_id");
    if (action.empty()) return {false, "action is required"};
    if (action == "candidate.match") return {false, "candidate access requires a scoped REST request"};
    auto s = db_.session();
    PgResult r;
    if (resource_type == "AGENT") {
        r = s.query(
            "SELECT pm.role,p.status FROM project_agents pa "
            "JOIN agents a ON a.id=pa.agent_id AND a.status='active' "
            "JOIN projects p ON p.id=pa.project_id "
            "JOIN project_members owner_pm ON owner_pm.project_id=pa.project_id AND owner_pm.user_id=a.owner_id "
            "JOIN project_members pm ON pm.project_id=pa.project_id AND pm.user_id=$3 "
            "WHERE pa.project_id=$1 AND pa.agent_id=$2 LIMIT 1",
            {project_id, resource_id, actor_user_id});
    } else if (resource_type == "CONVERSATION") {
        r = s.query(
            "SELECT pm.role,p.status,NULL::text," + room_role_for("$3") + " FROM conversations c "
            "JOIN projects p ON p.id=c.project_id "
            "JOIN project_members pm ON pm.project_id=c.project_id "
            "WHERE c.project_id=$1 AND c.id=$2 AND pm.user_id=$3 AND " + room_visible_to("$3"),
            {project_id, resource_id, actor_user_id});
    } else if (resource_type == "RUN") {
        r = s.query(
            "SELECT pm.role,p.status,r.initiated_by_user_id::text," + room_role_for("$3") + " "
            "FROM runs r JOIN conversations c ON c.id=r.conversation_id "
            "JOIN projects p ON p.id=c.project_id "
            "JOIN project_members pm ON pm.project_id=c.project_id "
            "WHERE c.project_id=$1 AND r.id=$2 AND pm.user_id=$3 AND " + room_visible_to("$3"),
            {project_id, resource_id, actor_user_id});
    } else {
        return {false, "unsupported resource type"};
    }
    if (r.rows() != 1) return {false, "not a project member or resource is outside this project"};
    const std::string role = r.get(0, 0);
    if (!project_role_allows(role, action)) return {false, "project role does not permit this action"};
    if (r.columns() == 4 && !room_role_allows(r.get(0, 3), action))
        return {false, "room role does not permit this action"};
    if ((action == "run.cancel" || action == "run.retry") && role != "owner" &&
        r.get(0, 2) != actor_user_id) {
        return {false, "editors may only act on their own runs"};
    }
    if (project_action_changes_state(action) && r.get(0, 1) != "active")
        return {false, "project is archived"};
    return {true, role};
}

} // namespace ws
