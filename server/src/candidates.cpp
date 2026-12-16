#include "core.hpp"

namespace ws {
namespace {
const Json tags = Json::array({"React","Vue","JavaScript","Python","C++","Go","Java","SQL","UI/UX","数据分析","机器学习","产品设计","运营","测试"});

void check(bool ok, const std::string& field)
{
    if (!ok) throw ServiceError(400, "VALIDATION_FAILED", "invalid " + field);
}

std::string field(const Json& body, const std::string& key, size_t limit, bool required = true)
{
    check(!body.contains(key) || body[key].is_string(), key);
    auto value = trim(json_string(body,key));
    check((!required || !value.empty()) && value.find('\0') == std::string::npos &&
          utf8_codepoint_length(value) <= limit, key);
    return value;
}

int number(const Json& body, const std::string& key, int min, int max = 2147483647)
{
    check(body.contains(key) && body[key].is_number_integer() && body[key]>=min && body[key]<=max,key);
    return body[key].get<int>();
}

std::string skill(const Json& body)
{
    auto value = field(body,"tag",48);
    check(std::find(tags.begin(),tags.end(),value)!=tags.end(),"tag");
    return value;
}

std::string mode(const Json& body)
{
    auto value = body.contains("mode") ? field(body,"mode",10) : "either";
    check(value=="remote" || value=="onsite" || value=="either","mode");
    return value;
}

Json items(PgResult rows)
{
    Json list = Json::array();
    for (int i=0; i<rows.rows(); ++i) list.push_back(Json::parse(rows.get(i,0)));
    return {{"items",list}};
}

void conflict(bool failed)
{
    if (failed) throw ServiceError(409,"CONFLICT","candidate state changed or request conflicts");
}

void closeContacts(PgSession& s, const std::string& profile, bool withdrawn)
{
    s.query("UPDATE candidate_contacts SET closed=true, "
            "read_until=CASE WHEN $2::boolean THEN statement_timestamp()+interval '720 hours' END "
            "WHERE profile_id=$1 AND read_until IS NULL AND NOT exited",{profile,withdrawn?"true":"false"});
    s.query("SELECT notify_candidate_inbox(ARRAY(SELECT id FROM candidate_threads WHERE profile_id=$1))",{profile});
}

void active(PgSession& s, const std::string& project)
{
    conflict(!s.query("SELECT 1 FROM projects WHERE id=$1 AND status='active' FOR UPDATE",{project}).rows());
}
} // namespace

void CoreService::revokeCandidateMatches(PgSession& s, const std::string& project, const std::string& owner)
{
    s.query("SELECT notify_candidate_inbox(ARRAY(SELECT id FROM candidate_threads WHERE project_id=$1 AND owner_id=$2))",
            {project,owner});
    s.query("UPDATE candidate_matches SET revoked=true WHERE project_id=$1 AND owner_id=$2",{project,owner});
}

Json CoreService::candidateAdmin(const Json& body)
{
    const auto action = field(body,"action",12);
    auto s = db_.session();
    s.begin();
    auto id = uuid4();
    if (action=="grant" || action=="revoke") {
        require_allowed_fields(body,{"action","project_id","pool"});
        id = json_string(body,"project_id");
        require_uuid(id,"project_id");
        active(s,id);
        auto pool = field(body,"pool",64);
        if (action=="grant") {
            s.query("INSERT INTO candidate_pool_grants(project_id,pool) VALUES($1,$2) ON CONFLICT DO NOTHING",{id,pool});
        } else {
            s.query("SELECT notify_candidate_inbox(ARRAY(SELECT id FROM candidate_threads WHERE project_id=$1 AND pool=$2))",{id,pool});
            s.query("DELETE FROM candidate_pool_grants WHERE project_id=$1 AND pool=$2",{id,pool});
            s.query("UPDATE candidate_matches SET revoked=true WHERE project_id=$1 AND pool=$2",{id,pool});
        }
    } else if (action=="disable") {
        require_allowed_fields(body,{"action","profile_id"});
        id = json_string(body,"profile_id");
        require_uuid(id,"profile_id");
        conflict(!s.query("UPDATE candidate_profiles SET status='disabled',revision=revision+1 WHERE id=$1 RETURNING id",{id}).rows());
        closeContacts(s,id,false);
    } else {
        check(action=="invite","action");
        require_allowed_fields(body,{"action","pool","user_id","kind","agent_id","label","tag","evidence","hours",
                                     "mode","terms","school","city","contact","verification","verification_source"});
        auto user = json_string(body,"user_id"), agent = field(body,"agent_id",36,false);
        require_uuid(user,"user_id");
        auto kind = field(body,"kind",10), verification = field(body,"verification",10);
        check(verification=="campus" || verification=="community","verification");
        check(kind=="human" || kind=="resource" || kind=="agent","kind");
        if (kind=="agent") require_uuid(agent,"agent_id");
        else check(agent.empty(),"agent_id");
        auto contact = field(body,"contact",300,kind=="resource");
        check(kind=="resource" || contact.empty(),"contact");
        std::optional<std::string> hours;
        if (body.contains("hours")) hours=std::to_string(number(body,"hours",1,168));
        auto result=s.query(R"SQL(
            INSERT INTO candidate_profiles(id,pool,user_id,kind,agent_id,label,tag,evidence,hours,mode,terms,
                                           school,city,contact,verification,verification_source)
            SELECT $1,$2,u.id,$4,NULLIF($5,'')::uuid,$6,$7,$8,$9,$10,$11,$12,$13,$14,$15,$16
            FROM users u WHERE u.id=$3 AND u.status='active' AND ($5='' OR EXISTS(
                SELECT 1 FROM agents a WHERE a.id=NULLIF($5,'')::uuid AND a.owner_id=u.id AND a.status='active'))
            ON CONFLICT DO NOTHING RETURNING id
        )SQL",{id,field(body,"pool",64),user,kind,agent,field(body,"label",120),skill(body),
               field(body,"evidence",500,false),hours,mode(body),field(body,"terms",500),
               field(body,"school",80,false),field(body,"city",80,false),contact,verification,
               field(body,"verification_source",120)});
        conflict(!result.rows());
    }
    audit(s,"system",{},"candidate."+action,"candidate",id,"success",uuid4());
    s.commit();
    return {{"id",id}};
}

Json CoreService::candidateProfiles(const std::string& user, const std::string&)
{
    return items(db_.session().query(R"SQL(
        SELECT to_jsonb(c) FROM (
            SELECT id,pool,kind,label,tag,evidence,hours,mode,terms,school,city,contact,verification,
                   status,revision,share_school,share_city
            FROM candidate_profiles WHERE user_id=$1 ORDER BY pool,label,id
        ) c
    )SQL",{user}));
}

Json CoreService::candidateConsent(const std::string& user, const std::string& profile, const Json& body, const std::string& rid)
{
    require_uuid(profile,"profile_id");
    require_allowed_fields(body,{"revision","publish","share_school","share_city"});
    for (auto key: {"publish","share_school","share_city"}) check(body.contains(key) && body[key].is_boolean(),key);
    const bool publish=body["publish"].get<bool>();
    auto s=db_.session();
    s.begin();
    auto row=s.query(R"SQL(
        UPDATE candidate_profiles SET status=$3,revision=revision+1,
            share_school=($4::boolean AND school<>''),share_city=($5::boolean AND city<>'')
        WHERE id=$1 AND user_id=$2 AND status<>'disabled' AND revision=$6 RETURNING id
    )SQL",{profile,user,publish?"published":"withdrawn",publish && body["share_school"] ? "true":"false",
           publish && body["share_city"] ? "true":"false",std::to_string(number(body,"revision",1))});
    if (!row.rows()) {
        s.rollback();
        audit(s,"user",user,"candidate.consent","candidate",profile,"denied",rid);
        conflict(true);
    }
    if (!publish) closeContacts(s,profile,true);
    audit(s,"user",user,publish?"candidate.publish":"candidate.withdraw","candidate",profile,"success",rid);
    s.commit();
    return {{"ok",true}};
}

Json CoreService::matchingOptions(const std::string& user, const std::string& project, const std::string& rid)
{
    require_uuid(project,"project_id");
    auto s=db_.session();
    requireProjectRole(s,project,user,false,"candidate.match",rid);
    auto row=s.query("SELECT COALESCE(json_agg(pool ORDER BY pool),'[]') FROM candidate_pool_grants g "
                     "JOIN projects p ON p.id=g.project_id WHERE p.id=$1 AND p.status='active'",{project});
    return {{"pools",Json::parse(row.get(0,0))},{"tags",tags}};
}

Json CoreService::searchCandidates(const std::string& user, const std::string& project, const Json& body, const std::string& rid)
{
    require_uuid(project,"project_id");
    require_allowed_fields(body,{"gap_id","version","client_request_id","pool","tag","school","city","min_hours","mode"});
    const auto gap=json_string(body,"gap_id"), key=json_string(body,"client_request_id");
    require_uuid(gap,"gap_id");
    require_uuid(key,"client_request_id");
    auto pool=field(body,"pool",64), tag=skill(body), school=field(body,"school",80,false), city=field(body,"city",80,false);
    auto hours=std::to_string(body.contains("min_hours") ? number(body,"min_hours",0,168) : 0);
    auto version=std::to_string(number(body,"version",1)), work=mode(body);
    auto id=uuid4();
    {
        auto s=db_.session();
        s.begin();
        requireProjectRole(s,project,user,true,"candidate.match",rid);
        active(s,project);
        if (!s.query("SELECT 1 FROM candidate_pool_grants WHERE project_id=$1 AND pool=$2",{project,pool}).rows()) {
            s.rollback();
            auditDenied(user,"candidate.match",project,rid);
            throw ServiceError(403,"FORBIDDEN","pool is not available");
        }
        auto run=s.query(R"SQL(
            INSERT INTO candidate_matches(id,project_id,owner_id,gap_id,version,pool,filters,client_request_id)
            SELECT $1,$2,$3,g.id,g.confirmed_version,$6,$7::jsonb,$8 FROM capability_gaps g
            WHERE g.project_id=$2 AND g.id=$4 AND g.confirmed_version=$5 AND g.draft_revision=g.confirmed_draft_revision
            ON CONFLICT(project_id,owner_id,client_request_id) DO NOTHING RETURNING id
        )SQL",{id,project,user,gap,version,pool,body.dump(),key});
        if (!run.rows()) {
            auto duplicate=s.query("SELECT id FROM candidate_matches WHERE project_id=$1 AND owner_id=$2 AND client_request_id=$3 "
                                   "AND filters=$4::jsonb AND NOT revoked",{project,user,key,body.dump()});
            conflict(!duplicate.rows());
            id=duplicate.get(0,0);
        } else {
            s.query(R"SQL(
                INSERT INTO candidate_results(match_id,profile_id,revision,position,reasons)
                SELECT $1,c.id,c.revision,row_number() OVER w,
                    jsonb_build_array('skill', CASE WHEN c.evidence<>'' THEN 'evidence' ELSE 'no_evidence' END,
                        CASE WHEN c.hours IS NULL THEN 'time_unknown' WHEN $6::int>0 THEN 'time_match' ELSE 'time_listed' END)
                    || CASE WHEN $4<>'' THEN '["school"]' ELSE '[]' END::jsonb
                    || CASE WHEN $5<>'' THEN '["city"]' ELSE '[]' END::jsonb
                    || CASE WHEN $7<>'either' THEN '["mode"]' ELSE '[]' END::jsonb
                FROM eligible_candidates c
                WHERE c.pool=$2 AND c.tag=$3 AND ($4='' OR (c.share_school AND c.school=$4))
                    AND ($5='' OR (c.share_city AND c.city=$5)) AND (c.hours IS NULL OR c.hours>=$6::int)
                    AND ($7='either' OR c.mode IN ('either',$7))
                    AND NOT EXISTS(SELECT 1 FROM project_members pm WHERE pm.project_id=$8 AND pm.user_id=c.user_id)
                WINDOW w AS (ORDER BY (c.evidence<>'') DESC,(c.hours IS NOT NULL) DESC,c.id)
                ORDER BY 4 LIMIT 200
            )SQL",{id,pool,tag,school,city,hours,work,project});
            audit(s,"user",user,"candidate.match","candidate_match",id,"success",rid);
        }
        s.commit();
    }
    return matchPage(user,project,id,0,rid);
}

namespace {
PgResult currentMatch(PgSession& s, const std::string& user, const std::string& project, const std::string& match)
{
    return s.query(R"SQL(
        SELECT m.created_at,m.rule_version,m.version=g.confirmed_version,v.capability,
               jsonb_strip_nulls(jsonb_build_object('related_deliverable',v.related_deliverable,
                   'timeframe',v.timeframe,'priority',v.priority,'acceptance_criteria',v.acceptance_criteria))
        FROM candidate_matches m JOIN candidate_pool_grants a ON a.project_id=m.project_id AND a.pool=m.pool
        JOIN capability_gaps g ON g.id=m.gap_id AND g.project_id=m.project_id
        JOIN capability_gap_versions v ON v.gap_id=g.id AND v.version=m.version
        WHERE m.project_id=$1 AND m.owner_id=$2 AND m.id=$3 AND NOT m.revoked
    )SQL",{project,user,match});
}

bool note(PgSession& s, const std::string& contact, const std::string& user, const std::string& key, const std::string& message)
{
    auto added=s.query(R"SQL(
        INSERT INTO candidate_notes(contact_id,sender_id,client_request_id,body) VALUES($1,$2,$3,$4)
        ON CONFLICT(contact_id,sender_id,client_request_id) DO NOTHING RETURNING seq
    )SQL",{contact,user,key,message});
    if (!added.rows())
        conflict(!s.query("SELECT 1 FROM candidate_notes WHERE contact_id=$1 AND sender_id=$2 AND client_request_id=$3 AND body=$4",
                          {contact,user,key,message}).rows());
    if (added.rows()) s.query("SELECT notify_candidate_inbox(ARRAY[$1::uuid])",{contact});
    return added.rows()!=0;
}
} // namespace

Json CoreService::matchPage(const std::string& user, const std::string& project, const std::string& match, int after,
                            const std::string& rid)
{
    require_uuid(project,"project_id");
    require_uuid(match,"match_id");
    auto s=db_.session();
    s.begin();
    requireProjectRole(s,project,user,true,"candidate.match",rid);
    active(s,project);
    auto run=currentMatch(s,user,project,match);
    if (!run.rows()) {
        s.rollback();
        auditDenied(user,"candidate.match",project,rid);
        throw ServiceError(403,"FORBIDDEN","match is not accessible");
    }
    Json page={{"id",match},{"created_at",run.get(0,0)},{"rule_version",std::stoi(run.get(0,1))},
               {"items",Json::array()},{"has_more",false},{"next_after",after},{"expired",run.get(0,2)!="t"}};
    if (run.get(0,2)=="t") {
        auto rows=s.query(R"SQL(
            SELECT r.position,jsonb_strip_nulls(jsonb_build_object(
                'id',c.id,'kind',c.kind,'label',c.label,'tag',c.tag,'mode',c.mode,'terms',c.terms,
                'evidence',c.evidence,'verification',c.verification,'position',r.position,'reasons',r.reasons,
                'school',CASE WHEN c.share_school THEN c.school END,'city',CASE WHEN c.share_city THEN c.city END,
                'contact_id',(SELECT id FROM candidate_threads WHERE match_id=r.match_id AND profile_id=c.id),
                'contact',NULLIF(c.contact,''))) || jsonb_build_object('hours',c.hours)
            FROM candidate_results r JOIN eligible_candidates c ON c.id=r.profile_id AND c.revision=r.revision
            WHERE r.match_id=$1 AND r.position>$2
              AND NOT EXISTS(SELECT 1 FROM project_members pm WHERE pm.project_id=$3 AND pm.user_id=c.user_id)
            ORDER BY r.position LIMIT 11 FOR SHARE OF c
        )SQL",{match,std::to_string(after),project});
        int last=after;
        Json positions=Json::array();
        for (int i=0;i<rows.rows() && i<10;++i) {
            last=std::stoi(rows.get(i,0));
            page["items"].push_back(Json::parse(rows.get(i,1)));
            positions.push_back(last);
        }
        if (!positions.empty())
            s.query("UPDATE candidate_results SET shown=true WHERE match_id=$1 AND NOT shown "
                    "AND position IN (SELECT value::int FROM jsonb_array_elements_text($2::jsonb))",
                    {match,positions.dump()});
        page["has_more"]=rows.rows()>10;
        page["next_after"]=last;
        page["expired"]=s.query(R"SQL(
            SELECT 1 FROM candidate_results r JOIN candidate_profiles c ON c.id=r.profile_id
            WHERE r.match_id=$1 AND (NOT EXISTS(SELECT 1 FROM eligible_candidates e WHERE e.id=c.id AND e.revision=r.revision)
              OR EXISTS(SELECT 1 FROM project_members pm WHERE pm.project_id=$2 AND pm.user_id=c.user_id)) LIMIT 1
        )SQL",{match,project}).rows()>0;
    }
    s.commit();
    return page;
}

Json CoreService::startContact(const std::string& user, const std::string& project, const std::string& match,
                               const Json& body, const std::string& rid)
{
    require_allowed_fields(body,{"profile_id","client_request_id","brief","message","share_fields"});
    auto profile=json_string(body,"profile_id"), key=json_string(body,"client_request_id");
    require_uuid(project,"project_id");
    require_uuid(match,"match_id");
    require_uuid(profile,"profile_id");
    require_uuid(key,"client_request_id");
    auto brief=field(body,"brief",500), message=field(body,"message",2000);
    auto s=db_.session();
    s.begin();
    requireProjectRole(s,project,user,true,"candidate.match",rid);
    active(s,project);
    auto run=currentMatch(s,user,project,match);
    if (!run.rows()) {
        s.rollback();
        auditDenied(user,"candidate.contact",project,rid);
        throw ServiceError(403,"FORBIDDEN","match is not accessible");
    }
    conflict(run.get(0,2)!="t");
    const auto fields=body.contains("share_fields") ? body["share_fields"] : Json::array();
    check(fields.is_array() && fields.size()<=4,"share_fields");
    const auto confirmed=Json::parse(run.get(0,4));
    auto snapshot=Json::object();
    for (const auto& name:fields) {
        check(name.is_string(),"share_fields");
        auto key=name.get<std::string>();
        check(confirmed.contains(key) && !snapshot.contains(key),"share_fields");
        snapshot[key]=confirmed[key];
    }
    auto target=s.query(R"SQL(
        SELECT c.id FROM candidate_results r JOIN eligible_candidates c ON c.id=r.profile_id AND c.revision=r.revision
        WHERE r.match_id=$1 AND c.id=$2 AND r.shown AND c.kind<>'resource'
        AND NOT EXISTS(SELECT 1 FROM project_members pm WHERE pm.project_id=$3 AND pm.user_id=c.user_id)
        FOR SHARE OF c
    )SQL",{match,profile,project});
    conflict(!target.rows());
    auto id=uuid4();
    auto created=s.query("INSERT INTO candidate_contacts(id,match_id,profile_id,brief,capability,gap_snapshot) VALUES($1,$2,$3,$4,$5,$6::jsonb) "
                         "ON CONFLICT DO NOTHING RETURNING id",{id,match,profile,brief,run.get(0,3),snapshot.dump()});
    if (!created.rows()) {
        auto existing=s.query("SELECT t.id FROM candidate_threads t JOIN candidate_notes n ON n.contact_id=t.id "
                              "WHERE t.match_id=$1 AND t.profile_id=$2 AND t.brief=$3 AND NOT t.read_only "
                              "AND n.client_request_id=$4 AND n.sender_id=$5 AND t.gap_snapshot=$6::jsonb "
                              "AND n.seq=(SELECT min(seq) FROM candidate_notes WHERE contact_id=t.id)",
                              {match,profile,brief,key,user,snapshot.dump()});
        conflict(!existing.rows());
        id=existing.get(0,0);
    }
    note(s,id,user,key,message);
    if (created.rows()) audit(s,"user",user,"candidate.contact","candidate_contact",id,"success",rid);
    s.commit();
    return {{"id",id}};
}

Json CoreService::candidateEvents(const std::string& user, long long cursor)
{
    auto row=db_.session().query("SELECT revision FROM candidate_inbox_revisions WHERE user_id=$1",{user});
    long long revision=row.rows()?std::stoll(row.get(0,0)):0;
    Json events=Json::array();
    if (cursor!=revision) events.push_back({{"seq",revision},{"type","candidate.inbox.changed"}});
    return {{"cursor",revision},{"items",events}};
}

Json CoreService::candidateContacts(const std::string& user, const std::string& contact, long long before,
                                    bool summary, const std::string& rid)
{
    if (!contact.empty()) require_uuid(contact,"contact_id");
    const int limit=summary?1:50;
    auto s=db_.session();
    auto rows=s.query(R"SQL(
        WITH page AS (
            SELECT t.*,c.label,last_note.seq AS latest
            FROM candidate_threads t JOIN candidate_profiles c ON c.id=t.profile_id
            CROSS JOIN LATERAL (SELECT seq FROM candidate_notes WHERE contact_id=t.id ORDER BY seq DESC LIMIT 1) last_note
            WHERE $1 IN (t.owner_id,t.user_id)
              AND CASE WHEN $2::text='' THEN ($3::bigint=0 OR last_note.seq<$3)
                       ELSE t.id=NULLIF($2,'')::uuid END
            ORDER BY latest DESC LIMIT 51
        )
        SELECT jsonb_build_object('id',t.id,'as_owner',t.owner_id=$1,'brief',t.brief,'capability',t.capability,
            'gap_snapshot',t.gap_snapshot,'ended',t.ended,'candidate_label',CASE WHEN NOT t.read_only THEN t.label ELSE '' END,
            'read_only',t.read_only,'notes',notes.list,'has_more',notes.more,'next_before',notes.oldest)
            || jsonb_strip_nulls(jsonb_build_object('read_until',t.read_until)),t.latest
        FROM page t CROSS JOIN LATERAL (
            SELECT COALESCE(jsonb_agg(jsonb_build_object('seq',seq,'mine',sender_id=$1,'message',body,
                'created_at',created_at) ORDER BY seq) FILTER (WHERE rn<=$4::int),'[]') AS list,
                count(*)>$4 AS more,COALESCE(min(seq) FILTER (WHERE rn<=$4),0) AS oldest FROM (
                SELECT *,row_number() OVER (ORDER BY seq DESC) rn FROM candidate_notes
                WHERE contact_id=t.id AND ($2='' OR $3=0 OR seq<$3) ORDER BY seq DESC LIMIT $4::int+1
            ) recent
        ) notes ORDER BY t.latest DESC
    )SQL",{user,contact,std::to_string(before),std::to_string(limit)});
    if (!contact.empty()) {
        if (!rows.rows()) {
            audit(s,"user",user,"candidate.denied","candidate_contact",contact,"denied",rid);
            throw ServiceError(403,"FORBIDDEN","contact is not accessible");
        }
        return Json::parse(rows.get(0,0));
    }
    Json list=Json::array();
    long long next=0;
    for (int i=0;i<rows.rows() && i<50;++i) {
        list.push_back(Json::parse(rows.get(i,0)));
        next=std::stoll(rows.get(i,1));
    }
    return {{"items",list},{"has_more",rows.rows()>50},{"next_before",next}};
}

Json CoreService::contactAction(const std::string& user, const std::string& contact, const Json& body, const std::string& rid)
{
    require_uuid(contact,"contact_id");
    require_allowed_fields(body,{"action","client_request_id","message"});
    auto action=field(body,"action",10);
    check(action=="reply" || action=="end" || action=="exit","action");
    auto s=db_.session();
    s.begin();
    auto scope=s.query("SELECT project_id,profile_id FROM candidate_threads WHERE id=$1 AND $2 IN(owner_id,user_id)",{contact,user});
    auto denied=[&](){
        s.rollback();
        audit(s,"user",user,"candidate.denied","candidate_contact",contact,"denied",rid);
        throw ServiceError(403,"FORBIDDEN","contact is not accessible");
    };
    if (!scope.rows()) denied();
    s.query("SELECT id FROM projects WHERE id=$1 FOR UPDATE",{scope.get(0,0)});
    s.query("SELECT id FROM candidate_profiles WHERE id=$1 FOR SHARE",{scope.get(0,1)});
    auto row=s.query("SELECT read_only,ended FROM candidate_threads WHERE id=$1 AND $2 IN(owner_id,user_id)",{contact,user});
    if (!row.rows()) denied();
    if (action=="exit") {
        s.query("SELECT notify_candidate_inbox(ARRAY[$1::uuid])",{contact});
        s.query("UPDATE candidate_contacts SET exited=true WHERE id=$1",{contact});
    } else if (action=="end") {
        if (row.get(0,1)=="t") { s.commit(); return {{"ok",true}}; }
        conflict(row.get(0,0)=="t");
        s.query("UPDATE candidate_contacts SET closed=true,ended=true WHERE id=$1",{contact});
        s.query("SELECT notify_candidate_inbox(ARRAY[$1::uuid])",{contact});
    } else {
        conflict(row.get(0,0)=="t");
        auto key=json_string(body,"client_request_id");
        require_uuid(key,"client_request_id");
        if (!note(s,contact,user,key,field(body,"message",2000))) {
            s.commit();
            return {{"ok",true}};
        }
    }
    audit(s,"user",user,"candidate."+action,"candidate_contact",contact,"success",rid);
    s.commit();
    return {{"ok",true}};
}
} // namespace ws
