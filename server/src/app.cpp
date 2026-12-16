#include "http_server.hpp"
#include "login_client_ip.hpp"
#include <drogon/drogon.h>
#include <mutex>
#include <set>
#include <semaphore>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>
#include <limits>
#include <memory>
using namespace drogon;
namespace ws {
namespace {
std::string required_request_id(const HttpRequestPtr& req) {
    auto value = req->getHeader("x-request-id");
    if (value.empty()) value = req->getParameter("request_id");
    if (trim(value).empty()) throw ServiceError(400, "VALIDATION_FAILED", "X-Request-ID is required");
    return request_id_from(value);
}
Json parse_body(const HttpRequestPtr& req) {
    if (req->body().empty()) throw ServiceError(400, "VALIDATION_FAILED", "JSON body is required");
    Json body;
    try { body = Json::parse(std::string(req->body())); }
    catch (...) { throw ServiceError(400, "VALIDATION_FAILED", "request body is invalid JSON"); }
    if (!body.is_object()) throw ServiceError(400, "VALIDATION_FAILED", "request body must be an object");
    return body;
}
std::string idempotency_key(const HttpRequestPtr& req) {
    auto value = req->getHeader("idempotency-key");
    if (!value.empty() && (value.size() < 8 || value.size() > 100))
        throw ServiceError(400, "VALIDATION_FAILED", "Idempotency-Key must be 8-100 characters");
    return value;
}
long long integer_query_param(const HttpRequestPtr& req, const std::string& name, long long fallback,
                              long long minimum, long long maximum) {
    const auto raw = req->getParameter(name);
    if (raw.empty()) return fallback;
    std::size_t consumed = 0;
    long long value = 0;
    try { value = std::stoll(raw, &consumed); }
    catch (...) { throw ServiceError(400, "VALIDATION_FAILED", name + " must be an integer"); }
    if (consumed != raw.size() || value < minimum || value > maximum)
        throw ServiceError(400, "VALIDATION_FAILED", name + " must be between " + std::to_string(minimum) +
                                                         " and " + std::to_string(maximum));
    return value;
}
HttpResponsePtr json_response(const Json& body, int status, const std::string& rid) {
    auto response = HttpResponse::newHttpResponse();
    response->setStatusCode(static_cast<HttpStatusCode>(status));
    response->setContentTypeCode(CT_APPLICATION_JSON);
    response->addHeader("Cache-Control", "no-store");
    response->addHeader("X-Request-ID", rid);
    response->setBody(body.dump());
    return response;
}
HttpResponsePtr error_response(const ServiceError& error, const std::string& rid) {
    return json_response({{"code", error.code}, {"message", error.what()}, {"request_id", rid}, {"retryable", error.retryable}}, error.http_status, rid);
}
HttpResponsePtr internal_error(const std::string& rid) {
    return error_response(ServiceError(500, "INTERNAL", "service temporarily unavailable", true), rid);
}
// Notifications are wakeups. The durable cursor supplies all event data in order.
class EventNotifications {
public:
    using Callback = std::function<void()>;

    explicit EventNotifications(const std::string& database_url)
        : listener_([this, database_url](std::stop_token stop) { listen(stop, database_url); }) {}

    // Subscriptions and dispatch run on the same Drogon loop.
    void subscribe(const std::string& key, const void* subscriber, Callback callback) {
        subscribers_[key].emplace(subscriber, std::move(callback));
    }

    void unsubscribe(const std::string& key, const void* subscriber) {
        auto found = subscribers_.find(key);
        if (found == subscribers_.end()) return;
        found->second.erase(subscriber);
        if (found->second.empty()) subscribers_.erase(found);
    }

private:
    void dispatch() {
        std::set<std::string> keys;
        bool replay_all;
        {
            std::lock_guard lock(mutex_);
            keys.swap(pending_);
            replay_all = std::exchange(replay_all_, false);
            scheduled_ = false;
        }
        // A stream can be woken by either its event key or its session key.
        std::unordered_map<const void*, Callback> callbacks;
        if (replay_all) {
            for (const auto& group : subscribers_)
                callbacks.insert(group.second.begin(), group.second.end());
        } else {
            for (const auto& key : keys) {
                auto found = subscribers_.find(key);
                if (found == subscribers_.end()) continue;
                callbacks.insert(found->second.begin(), found->second.end());
            }
        }
        for (const auto& entry : callbacks) entry.second();
    }

    void enqueue(const char* key) {
        std::lock_guard lock(mutex_);
        if (!key) replay_all_ = true;
        if (!replay_all_ && !pending_.contains(key)) {
            // One pending wakeup per stream. A full mailbox falls back to cursor replay.
            if (pending_.size() == 512) replay_all_ = true;
            else pending_.emplace(key);
        }
        if (replay_all_) pending_.clear();
        if (scheduled_) return;
        scheduled_ = true;
        drogon::app().getLoop()->queueInLoop([this] { dispatch(); });
    }

    void listen(std::stop_token stop, const std::string& database_url) {
        const char* keys[] = {"dbname", "connect_timeout", nullptr};
        const char* values[] = {database_url.c_str(), "3", nullptr};
        while (!stop.stop_requested()) {
            std::unique_ptr<PGconn, decltype(&PQfinish)> connection(
                PQconnectdbParams(keys, values, 1), PQfinish);
            if (connection && PQstatus(connection.get()) == CONNECTION_OK) {
                std::unique_ptr<PGresult, decltype(&PQclear)> result(
                    PQexec(connection.get(), "LISTEN workspace_events"), PQclear);
                if (result && PQresultStatus(result.get()) == PGRES_COMMAND_OK &&
                    PQsetnonblocking(connection.get(), 1) == 0) {
                    // LISTEN is active before replay, including after a disconnect.
                    enqueue(nullptr);
                    while (!stop.stop_requested() && PQconsumeInput(connection.get())) {
                        while (auto* notification = PQnotifies(connection.get())) {
                            enqueue(notification->extra);
                            PQfreemem(notification);
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(25));
                    }
                }
            }
            if (!stop.stop_requested()) {
                LOG_WARN << "Workspace event listener disconnected; retrying";
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        }
    }

    std::unordered_map<std::string, std::unordered_map<const void*, Callback>> subscribers_;
    std::mutex mutex_;
    std::set<std::string> pending_;
    bool replay_all_{false};
    bool scheduled_{false};
    std::jthread listener_;
};

class Api {
public:
    Api(CoreService& service, const Config& config)
        : service_(service), config_(config), trusted_login_proxies_(trusted_login_proxies(config.trusted_login_proxy_addresses)) {}
    void startNotifications() { notifications_ = std::make_unique<EventNotifications>(config_.database_url); }
    void registerRoutes();
private:
    AuthSession authenticate(const HttpRequestPtr& req) { return service_.authenticate(req->getCookie("workspace_session")); }
    void limitWrite(const HttpRequestPtr& req, const AuthSession& session) {
        if (req->method() != Get && req->method() != Head && req->method() != Options)
            service_.checkRequestRate("write:" + session.user_id, 240);
    }
    std::shared_ptr<void> reserveStream() {
        if (!stream_slots_->try_acquire())
            throw ServiceError(429, "RATE_LIMITED", "event stream capacity reached", true);
        return {nullptr, [slots = stream_slots_](void*) { slots->release(); }};
    }
    void enforce_origin(const HttpRequestPtr& req) {
        const auto& origin = req->getHeader("origin");
        if (origin.empty()) return;
        for (const auto& candidate : split(config_.app_origin, ',')) {
            if (trim(candidate) == origin) return;
        }
        throw ServiceError(403, "FORBIDDEN", "request origin is not allowed");
    }
    template <typename F>
    void run_session(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>& cb,
                     const std::string& quota, int status, F&& operation) {
        const auto rid = request_id_from(req->getHeader("x-request-id"));
        try {
            enforce_origin(req);
            const auto client_ip = login_client_ip(req->peerAddr().toIp(), req->getHeader("x-forwarded-for"), trusted_login_proxies_);
            service_.checkRequestRate(quota + ":" + client_ip, 8);
            if (status == 201 && lower(trim(split(req->getHeader("content-type"), ';').front())) != "application/json")
                throw ServiceError(400, "VALIDATION_FAILED", "application/json content type is required");
            Json result = operation(parse_body(req), required_request_id(req));
            Cookie cookie("workspace_session", result.at("token").get<std::string>());
            result.erase("token");
            auto response = json_response(result, status, rid);
            cookie.setPath("/");
            cookie.setHttpOnly(true);
            cookie.setSecure(config_.cookie_secure);
            cookie.setSameSite(Cookie::SameSite::kLax);
            cookie.setMaxAge(config_.session_ttl_seconds);
            response->addCookie(std::move(cookie));
            cb(response);
        } catch (const ServiceError& e) { cb(error_response(e, rid)); }
        catch (...) { cb(internal_error(rid)); }
    }
    template <typename F>
    void run_json(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>& cb, bool authenticated, F&& operation, int status = 200) {
        const std::string rid = request_id_from(req->getHeader("x-request-id"));
        try {
            const std::string checked = required_request_id(req);
            std::optional<AuthSession> session;
            if (authenticated) {
                session = authenticate(req);
                limitWrite(req, *session);
            }
            cb(json_response(operation(session.value_or(AuthSession{}), checked), status, checked));
        } catch (const ServiceError& e) { cb(error_response(e, rid)); }
        catch (...) { cb(internal_error(rid)); }
    }
    template <typename F>
    void run_empty(const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>& cb, bool authenticated, F&& operation) {
        const std::string rid = request_id_from(req->getHeader("x-request-id"));
        try {
            const std::string checked = required_request_id(req);
            std::optional<AuthSession> session;
            if (authenticated) {
                session = authenticate(req);
                limitWrite(req, *session);
            }
            operation(session.value_or(AuthSession{}), checked);
            auto response = HttpResponse::newHttpResponse();
            response->setStatusCode(k204NoContent);
            response->addHeader("Cache-Control", "no-store");
            response->addHeader("X-Request-ID", checked);
            cb(response);
        } catch (const ServiceError& e) { cb(error_response(e, rid)); }
        catch (...) { cb(internal_error(rid)); }
    }
    void registerRunRoutes();
    CoreService& service_;
    const Config& config_;
    const std::vector<std::string> trusted_login_proxies_;
    std::unique_ptr<EventNotifications> notifications_;
    std::shared_ptr<std::counting_semaphore<200>> stream_slots_ =
        std::make_shared<std::counting_semaphore<200>>(200);
};
} // namespace

struct StreamState {
    std::shared_ptr<void> slot;
    std::shared_ptr<ResponseStream> stream;
    trantor::TimerId timer{0};
    long long cursor{0};
    std::chrono::steady_clock::time_point last_heartbeat{std::chrono::steady_clock::now()};
    bool closed{false};
};
void Api::registerRoutes()
{
    auto& app = drogon::app();
    app.registerHandler("/api/v1/health", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb) {
        Json result;
        int status = 200;
        try { result = service_.health(); }
        catch (...) { result = {{"status", "degraded"}, {"database", "unavailable"}, {"version", "1.0.0"}}; }
        if (result.value("database", "") != "ok") status = 503;
        cb(json_response(result, status, request_id_from(req->getHeader("x-request-id"))));
    }, {Get});

    app.registerHandler("/api/v1/auth/login", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb) {
        run_session(req, cb, "login", 200, [this](const Json& body, const std::string& rid) {
            require_allowed_fields(body, {"username", "password"});
            return service_.login(json_string(body, "username"), json_string(body, "password"), rid);
        });
    }, {Post});

    app.registerHandler("/api/v1/auth/bootstrap", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb) {
        if (req->method() == Get) {
            run_json(req, cb, false, [this](const AuthSession&, const std::string&) {
                return service_.accountBootstrapStatus();
            });
            return;
        }
        run_session(req, cb, "account.setup", 201, [this](const Json& body, const std::string& rid) {
            return service_.bootstrapAccount(body, rid);
        });
    }, {Get, Post});

    app.registerHandler("/api/v1/auth/account-invitations/redeem", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb) {
        run_session(req, cb, "account.setup", 201, [this](const Json& body, const std::string& rid) {
            return service_.acceptAccountInvitation(body, rid);
        });
    }, {Post});

    app.registerHandler("/api/v1/auth/logout", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb) {
        const std::string rid = request_id_from(req->getHeader("x-request-id"));
        try {
            enforce_origin(req);
            auto session = authenticate(req);
            limitWrite(req, session);
            service_.logout(session.token, session.user_id, required_request_id(req));
            auto response = HttpResponse::newHttpResponse();
            response->setStatusCode(k204NoContent);
            Cookie cookie("workspace_session", "");
            cookie.setPath("/");
            cookie.setMaxAge(0);
            cookie.setHttpOnly(true);
            response->addCookie(std::move(cookie));
            cb(response);
        } catch (const ServiceError& e) { cb(error_response(e, rid)); }
        catch (...) { cb(internal_error(rid)); }
    }, {Post});

    app.registerHandler("/api/v1/me", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb) {
        run_json(req, cb, true, [this](const AuthSession& s, const std::string&) { return service_.currentUser(s.user_id); });
    }, {Get});

    app.registerHandler("/api/v1/agents", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb) {
        if (req->method() == Get) {
            run_json(req, cb, true, [this](const AuthSession& s, const std::string& rid) { return service_.listAgents(s.user_id, rid); });
        } else {
            run_json(req, cb, true, [this, req](const AuthSession& s, const std::string& rid) {
                enforce_origin(req); return service_.createAgent(s.user_id, parse_body(req), rid);
            }, 201);
        }
    }, {Get, Post});

    app.registerHandler("/api/v1/projects", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb) {
        if (req->method() == Get) {
            run_json(req, cb, true, [this](const AuthSession& s, const std::string& rid) {
                return service_.listProjects(s.user_id, rid);
            });
        } else {
            run_json(req, cb, true, [this, req](const AuthSession& s, const std::string& rid) {
                enforce_origin(req); return service_.createProject(s.user_id, parse_body(req), rid);
            }, 201);
        }
    }, {Get, Post});

    app.registerHandler("/api/v1/projects/{1}", [this](const HttpRequestPtr& req,
                                                       std::function<void(const HttpResponsePtr&)>&& cb,
                                                       const std::string& projectId) {
        run_json(req, cb, true, [this, req, projectId](const AuthSession& s, const std::string& rid) {
            if (req->method() == Patch) {
                enforce_origin(req);
                return service_.updateProjectIntake(s.user_id, projectId, parse_body(req), rid);
            }
            return service_.getProject(s.user_id, projectId, rid);
        });
    }, {Get, Patch});

    app.registerHandler("/api/v1/projects/{1}/archive", [this](const HttpRequestPtr& req,
                                                                std::function<void(const HttpResponsePtr&)>&& cb,
                                                                const std::string& projectId) {
        run_json(req, cb, true, [this, req, projectId](const AuthSession& s, const std::string& rid) {
            enforce_origin(req); return service_.archiveProject(s.user_id, projectId, rid);
        });
    }, {Post});

    app.registerHandler("/api/v1/projects/{1}/audit-events", [this](const HttpRequestPtr& req,
                                                                   std::function<void(const HttpResponsePtr&)>&& cb,
                                                                   const std::string& projectId) {
        run_json(req, cb, true, [this, req, projectId](const AuthSession& s, const std::string& rid) {
            int limit = 50;
            if (!req->getParameter("limit").empty()) {
                const auto raw = req->getParameter("limit");
                std::size_t consumed = 0;
                try { limit = std::stoi(raw, &consumed); }
                catch (...) { throw ServiceError(400, "VALIDATION_FAILED", "limit must be an integer"); }
                if (consumed != raw.size())
                    throw ServiceError(400, "VALIDATION_FAILED", "limit must be an integer");
            }
            return service_.listProjectAuditEvents(s.user_id, projectId, limit, rid);
        });
    }, {Get});

    app.registerHandler("/api/v1/conversations/{1}/audit-events", [this](const HttpRequestPtr& req,
                                                                         std::function<void(const HttpResponsePtr&)>&& cb,
                                                                         const std::string& conversationId) {
        run_json(req, cb, true, [this, req, conversationId](const AuthSession& s, const std::string& rid) {
            const auto limit = static_cast<int>(integer_query_param(req, "limit", 50, 1, 100));
            service_.checkRequestRate("audit.read:" + s.user_id, 8);
            return service_.listRoomAuditEvents(s.user_id, conversationId, limit, rid);
        });
    }, {Get});

    app.registerHandler("/api/v1/projects/{1}/members", [this](const HttpRequestPtr& req,
                                                               std::function<void(const HttpResponsePtr&)>&& cb,
                                                               const std::string& projectId) {
        if (req->method() == Get) {
            run_json(req, cb, true, [this, projectId](const AuthSession& s, const std::string& rid) {
                return service_.listProjectMembers(s.user_id, projectId, rid);
            });
        } else {
            run_json(req, cb, true, [this, req, projectId](const AuthSession& s, const std::string& rid) {
                enforce_origin(req); return service_.addProjectMember(s.user_id, projectId, parse_body(req), rid);
            }, 201);
        }
    }, {Get, Post});

    app.registerHandler("/api/v1/projects/{1}/members/{2}", [this](const HttpRequestPtr& req,
                                                                   std::function<void(const HttpResponsePtr&)>&& cb,
                                                                   const std::string& projectId,
                                                                   const std::string& userId) {
        if (req->method() == Patch) {
            run_json(req, cb, true, [this, req, projectId, userId](const AuthSession& s, const std::string& rid) {
                enforce_origin(req);
                return service_.updateProjectMember(s.user_id, projectId, userId, parse_body(req), rid);
            });
        } else {
            run_empty(req, cb, true, [this, req, projectId, userId](const AuthSession& s, const std::string& rid) {
                enforce_origin(req); service_.removeProjectMember(s.user_id, projectId, userId, rid);
            });
        }
    }, {Patch, Delete});

    app.registerHandler("/api/v1/projects/{1}/account-invitations", [this](const HttpRequestPtr& req,
                                                                           std::function<void(const HttpResponsePtr&)>&& cb,
                                                                           const std::string& projectId) {
        if (req->method() == Get) {
            run_json(req, cb, true, [this, projectId](const AuthSession& s, const std::string& rid) {
                return service_.listAccountInvitations(s.user_id, projectId, rid);
            });
            return;
        }
        run_json(req, cb, true, [this, req, projectId](const AuthSession& s, const std::string& rid) {
            enforce_origin(req);
            return service_.issueAccountInvitation(s.user_id, projectId, parse_body(req), rid);
        }, 201);
    }, {Get, Post});

    app.registerHandler("/api/v1/projects/{1}/account-invitations/{2}", [this](const HttpRequestPtr& req,
                                                                               std::function<void(const HttpResponsePtr&)>&& cb,
                                                                               const std::string& projectId,
                                                                               const std::string& inviteId) {
        run_empty(req, cb, true, [this, req, projectId, inviteId](const AuthSession& s, const std::string& rid) {
            enforce_origin(req);
            service_.revokeAccountInvitation(s.user_id, projectId, inviteId, rid);
        });
    }, {Delete});

    app.registerHandler("/api/v1/projects/{1}/agents", [this](const HttpRequestPtr& req,
                                                              std::function<void(const HttpResponsePtr&)>&& cb,
                                                              const std::string& projectId) {
        if (req->method() == Get) {
            run_json(req, cb, true, [this, projectId](const AuthSession& s, const std::string& rid) {
                return service_.listProjectAgents(s.user_id, projectId, rid);
            });
        } else {
            run_json(req, cb, true, [this, req, projectId](const AuthSession& s, const std::string& rid) {
                enforce_origin(req); return service_.addProjectAgent(s.user_id, projectId, parse_body(req), rid);
            }, 201);
        }
    }, {Get, Post});

    app.registerHandler("/api/v1/projects/{1}/agents/{2}", [this](const HttpRequestPtr& req,
                                                                  std::function<void(const HttpResponsePtr&)>&& cb,
                                                                  const std::string& projectId,
                                                                  const std::string& agentId) {
        run_empty(req, cb, true, [this, req, projectId, agentId](const AuthSession& s, const std::string& rid) {
            enforce_origin(req); service_.removeProjectAgent(s.user_id, projectId, agentId, rid);
        });
    }, {Delete});

    app.registerHandler("/api/v1/candidate-profiles", [this](const HttpRequestPtr& req,
        std::function<void(const HttpResponsePtr&)>&& cb) {
        run_json(req, cb, true, [this](const AuthSession& s, const std::string& rid) {
            return service_.candidateProfiles(s.user_id, rid);
        });
    }, {Get});

    app.registerHandler("/api/v1/candidate-profiles/{1}", [this](const HttpRequestPtr& req,
        std::function<void(const HttpResponsePtr&)>&& cb, const std::string& profile) {
        run_json(req, cb, true, [this, req, profile](const AuthSession& s, const std::string& rid) {
            enforce_origin(req);
            return service_.candidateConsent(s.user_id, profile, parse_body(req), rid);
        });
    }, {Patch});

    app.registerHandler("/api/v1/projects/{1}/matching-options", [this](const HttpRequestPtr& req,
        std::function<void(const HttpResponsePtr&)>&& cb, const std::string& project) {
        run_json(req, cb, true, [this, project](const AuthSession& s, const std::string& rid) {
            return service_.matchingOptions(s.user_id, project, rid);
        });
    }, {Get});

    app.registerHandler("/api/v1/projects/{1}/matches", [this](const HttpRequestPtr& req,
        std::function<void(const HttpResponsePtr&)>&& cb, const std::string& project) {
        run_json(req, cb, true, [this, req, project](const AuthSession& s, const std::string& rid) {
            enforce_origin(req);
            return service_.searchCandidates(s.user_id, project, parse_body(req), rid);
        });
    }, {Post});

    app.registerHandler("/api/v1/projects/{1}/matches/{2}", [this](const HttpRequestPtr& req,
        std::function<void(const HttpResponsePtr&)>&& cb, const std::string& project, const std::string& match) {
        run_json(req, cb, true, [this, req, project, match](const AuthSession& s, const std::string& rid) {
            return service_.matchPage(s.user_id, project, match, static_cast<int>(integer_query_param(req, "after", 0, 0, 2147483647)), rid);
        });
    }, {Get});

    app.registerHandler("/api/v1/projects/{1}/matches/{2}/contacts", [this](const HttpRequestPtr& req,
        std::function<void(const HttpResponsePtr&)>&& cb, const std::string& project, const std::string& match) {
        run_json(req, cb, true, [this, req, project, match](const AuthSession& s, const std::string& rid) {
            enforce_origin(req);
            return service_.startContact(s.user_id, project, match, parse_body(req), rid);
        });
    }, {Post});

    app.registerHandler("/api/v1/candidate-contacts", [this](const HttpRequestPtr& req,
        std::function<void(const HttpResponsePtr&)>&& cb) {
        run_json(req, cb, true, [this,req](const AuthSession& s, const std::string& rid) {
            return service_.candidateContacts(s.user_id, {}, integer_query_param(req,"before",0,1,std::numeric_limits<long long>::max()),
                                              integer_query_param(req,"summary",0,0,1)!=0, rid);
        });
    }, {Get});

    app.registerHandler("/api/v1/candidate-contacts/{1}", [this](const HttpRequestPtr& req,
        std::function<void(const HttpResponsePtr&)>&& cb, const std::string& contact) {
        run_json(req, cb, true, [this, req, contact](const AuthSession& s, const std::string& rid) {
            if (req->method()==Get)
                return service_.candidateContacts(s.user_id, contact, integer_query_param(req,"before",0,1,std::numeric_limits<long long>::max()), false, rid);
            enforce_origin(req);
            return service_.contactAction(s.user_id, contact, parse_body(req), rid);
        });
    }, {Get, Post});

    app.registerHandler("/api/v1/projects/{1}/capability-gaps", [this](const HttpRequestPtr& req,
                                                                       std::function<void(const HttpResponsePtr&)>&& cb,
                                                                       const std::string& projectId) {
        if (req->method() == Get) {
            run_json(req, cb, true, [this, projectId](const AuthSession& s, const std::string& rid) {
                return service_.listCapabilityGaps(s.user_id, projectId, rid);
            });
        } else {
            run_json(req, cb, true, [this, req, projectId](const AuthSession& s, const std::string& rid) {
                enforce_origin(req);
                return service_.createCapabilityGap(s.user_id, projectId, parse_body(req), rid);
            }, 201);
        }
    }, {Get, Post});

    app.registerHandler("/api/v1/projects/{1}/capability-gaps/{2}", [this](const HttpRequestPtr& req,
                                                                           std::function<void(const HttpResponsePtr&)>&& cb,
                                                                           const std::string& projectId,
                                                                           const std::string& gapId) {
        run_json(req, cb, true, [this, req, projectId, gapId](const AuthSession& s, const std::string& rid) {
            enforce_origin(req);
            return service_.updateCapabilityGap(s.user_id, projectId, gapId, parse_body(req), rid);
        });
    }, {Patch});

    app.registerHandler("/api/v1/projects/{1}/capability-gaps/{2}/confirm", [this](const HttpRequestPtr& req,
                                                                                   std::function<void(const HttpResponsePtr&)>&& cb,
                                                                                   const std::string& projectId,
                                                                                   const std::string& gapId) {
        run_json(req, cb, true, [this, req, projectId, gapId](const AuthSession& s, const std::string& rid) {
            enforce_origin(req);
            return service_.confirmCapabilityGap(s.user_id, projectId, gapId, parse_body(req), rid);
        });
    }, {Post});

    app.registerHandler("/api/v1/projects/{1}/conversations", [this](const HttpRequestPtr& req,
                                                                   std::function<void(const HttpResponsePtr&)>&& cb,
                                                                   const std::string& projectId) {
        if (req->method() == Get) {
            run_json(req, cb, true, [this, projectId](const AuthSession& s, const std::string& rid) {
                return service_.listProjectConversations(s.user_id, projectId, rid);
            });
        } else {
            run_json(req, cb, true, [this, req, projectId](const AuthSession& s, const std::string& rid) {
                enforce_origin(req);
                return service_.createProjectConversation(s.user_id, projectId, parse_body(req), rid);
            }, 201);
        }
    }, {Get, Post});

    app.registerHandler("/api/v1/conversations", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb) {
        if (req->method() == Get) {
            run_json(req, cb, true, [this](const AuthSession& s, const std::string& rid) { return service_.listConversations(s.user_id, rid); });
        } else {
            run_json(req, cb, true, [this, req](const AuthSession& s, const std::string& rid) {
                enforce_origin(req); return service_.createConversation(s.user_id, parse_body(req), rid);
            }, 201);
        }
    }, {Get, Post});

    app.registerHandler("/api/v1/projects/{1}/room-invitations",
        [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& id) {
            run_json(req, cb, true, [this, req, id](const AuthSession& s, const std::string& rid) {
                if (req->method() == Get) return service_.listRoomInvitations(s.user_id, id, rid);
                enforce_origin(req);
                return service_.redeemRoomInvitationCode(s.user_id, id, parse_body(req), rid);
            });
        }, {Get, Post});
    app.registerHandler("/api/v1/conversations/{1}/runs",
        [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& id) {
            run_json(req, cb, true, [this, req, id](const AuthSession& s, const std::string& rid) {
                enforce_origin(req);
                const auto body = parse_body(req);
                const auto header = idempotency_key(req);
                if (!header.empty() && header != json_string(body, "client_request_id"))
                    throw ServiceError(400, "VALIDATION_FAILED", "Idempotency-Key must match client_request_id");
                return service_.startRoomRun(s.user_id, id, body, rid);
            }, 202);
        }, {Post});
    app.registerHandler("/api/v1/projects/{1}/room-plugins",
        [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& id) {
            run_json(req, cb, true, [this, id](const AuthSession& s, const std::string& rid) {
                return service_.listRoomPlugins(s.user_id, id, rid);
            });
        }, {Get});
    app.registerHandler("/api/v1/projects/{1}/room-plugins/{2}",
        [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb,
               const std::string& id, const std::string& plugin) {
            run_json(req, cb, true, [this, req, id, plugin](const AuthSession& s, const std::string& rid) {
                enforce_origin(req);
                return service_.updateRoomPlugin(s.user_id, id, plugin, parse_body(req), rid);
            });
        }, {Post});
    app.registerHandler("/api/v1/conversations/{1}/workspace",
        [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& id) {
            run_json(req, cb, true, [this, req, id](const AuthSession& s, const std::string& rid) {
                if (req->method() == Get)
                    return service_.getRoomWorkspace(s.user_id, id, rid, req->getParameter("reminders") == "1");
                enforce_origin(req);
                return service_.updateRoomWorkspace(s.user_id, id, parse_body(req), rid);
            });
        }, {Get, Post});

    app.registerHandler("/api/v1/conversations/{1}/chat", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& id) {
        run_json(req, cb, true, [this, req, id](const AuthSession& s, const std::string& rid) {
            enforce_origin(req);
            auto body = parse_body(req);
            const auto key = idempotency_key(req);
            if (!key.empty() && key != json_string(body, "client_request_id"))
                throw ServiceError(400, "VALIDATION_FAILED", "Idempotency-Key must match client_request_id");
            return service_.postRoomChat(s.user_id, id, body, rid);
        }, 202);
    }, {Post});

    app.registerHandler("/api/v1/conversations/{1}/messages", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& conversationId) {
        const std::string conversation_id = conversationId;
        if (req->method() == Get) {
            run_json(req, cb, true, [this, req, conversation_id](const AuthSession& s, const std::string& rid) {
                const long long after = integer_query_param(req, "after_seq", 0, 0, std::numeric_limits<long long>::max());
                const int limit = static_cast<int>(integer_query_param(req, "limit", 100, 1, 200));
                return service_.listMessages(s.user_id, conversation_id, after, limit, rid);
            });
        } else {
            run_json(req, cb, true, [this, req, conversation_id](const AuthSession& s, const std::string& rid) {
                enforce_origin(req);
                const std::string header_client_id = idempotency_key(req);
                auto body = parse_body(req);
                const std::string body_client_id = json_string(body, "client_request_id");
                if (body_client_id.empty())
                    throw ServiceError(400, "VALIDATION_FAILED", "client_request_id is required");
                if (body_client_id.size() < 8 || body_client_id.size() > 100)
                    throw ServiceError(400, "VALIDATION_FAILED", "client_request_id must be 8-100 characters");
                if (!header_client_id.empty() && header_client_id != body_client_id)
                    throw ServiceError(400, "VALIDATION_FAILED", "Idempotency-Key must match client_request_id");
                return service_.sendMessage(s.user_id, conversation_id, body, body_client_id, rid);
            }, 202);
        }
    }, {Get, Post});

    // Both streams use the same transport. Only the registered route selects the authorization scope.
    auto streamUpdates = [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>& cb, std::optional<std::string> room) {
        const std::string rid = request_id_from(req->getParameter("request_id"));
        try {
            const std::string checked = required_request_id(req);
            auto session = authenticate(req);
            const auto key = room ? "conversation:" + *room : "candidate:" + session.user_id;
            auto readEvents = [this, room, user = session.user_id, checked](long long after) {
                return room ? service_.listConversationEvents(user, *room, after, checked)
                            : service_.candidateEvents(user, after);
            };
            long long cursor = 0;
            std::string last = req->getHeader("last-event-id");
            if (last.empty()) last = req->getParameter("after");
            if (last.empty()) {
                cursor = readEvents(std::numeric_limits<long long>::max())["cursor"].get<long long>();
            } else {
                try {
                    std::size_t used = 0;
                    cursor = std::stoll(last, &used);
                    if (!room && (used != last.size() || cursor < 0)) throw std::invalid_argument("cursor");
                } catch (...) {
                    if (!room) throw ServiceError(400,"VALIDATION_FAILED","invalid candidate cursor");
                    cursor = 0;
                }
                (void)readEvents(cursor);
            }
            auto state = std::make_shared<StreamState>();
            state->slot = reserveStream();
            state->cursor = cursor;
            auto response = HttpResponse::newAsyncStreamResponse(
                [this, state, key, readEvents, token = session.token,
                 session_key = "session:" + session.session_id](ResponseStreamPtr stream) {
                    state->stream = std::shared_ptr<ResponseStream>(stream.release());
                    auto* loop = drogon::app().getLoop();
                    loop->queueInLoop([this, state, key, readEvents, token, session_key, loop]() {
                        if (!state->stream->send("retry: 2000\n\n")) { state->slot.reset(); return; }
                        auto close = [this, state, key, session_key, loop]() {
                            if (state->closed) return;
                            state->closed = true;
                            notifications_->unsubscribe(key, state.get());
                            notifications_->unsubscribe(session_key, state.get());
                            if (state->timer) loop->invalidateTimer(state->timer);
                            state->stream->close();
                            state->slot.reset();
                        };
                        auto pump = [this, state, key, readEvents, close, token]() {
                            if (state->closed) return;
                            try {
                                (void)service_.authenticate(token, false);
                                std::size_t count;
                                do {
                                    auto result = readEvents(state->cursor);
                                    count = result["items"].size();
                                    for (const auto& event : result["items"]) {
                                        state->cursor = event["seq"].get<long long>();
                                        const std::string type = event["type"].get<std::string>();
                                        const std::string frame = "id: " + std::to_string(state->cursor) + "\nevent: " + type +
                                                                  "\ndata: " + event.dump() + "\n\n";
                                        if (!state->stream->send(frame)) { close(); return; }
                                    }
                                } while (count == 200);
                                auto now = std::chrono::steady_clock::now();
                                if (now - state->last_heartbeat >= std::chrono::seconds(15)) {
                                    state->last_heartbeat = now;
                                    if (!state->stream->send(": heartbeat " + std::to_string(std::time(nullptr)) + "\n\n")) close();
                                }
                            } catch (...) { close(); }
                        };
                        notifications_->subscribe(key, state.get(), pump);
                        notifications_->subscribe(session_key, state.get(), pump);
                        state->timer = loop->runEvery(15.0, pump);
                        pump();
                    });
                }, true);
            response->setStatusCode(k200OK);
            response->setContentTypeString("text/event-stream; charset=utf-8");
            response->addHeader("Cache-Control", "no-cache, no-transform");
            response->addHeader("X-Accel-Buffering", "no");
            response->addHeader("X-Request-ID", checked);
            cb(response);
        } catch (const ServiceError& e) { cb(error_response(e, rid)); }
        catch (...) { cb(internal_error(rid)); }
    };
    app.registerHandler("/api/v1/conversations/{1}/events", [streamUpdates](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& conversationId) {
        streamUpdates(req, cb, conversationId);
    }, {Get});
    app.registerHandler("/api/v1/candidate-inbox/events", [streamUpdates](const HttpRequestPtr& req,
        std::function<void(const HttpResponsePtr&)>&& cb) {
        streamUpdates(req, cb, std::nullopt);
    }, {Get});

    registerRunRoutes();
}


void Api::registerRunRoutes()
{
    auto& app = drogon::app();
    app.registerHandler("/api/v1/runs/{1}", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& runId) {
        const std::string run_id = runId;
        run_json(req, cb, true, [this, run_id](const AuthSession& s, const std::string& rid) {
            return service_.getRun(s.user_id, run_id, rid);
        });
    }, {Get});

    app.registerHandler("/api/v1/runs/{1}/cancel", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& runId) {
        const std::string run_id = runId;
        run_json(req, cb, true, [this, req, run_id](const AuthSession& s, const std::string& rid) {
            enforce_origin(req); return service_.cancelRun(s.user_id, run_id, rid);
        });
    }, {Post});

    app.registerHandler("/api/v1/runs/{1}/retry", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& runId) {
        const std::string run_id = runId;
        run_json(req, cb, true, [this, req, run_id](const AuthSession& s, const std::string& rid) {
            enforce_origin(req); return service_.retryRun(s.user_id, run_id, idempotency_key(req), rid);
        }, 202);
    }, {Post});

    app.registerHandler("/api/v1/runs/{1}/events", [this](const HttpRequestPtr& req, std::function<void(const HttpResponsePtr&)>&& cb, const std::string& eventRunId) {
        const std::string rid = request_id_from(req->getParameter("request_id"));
        try {
            const std::string checked = required_request_id(req);
            auto session = authenticate(req);
            long long cursor = 0;
            std::string last = req->getHeader("last-event-id");
            if (last.empty()) last = req->getParameter("after");
            try { cursor = last.empty() ? 0 : std::stoll(last); } catch (...) { cursor = 0; }
            (void)service_.listRunEvents(session.user_id, eventRunId, cursor, checked);
            const std::string run_id = eventRunId;
            const std::string user_id = session.user_id;
            auto state = std::make_shared<StreamState>();
            state->slot = reserveStream();
            state->cursor = cursor;
            auto response = HttpResponse::newAsyncStreamResponse(
                [this, state, user_id, run_id, checked, token = session.token,
                 session_key = "session:" + session.session_id](ResponseStreamPtr stream) {
                    const auto key = "run:" + run_id;
                    state->stream = std::shared_ptr<ResponseStream>(stream.release());
                    auto* loop = drogon::app().getLoop();
                    loop->queueInLoop([this, state, user_id, run_id, checked, token, key, session_key, loop]() {
                        if (!state->stream->send("retry: 2000\n\n")) { state->slot.reset(); return; }
                        auto close = [this, state, key, session_key, loop]() {
                            if (state->closed) return;
                            state->closed = true;
                            notifications_->unsubscribe(key, state.get());
                            notifications_->unsubscribe(session_key, state.get());
                            if (state->timer) loop->invalidateTimer(state->timer);
                            state->stream->close();
                            state->slot.reset();
                        };
                        auto pump = [this, state, user_id, run_id, checked, close, token]() {
                            if (state->closed) return;
                            try {
                                (void)service_.authenticate(token, false);
                                std::size_t count;
                                do {
                                    auto result = service_.listRunEvents(user_id, run_id, state->cursor, checked);
                                    bool terminal = false;
                                    count = result["items"].size();
                                    for (const auto& event : result["items"]) {
                                        state->cursor = event["seq"].get<long long>();
                                        const std::string type = event["type"].get<std::string>();
                                        const std::string frame = "id: " + std::to_string(state->cursor) + "\nevent: " + type +
                                                                  "\ndata: " + event.dump() + "\n\n";
                                        if (!state->stream->send(frame)) { close(); return; }
                                        if (type == "message.completed" || type == "run.failed" || type == "run.cancelled") terminal = true;
                                    }
                                    if (terminal) { close(); return; }
                                } while (count == 200);
                                auto now = std::chrono::steady_clock::now();
                                if (now - state->last_heartbeat >= std::chrono::seconds(15)) {
                                    state->last_heartbeat = now;
                                    if (!state->stream->send(": heartbeat " + std::to_string(std::time(nullptr)) + "\n\n")) close();
                                }
                            } catch (...) { close(); }
                        };
                        notifications_->subscribe(key, state.get(), pump);
                        notifications_->subscribe(session_key, state.get(), pump);
                        state->timer = loop->runEvery(15.0, pump);
                        pump();
                    });
                }, true);
            response->setStatusCode(k200OK);
            response->setContentTypeString("text/event-stream; charset=utf-8");
            response->addHeader("Cache-Control", "no-cache, no-transform");
            response->addHeader("X-Accel-Buffering", "no");
            response->addHeader("X-Request-ID", checked);
            cb(response);
        } catch (const ServiceError& e) { cb(error_response(e, rid)); }
        catch (...) { cb(internal_error(rid)); }
    }, {Get});
}
void runHttpServer(CoreService& service, const Config& config)
{
    auto& app = drogon::app();
    app.setThreadNum(4);
    app.setDocumentRoot(config.frontend_dir);
    app.addListener(config.http_host, config.http_port);
    app.registerPreSendingAdvice([](const HttpRequestPtr&, const HttpResponsePtr& response) {
        response->addHeader("X-Content-Type-Options", "nosniff");
        response->addHeader("Referrer-Policy", "no-referrer");
        response->addHeader("Permissions-Policy", "camera=(), microphone=(), geolocation=()");
        response->addHeader("Content-Security-Policy",
                            "default-src 'self'; connect-src 'self'; img-src 'self' data:; "
                            "script-src 'self'; style-src 'self'; base-uri 'none'; frame-ancestors 'none'");
    });
    Api api(service, config);
    api.registerRoutes();
    app.registerBeginningAdvice([&api, &service, age = config.review_reminder_age_seconds]() {
        api.startNotifications();
        drogon::app().getLoop()->runEvery(60.0, [&service]() {
            try { service.pruneRequestRates(); }
            catch (const std::exception&) { LOG_WARN << "Request rate cleanup failed"; }
        });
        drogon::app().getLoop()->runEvery(5.0, [&service, age]() {
            try { service.createReviewReminders(age); }
            catch (const std::exception& error) { LOG_WARN << "Review reminder check failed: " << error.what(); }
        });
    });
    LOG_INFO << "HTTP/SSE listening on " << config.http_host << ':' << config.http_port;
    app.run();
}

} // namespace ws
