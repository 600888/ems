#include <drogon/drogon.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <iostream>
#include <unordered_map>

#include "module_registry.h"
#include "web/modules/alarm/alarm_service.h"
#include "web/modules/device/application/device_service.h"
#include "web/modules/health/api/health_service.h"
#include "web/modules/identity/module.h"
#include "web/modules/runtime/runtime_service.h"
#include "web/modules/strategy/strategy_service.h"
#include "web/modules/wiring/document.h"
#include "web/modules/wiring/wiring_service.h"
#include "web/platform/crypto.h"
#include "web/platform/executor/bounded_executor.h"
#include "web_options.h"

namespace ems::web {
namespace {
using Callback = std::function<void(const drogon::HttpResponsePtr&)>;

struct Reply {
    Callback callback;
    std::atomic<bool> finished{false};
    std::atomic<bool> started{false};
    std::string trace;
    std::shared_ptr<HealthService> health;
    std::chrono::steady_clock::time_point accepted = std::chrono::steady_clock::now();

    void send(int status, const Json& body, const std::string& cookie = {}) {
        if (finished.exchange(true)) return;

        if (health)
            health->record(status, static_cast<std::uint64_t>(
                                       std::chrono::duration_cast<std::chrono::microseconds>(
                                           std::chrono::steady_clock::now() - accepted)
                                           .count()));

        auto response = drogon::HttpResponse::newHttpResponse();
        response->setStatusCode(static_cast<drogon::HttpStatusCode>(status));
        response->setContentTypeCode(drogon::CT_APPLICATION_JSON);
        // 响应体由 nlohmann 序列化，避免业务代码使用 JsonCpp 接口。
        response->setBody(body.dump());
        response->addHeader("Cache-Control", "no-store");
        response->addHeader("X-Request-ID", trace);
        response->addHeader("X-Content-Type-Options", "nosniff");
        if (status == 429 || status == 503) response->addHeader("Retry-After", "1");
        if (!cookie.empty()) response->addHeader("Set-Cookie", cookie);
        // 回复后立即释放框架回调；它可能持有请求对象，不能被期限定时器留到 I/O 退出之后。
        auto once = std::move(callback);
        once(response);
    }

    void error(const ApiError& error) {
        send(error.status, {{"error",
                             {{"code", error.code},
                              {"reason", error.reason},
                              {"message", error.reason},
                              {"effect", error.effect},
                              {"details", error.details}}},
                            {"meta", {{"request_id", trace}}}});
    }
};

struct State {
    WebOptions options;
    std::shared_ptr<SessionService> identity;
    std::unique_ptr<UserService> users;
    DeviceService device;
    AlarmService alarms;
    database::MySqlDatabaseContext strategy_db;
    RuntimeService runtime;
    BoundedExecutor business;
    BoundedExecutor imports;
    std::shared_ptr<HealthService> health = std::make_shared<HealthService>();

    State(const WebOptions& o, database::MySqlDatabaseContext database,
          std::shared_ptr<SessionService> sessions)
        : options(o),
          identity(sessions ? std::move(sessions)
                   : database.users
                       ? std::make_shared<SessionService>(std::make_shared<AuthorizationService>(
                             database, load_identity_key(o.identity_key_file)))
                       : std::make_shared<SessionService>(Json::array(), 1000, 3600)),
          device(database, o.workspace),
          alarms(database, o.timeseries_config, o.realtime_config),
          strategy_db(database),
          runtime(std::move(database), {o.realtime_config, o.realtime_scope_code,
                                        o.timeseries_config, o.command_endpoint}),
          business(o.workers, o.queue_size),
          imports(o.import_workers, o.import_queue_size) {
        if (identity->authorization())
            users = std::make_unique<UserService>(identity->authorization());
    }
};

Json session_json(const Session& session) {
    if (!session.data.is_null()) return session.data;
    return {{"subject_id", session.principal.subject_id},
            {"permissions", session.principal.permissions},
            {"station_ids", session.principal.station_ids},
            {"device_roots", session.principal.device_roots},
            {"csrf_token", session.csrf}};
}

void dispatch(const std::shared_ptr<State>& state, const drogon::HttpRequestPtr& request,
              Callback callback, bool post) {
    auto reply = std::make_shared<Reply>();
    reply->callback = std::move(callback);
    reply->trace = random_token();
    reply->health = state->health;
    const auto path = request->path();
    const bool station_upload =
        path == "/api/station-imports/create" || path == "/api/station-imports/inspect";
    const bool upload = path == "/api/point-imports/create" || station_upload;
    if (!upload && request->body().size() > 1024 * 1024) {
        reply->error(ApiError(413, "ResourceExhausted", "json_size"));
        return;
    }

    const auto budget =
        upload ? state->options.import_timeout_ms : state->options.request_timeout_ms;
    const auto context = core::make_call_context(std::chrono::milliseconds(budget), reply->trace);
    const auto action = path.substr(path.find_last_of('/') + 1);
    const bool write = action == "clear" || action == "create" || action == "update" ||
                       action == "delete" || action == "apply" || action == "batch-change" ||
                       action == "set-status" || action == "set-access" ||
                       action == "reset-password" || action == "unlock" || action == "revoke" ||
                       action == "complete" || action == "change-password" || action == "login" ||
                       action == "logout" || action == "logout-all" || action == "reauthenticate" ||
                       action == "activity" || action == "acknowledge" || action == "configure" ||
                       action == "control" || action == "intent";

    // 完成与期限竞争只回复一次；开始后的写超时不能宣称确定未保存。
    std::weak_ptr<Reply> weak_reply = reply;

    drogon::app().getLoop()->runAfter(static_cast<double>(budget) / 1000, [weak_reply, write] {
        auto reply = weak_reply.lock();
        if (!reply) return;

        reply->error(ApiError(
            504, "DeadlineExceeded", "deadline_exceeded",
            write && reply->started ? "Unknown" : (write ? "NotApplied" : "NotApplicable")));
    });

    auto task = [state, request, reply, post, path, upload, station_upload, context] {
        if (reply->finished || core::has_expired(context)) return;

        reply->started = true;
        IdentityCall identity_call{context, request->peerAddr().toIp(),
                                   request->getHeader("user-agent")};
        for (auto& c : identity_call.user_agent)
            if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126) c = '?';

        if (identity_call.user_agent.size() > 256) identity_call.user_agent.resize(256);
        std::string actor_id;
        const auto cookie_name =
            state->options.secure_cookie ? "__Host-ems_session" : "ems_session";
        const auto clear_cookie = std::string(cookie_name) +
                                  "=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict" +
                                  (state->options.secure_cookie ? "; Secure" : "");
        try {
            if (!request->query().empty())
                throw ApiError(400, "InvalidArgument", "url_parameters_not_allowed");
            if (!post && !request->body().empty())
                throw ApiError(400, "InvalidArgument", "get_body_not_allowed");

            if (post) {
                const auto& origin = request->getHeader("origin");
                const auto& origins = state->options.allowed_origins;
                if (origin != state->options.allowed_origin &&
                    std::find(origins.begin(), origins.end(), origin) == origins.end())
                    throw ApiError(403, "PermissionDenied", "origin_not_allowed");
            }

            Json body = Json::object();
            Upload file;

            if (upload) {
                drogon::MultiPartParser parser;
                if (parser.parse(request) != 0)
                    throw ApiError(400, "InvalidArgument", "invalid_multipart");

                const auto& parameters = parser.getParameters();
                if (parameters.size() != 1 || !parameters.count("metadata") ||
                    parameters.at("metadata").size() > 64 * 1024 || parser.getFiles().size() != 1)
                    throw ApiError(400, "InvalidArgument", "multipart_file_and_metadata_required");

                const auto& part = parser.getFiles().front();
                if (part.getItemName() != "file" ||
                    part.fileLength() > (station_upload ? 64 * 1024 * 1024 : 20 * 1024 * 1024))
                    throw ApiError(413, "ResourceExhausted", "upload_size");

                body = Json::parse(parameters.at("metadata"));
                file.filename = part.getFileName();
                file.bytes = std::string(part.fileContent());
            } else if (post) {
                if (request->getHeader("content-type").rfind("application/json", 0) != 0)
                    throw ApiError(400, "InvalidArgument", "json_content_type_required");
                if (request->body().size() > 1024 * 1024)
                    throw ApiError(413, "ResourceExhausted", "json_size");

                body = path.rfind("/api/wiring/", 0) == 0
                           ? parse_wiring(request->body())
                           : Json::parse(request->body().begin(), request->body().end());
            }

            if (!body.is_object()) throw ApiError(400, "InvalidArgument", "object_required");

            if (path == "/health/live") {
                reply->send(200,
                            {{"data", {{"live", true}}}, {"meta", {{"request_id", reply->trace}}}});
                return;
            }

            if (path == "/health/ready") {
                if (!state->health->ready()) throw ApiError(503, "NotReady", "process_not_ready");

                state->device.check_schema(context);

                if (state->identity->authorization())
                    state->identity->authorization()->check_schema(context);

                reply->send(
                    200, {{"data", {{"ready", true}}}, {"meta", {{"request_id", reply->trace}}}});
                return;
            }

            if (path == "/api/auth/login") {
                auto login = state->identity->login(body, identity_call);
                auto cookie = std::string(cookie_name) + "=" + login.first +
                              "; Path=/; HttpOnly; SameSite=Strict" +
                              (state->options.secure_cookie ? "; Secure" : "");
                reply->send(200,
                            {{"data", session_json(login.second)},
                             {"meta", {{"request_id", reply->trace}}}},
                            cookie);
                return;
            }

            if (path == "/api/auth/login-options") {
                if (!state->identity->authorization())
                    throw ApiError(503, "NotReady", "identity_unavailable");

                auto data = state->identity->execute(path, "", body, identity_call);
                reply->send(200, {{"data", data}, {"meta", {{"request_id", reply->trace}}}});
                return;
            }

            auto token = request->getCookie(cookie_name);
            Session session;
            try {
                session = state->identity->get(token, identity_call);
            } catch (const ApiError& error) {
                if (error.status != 401 || path != "/api/auth/logout") throw;

                fields(body, {});
                state->identity->logout(token, identity_call);
                reply->send(
                    200,
                    {{"data", {{"logged_out", true}}}, {"meta", {{"request_id", reply->trace}}}},
                    clear_cookie);
                return;
            }

            actor_id = session.principal.subject_id;
            if (post && !secure_equal(request->getHeader("x-csrf-token"), session.csrf))
                throw ApiError(403, "PermissionDenied", "csrf_mismatch");

            if (path == "/api/auth/session") {
                reply->send(200, {{"data", session_json(session)},
                                  {"meta", {{"request_id", reply->trace}}}});
                return;
            }

            if (path == "/api/auth/logout" && !state->users) {
                fields(body, {});
                state->identity->logout(token, identity_call);
                reply->send(
                    200,
                    {{"data", {{"logged_out", true}}}, {"meta", {{"request_id", reply->trace}}}},
                    clear_cookie);
                return;
            }

            if (state->users &&
                (path.rfind("/api/auth/", 0) == 0 || path.rfind("/api/users/", 0) == 0 ||
                 path.rfind("/api/profile/", 0) == 0)) {
                Json data;
                if (path.rfind("/api/auth/", 0) == 0 || path == "/api/profile/change-password")
                    data = state->identity->execute(path, token, body, identity_call);
                else
                    data = state->users->execute(path, token, body, identity_call);

                bool clear = data.value("logged_out", false) ||
                             data.value("reauthentication_required", false);
                reply->send(path == "/api/users/create" ? 201 : 200,
                            {{"data", data}, {"meta", {{"request_id", reply->trace}}}},
                            clear ? clear_cookie : "");
                return;
            }

            if (!session.principal.session_id.empty() && session.principal.kind != "full")
                throw ApiError(403, "PermissionDenied", "password_change_required");

            if (path == "/api/system/metrics") {
                session.principal.require("system.read");
                reply->send(200, {{"data", state->health->metrics()},
                                  {"meta", {{"request_id", reply->trace}}}});
                return;
            }

            if (!state->health->ready()) throw ApiError(503, "NotReady", "process_not_ready");

            const bool runtime_route =
                path.rfind("/api/monitor/", 0) == 0 || path.rfind("/api/history/", 0) == 0 ||
                path.rfind("/api/audit/", 0) == 0 || path.rfind("/api/commands/", 0) == 0;
            const bool wiring = path.rfind("/api/wiring/", 0) == 0;
            if (wiring && !state->identity->authorization())
                throw ApiError(503, "NotReady", "identity_unavailable");

            auto result =
                wiring ? execute_wiring(*state->identity->authorization(), path, body,
                                        session.principal, context)
                : path.rfind("/api/strategy/", 0) == 0
                    ? execute_strategy(state->strategy_db, path, body, session.principal, context)
                : path.rfind("/api/alarms/", 0) == 0
                    ? state->alarms.execute(path, body, session.principal, context)
                : runtime_route
                    ? state->runtime.execute(path, body, session.principal, context)
                    : state->device.execute(path, body, session.principal, context, file);
            result.meta["request_id"] = reply->trace;
            reply->send(result.status, {{"data", result.data}, {"meta", result.meta}});
        } catch (const ApiError& error) {
            if (state->identity->authorization() && !actor_id.empty() &&
                (error.status == 403 || error.status == 409 || error.status == 422)) {
                try {
                    auto a = state->identity->authorization();
                    auto tx = take(a->db.database->begin(context));
                    a->audit(*tx, identity_call, actor_id, "", "request.denied", "failure",
                             error.reason, {{"route", path}});
                    take(tx->commit(context));
                } catch (const ApiError& audit_error) {
                    reply->error(audit_error);
                    return;
                } catch (...) {
                    reply->error(ApiError(503, "Unavailable", "audit_unavailable"));
                    return;
                }
            }

            if (error.status == 503 && error.reason == "database_operation_failed" &&
                (path.rfind("/api/users/", 0) == 0 || path.rfind("/api/profile/", 0) == 0 ||
                 path.rfind("/api/auth/", 0) == 0))
                reply->error(ApiError(503, "Unavailable", "identity_unavailable", error.effect));
            else
                reply->error(error);
        } catch (const Json::exception&) {
            reply->error(ApiError(400, "InvalidArgument", "invalid_json_or_field_type"));
        } catch (const std::exception&) {
            LOG_ERROR << "ems-web request failed, request_id=" << reply->trace;
            reply->error(
                ApiError(500, "Internal", "request_failed", post ? "Unknown" : "NotApplicable"));
        }
    };

    auto& executor = upload ? state->imports : state->business;
    if (!executor.submit(std::move(task)))
        reply->error(ApiError(503, "ResourceExhausted", "queue_full"));
}
}  // namespace

int run_web(const WebOptions& options) {
    auto mysql = take(database::load_mysql_options(options.database_config));
    mysql.require_configuration_schema = false;
    auto database = take(
        database::connect_mysql_database(mysql, core::make_call_context(std::chrono::seconds(15))));
    return run_web_with_database(options, std::move(database));
}

int run_web_with_database(const WebOptions& options, database::MySqlDatabaseContext database,
                          std::shared_ptr<SessionService> identity) {
    auto state = std::make_shared<State>(options, std::move(database), std::move(identity));
    state->device.check_schema(core::make_call_context(std::chrono::seconds(15)));

    if (state->identity->authorization())
        state->identity->authorization()->check_schema(
            core::make_call_context(std::chrono::seconds(15)));

    std::filesystem::create_directories(std::filesystem::u8path(options.workspace));

    auto& app = drogon::app();

    app.addListener(options.host, options.port)
        .setThreadNum(options.io_threads)
        .setClientMaxBodySize(65 * 1024 * 1024)
        .setClientMaxMemoryBodySize(65 * 1024 * 1024)
        .setUploadPath(options.workspace);

    if (!options.document_root.empty()) app.setDocumentRoot(options.document_root);

    // 在路由前统一拒绝多余方法；未匹配 API 始终返回 JSON 404。
    app.registerPreRoutingAdvice([](const drogon::HttpRequestPtr& request,
                                    drogon::AdviceCallback&& reject,
                                    drogon::AdviceChainCallback&& next) {
        bool mismatch = request->method() != drogon::Get && request->method() != drogon::Post;
        auto routes = device_routes();
        const auto& identity = identity_routes();
        routes.insert(routes.end(), identity.begin(), identity.end());
        routes.insert(
            routes.end(),
            {{"/api/system/metrics", false}, {"/health/live", false}, {"/health/ready", false}});

        for (const auto& route : routes) {
            if (request->path() == route.path && (request->method() == drogon::Post) != route.post)
                mismatch = true;
        }

        if (mismatch) {
            auto reply = std::make_shared<Reply>();
            reply->callback = std::move(reject);
            reply->trace = random_token();
            reply->error(ApiError(405, "Unsupported", "method_not_allowed"));
            return;
        }

        next();
    });

    auto routes = device_routes();
    const auto& identity_routes_list = identity_routes();
    routes.insert(routes.end(), identity_routes_list.begin(), identity_routes_list.end());

    for (const auto& route : routes) {
        app.registerHandler(
            route.path,
            [state, post = route.post](const drogon::HttpRequestPtr& request, Callback&& callback) {
                dispatch(state, request, std::move(callback), post);
            },
            {route.post ? drogon::Post : drogon::Get});
    }

    for (const auto& route : std::vector<Route>{
             {"/api/system/metrics", false}, {"/health/live", false}, {"/health/ready", false}}) {
        app.registerHandler(
            route.path,
            [state, post = route.post](const drogon::HttpRequestPtr& request, Callback&& callback) {
                dispatch(state, request, std::move(callback), post);
            },
            {route.post ? drogon::Post : drogon::Get});
    }

    app.setDefaultHandler([state](const drogon::HttpRequestPtr& request, Callback&& callback) {
        const auto& path = request->path();
        const bool page = path == "/" || path == "/profile" || path == "/forbidden" ||
                          path == "/alarms" || path == "/history" || path == "/login" ||
                          path.rfind("/login/", 0) == 0 || path.rfind("/admin/", 0) == 0 ||
                          path.rfind("/monitor/", 0) == 0;
        const auto index = std::filesystem::u8path(state->options.document_root) / "index.html";
        if (page && request->method() == drogon::Get && !state->options.document_root.empty() &&
            request->getHeader("accept").find("text/html") != std::string::npos &&
            std::filesystem::is_regular_file(index)) {
            callback(drogon::HttpResponse::newFileResponse(index.u8string()));
            return;
        }

        auto reply = std::make_shared<Reply>();
        reply->callback = std::move(callback);
        reply->trace = random_token();
        reply->error(ApiError(404, "NotFound", "route_not_found", "NotApplicable"));
    });

    auto closing = std::make_shared<std::atomic<bool>>(false);

    auto shutdown = [state, closing] {
        if (closing->exchange(true)) return;

        LOG_INFO << "ems-web stopping";
        state->health->set_ready(false);
        state->business.stop();
        state->imports.stop();

        // 保留 I/O 循环直到工作任务释放请求和事务，不从信号线程销毁在途连接。
        drogon::app().getLoop()->runEvery(0.05, [state] {
            if (state->business.idle() && state->imports.idle()) drogon::app().quit();
        });
    };

    app.setTermSignalHandler(shutdown).setIntSignalHandler(shutdown);
    state->health->set_ready(true);
    app.registerBeginningAdvice([host = options.host, port = options.port] {
        LOG_INFO << "ems-web ready, listen=" << host << ':' << port;
    });

    if (state->users)
        app.registerBeginningAdvice([state] {
            drogon::app().getLoop()->runEvery(60, [state] {
                state->business.submit([state] {
                    try {
                        state->users->maintain(
                            {core::make_call_context(std::chrono::seconds(5)), "", ""},
                            state->options.audit_retention_days);
                    } catch (...) {
                        LOG_WARN << "identity retention batch failed";
                    }
                });
            });
        });

    app.run();
    state->health->set_ready(false);
    state->business.stop();
    state->imports.stop();
    state->business.wait();
    state->imports.wait();
    return 0;
}
}  // namespace ems::web
