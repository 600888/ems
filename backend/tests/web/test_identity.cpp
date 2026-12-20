#include <drogon/drogon.h>
#include <gtest/gtest.h>
#include <sqlite3.h>
#ifdef EMS_TEST_SHM
#include <common/core/time.h>
#include <rtdb/client/point_client.h>
#include <rtdb/model/configuration_catalog.h>
#endif

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <ormpp/sqlite.hpp>

#include "common/db/alarm/orm_alarm_repository.h"
#include "common/db/configuration/orm_device_management_store.h"
#include "common/db/identity/user_repository.h"
#include "common/db/runtime/transaction_database.h"
#include "common/db/strategy.h"
#include "common/db/wiring.h"
#include "scd/alarm_archiver.h"
#include "stgy/runner.h"
#include "web/app/web_options.h"
#include "web/modules/alarm/alarm_service.h"
#include "web/modules/device/application/device_service.h"
#include "web/modules/identity/api/identity_codec.h"
#include "web/modules/identity/module.h"
#include "web/modules/strategy/strategy_service.h"
#include "web/modules/wiring/document.h"
#include "web/modules/wiring/wiring_service.h"
#include "web/platform/crypto.h"
#include "web/platform/host_credentials.h"

namespace ems::web {
namespace {
using namespace database;

class IdentityConnection final : public detail::Connection {
   public:
    ormpp::sqlite orm;
    std::unique_ptr<std::unique_lock<std::mutex>> browser_lease;

    core::Status prepare(const core::CallContext& ctx) {
        return core::has_expired(ctx)
                   ? core::Status{core::make_error(core::ErrorCode::DeadlineExceeded,
                                                   core::WriteEffect::NotApplied)}
                   : core::ok_status();
    }

    core::Status status(bool ok) {
        return ok ? core::ok_status()
                  : core::Status{
                        core::make_error(core::ErrorCode::Internal, core::WriteEffect::NotApplied)};
    }

    core::Status begin(const core::CallContext&) override { return status(orm.begin()); }

    core::Status commit(const core::CallContext&) override { return status(orm.commit()); }

    core::Status rollback(const core::CallContext&) override { return status(orm.rollback()); }
};

std::string file_text(const std::string& path) {
    std::ifstream input(std::filesystem::u8path(path));
    return {(std::istreambuf_iterator<char>(input)), {}};
}

class PersistentIdentity : public testing::Test {
   protected:
    std::filesystem::path dir;
    MySqlDatabaseContext db;
    std::shared_ptr<detail::TransactionDatabase> runtime;
    std::shared_ptr<AuthorizationService> auth;
    std::unique_ptr<SessionService> sessions;
    std::unique_ptr<UserService> users;
    std::string admin_token, admin_id;
    const std::string initial = "InitialSafe!2026", permanent = "ChangedSafe!2026";

    IdentityCall call() {
        return {core::make_call_context(std::chrono::seconds(30), random_token()), "127.0.0.1",
                "Chrome/120 Windows"};
    }

    void sql(const std::string& command) {
        sqlite3* native = nullptr;
        ASSERT_EQ(sqlite3_open((dir / "ems.db").u8string().c_str(), &native), SQLITE_OK);
        std::string attach = "ATTACH DATABASE '" + (dir / "web.db").generic_u8string() +
                             "' AS ems_web; PRAGMA foreign_keys=ON;";
        char* error = nullptr;
        ASSERT_EQ(sqlite3_exec(native, (attach + command).c_str(), nullptr, nullptr, &error),
                  SQLITE_OK)
            << (error ? error : "");
        sqlite3_free(error);
        sqlite3_close(native);
    }

    void SetUp() override {
        dir = std::filesystem::temp_directory_path() / random_token();
        std::filesystem::create_directories(dir);
        sql(file_text(EMS_WEB_SCHEMA_FILE) + file_text(EMS_IDENTITY_SCHEMA_FILE));
        auto file = (dir / "ems.db").u8string(), web = (dir / "web.db").generic_u8string();
        // SQLite 浏览器夹具串行借用连接，避免模拟 MySQL 行锁时发生快照升级冲突。
        auto browser_gate =
            std::getenv("EMS_WEB_BROWSER_VERIFY") ? std::make_shared<std::mutex>() : nullptr;

        runtime = std::make_shared<detail::TransactionDatabase>(
            detail::TransactionOptions{},
            [file, web,
             browser_gate](const core::CallContext&) -> core::Result<detail::ConnectionLease> {
                auto c = std::make_shared<IdentityConnection>();
                if (browser_gate)
                    c->browser_lease =
                        std::make_unique<std::unique_lock<std::mutex>>(*browser_gate);

                if (!c->orm.connect("", "", "", file, {}, {}))
                    return core::make_error(core::ErrorCode::Unavailable,
                                            core::WriteEffect::NotApplied);
                if (!c->orm.execute("ATTACH DATABASE '" + web + "' AS ems_web") ||
                    !c->orm.execute("PRAGMA foreign_keys=ON"))
                    return core::make_error(core::ErrorCode::Internal,
                                            core::WriteEffect::NotApplied);

                c->orm.set_enable_transaction(false);
                return detail::ConnectionLease{c, [](std::shared_ptr<detail::Connection>, bool) {}};
            });

        auto acquire = [runtime = runtime](
                           ITransaction& tx,
                           const core::CallContext& ctx) -> core::Result<IdentityConnection*> {
            auto c = runtime->connection(tx, ctx);
            if (!core::is_ok(c)) return core::error_of(c);

            return static_cast<IdentityConnection*>(core::value_of(c));
        };

        auto invalidate = [runtime = runtime](ITransaction& tx) { runtime->invalidate(tx); };

        auto failure = [](IdentityConnection&) {
            return core::make_error(core::ErrorCode::Unavailable, core::WriteEffect::NotApplied);
        };

        auto repository = std::make_shared<detail::OrmIdentityRepository<IdentityConnection>>(
            acquire, invalidate, failure, false);
        db.database = runtime;
        db.users = repository;
        db.strategy = std::make_shared<detail::OrmStrategyRepository<IdentityConnection>>(
            acquire, invalidate, failure, false);
        db.wiring = std::make_shared<detail::OrmWiringRepository<IdentityConnection>>(
            acquire, invalidate, failure, false);
        db.audit = repository;
        db.alarms = std::make_shared<detail::OrmAlarmRepository<IdentityConnection>>(
            acquire, invalidate, failure, repository, false);
        db.device_management =
            std::make_shared<detail::OrmDeviceManagementStore<IdentityConnection>>(
                acquire, invalidate, failure, false);
        db.device_config = std::make_shared<detail::OrmDeviceConfigRepository<IdentityConnection>>(
            acquire, invalidate, failure);

        {
            auto ctx = call().context;
            auto tx = take(db.database->begin(ctx));
            for (const auto& id : {"station-main", "unit-a", "unit-b", "device-a", "device-b"}) {
                CfgDeviceRow node;
                node.device_id = id;
                node.code = id;
                node.name = id;
                node.node_kind = std::string(id).rfind("station", 0) == 0 ? "station"
                                 : std::string(id).rfind("unit", 0) == 0  ? "unit"
                                                                          : "device";
                node.parent_device_id = node.node_kind == "station"     ? ""
                                        : node.node_kind == "unit"      ? "station-main"
                                        : std::string(id) == "device-a" ? "unit-a"
                                                                        : "unit-b";
                node.path = "/" + node.device_id;
                node.timezone = "Asia/Shanghai";
                node.config_revision = 1;
                take(db.device_management->put(*tx, node, ctx));
            }

            take(tx->commit(ctx));
        }

        auth = std::make_shared<AuthorizationService>(db, std::string(32, 'k'));
        sessions = std::make_unique<SessionService>(auth);
        users = std::make_unique<UserService>(auth);
        auth->check_schema(call().context);
        auto admin = users->provision("supervisor", "管理员", initial, false, call());
        admin_id = admin.at("user_id");
        auto first = sessions->login({{"username", "supervisor"}, {"password", initial}}, call());
        sessions->execute("/api/auth/password/complete", first.first,
                          {{"old_password", initial}, {"new_password", permanent}}, call());
        admin_token =
            sessions->login({{"username", "supervisor"}, {"password", permanent}}, call()).first;
    }

    void TearDown() override {
        users.reset();
        sessions.reset();
        auth.reset();
        db = {};
        runtime.reset();
        std::error_code error;
        std::filesystem::remove_all(dir, error);
    }

    Json execute(const std::string& route, const Json& body = Json::object(),
                 const std::string& token = "") {
        return users->execute(route, token.empty() ? admin_token : token,
                              body.is_null() ? Json::object() : body, call());
    }

    Json create(const std::string& name = "observer1", const std::string& role = "observer",
                const std::string& status = "disabled") {
        return execute("/api/users/create", {{"username", name},
                                             {"display_name", "测试用户"},
                                             {"temporary_password", initial},
                                             {"role_code", role},
                                             {"status", status},
                                             {"scope_mode", "selected"},
                                             {"scopes", Json::array()}});
    }

    Json detail(const Json& user) {
        return execute("/api/users/detail", {{"user_id", user.at("user_id")}});
    }

    Json change(const std::string& action, const Json& user, Json extra = Json::object()) {
        extra["user_id"] = user.at("user_id");
        extra["expected_edit_token"] = user.at("edit_token");
        return execute("/api/users/" + action, extra);
    }

    std::string login_user(const std::string& name) {
        auto first = sessions->login({{"username", name}, {"password", initial}}, call());
        sessions->execute("/api/auth/password/complete", first.first,
                          {{"old_password", initial}, {"new_password", permanent}}, call());
        return sessions->login({{"username", name}, {"password", permanent}}, call()).first;
    }

    template <class F>
    void error(F fn, int status, const std::string& reason) {
        try {
            fn();
            FAIL() << "expected rejection";
        } catch (const ApiError& e) {
            EXPECT_EQ(e.status, status);
            EXPECT_EQ(e.reason, reason);
        }
    }
};

class WiringTest : public PersistentIdentity {
   protected:
    Json body = Json::parse(R"({
    "expected_config_revision":"1",
    "document":{"id":"85ae49c4-3a3d-4a6c-9ad1-c2c9004bff8f","name":"站内图",
    "nodes":[
    {"id":"bus","kind":"母线","x":300,"y":400,"w":496,"h":6,"name":"母线","label":"10kV","tone":"accent",
    "bindings":{"电压":{"device":"device-a","point":"voltage","type":"yc"}}},
    {"id":"QF","kind":"断路器","x":310,"y":480,"w":48,"h":64,"name":"开关","label":"QF","tone":"ok",
    "bindings":{"状态":{"device":"device-b","point":"switch","type":"yx"}},"invert":true,"closedColor":"danger","openColor":"ok"}],
    "wires":[{"id":"w1","from":"bus","to":"QF","tone":"accent","tap":0.25}]}})");
    Json key = {{"drawing_id", body.at("document").at("id")}};

    void SetUp() override {
        PersistentIdentity::SetUp();
        sql("INSERT INTO cfg_point_yc(point_id,owner_device_id,unit,enabled) "
            "VALUES('voltage','device-a','V',1);"
            "INSERT INTO cfg_point_yx(point_id,owner_device_id,unit,enabled) "
            "VALUES('switch','device-b','',1);");
    }

    DeviceResult run(const std::string& action, const Json& request,
                     const std::string& token = "") {
        auto actor = sessions->get(token.empty() ? admin_token : token, call()).principal;
        return execute_wiring(*auth, "/api/wiring/" + action, request, actor, call().context);
    }
};

TEST_F(WiringTest, RoundTripConflictDeleteAndNoEngineeringChange) {
    EXPECT_TRUE(run("validate", body).data.at("valid").get<bool>());
    auto created = run("save", body);
    ASSERT_EQ(created.status, 201);
    EXPECT_EQ(created.meta.at("config_revision"), "1");
    auto original = run("detail", key).data;
    EXPECT_EQ(original.at("document"), body.at("document"));
    EXPECT_EQ(original.at("edit_token"), created.data.at("edit_token"));
    auto page = run("list", Json::object()).data;
    EXPECT_EQ(page.at("total"), 1);
    EXPECT_FALSE(page.at("items").front().contains("document"));
    error([&] { run("save", body); }, 409, "wiring_id_conflict");
    auto copy = body;
    copy["document"]["id"] = "c80d66a1-22aa-442a-a123-c1a014231707";
    error([&] { run("save", copy); }, 409, "wiring_name_conflict");
    body["expected_edit_token"] = original.at("edit_token");
    body["document"]["name"] = "  站内图改名 ";
    auto updated = run("save", body);
    EXPECT_EQ(updated.data.at("document").at("name"), "站内图改名");
    EXPECT_EQ(updated.meta.at("config_revision"), "1");
    error([&] { run("save", body); }, 409, "edit_conflict");
    EXPECT_EQ(run("detail", key).data.at("edit_token"), updated.data.at("edit_token"));
    key["expected_edit_token"] = updated.data.at("edit_token");
    EXPECT_EQ(run("delete", key).meta.at("config_revision"), "1");
    error([&] { run("save", body); }, 404, "wiring_not_found");
}

TEST_F(WiringTest, LargeUnicodeDocumentSurvivesReadAndUpdate) {
    auto& nodes = body["document"]["nodes"];
    auto item = nodes.front();
    item["name"] = "储能单元母线电压测量";

    for (int i = 2; i < 1000; ++i) {
        item["id"] = "bus" + std::to_string(i);
        nodes.push_back(item);
    }

    ASSERT_GT(body.dump().size(), 65536u);
    auto created = run("save", body);
    auto fetched = run("detail", key);
    EXPECT_EQ(fetched.data.at("document"), body.at("document"));
    EXPECT_EQ(fetched.data.at("edit_token"), created.data.at("edit_token"));
    body["expected_edit_token"] = fetched.data.at("edit_token");
    nodes.back()["label"] = "末端";
    EXPECT_EQ(run("save", body).status, 200);
    EXPECT_EQ(run("detail", key).data.at("document"), body.at("document"));
    nodes.push_back(item);
    error([&] { run("save", body); }, 422, "wiring_invalid");
}

TEST_F(WiringTest, ScopeAndWritePermission) {
    run("save", body);
    auto user = create("observer1", "observer", "enabled");

    auto grant = [&](Json root) {
        change("set-access", detail(user),
               {{"role_code", "observer"},
                {"scope_mode", "selected"},
                {"scopes",
                 Json::array({{{"station_id", "station-main"}, {"device_root_id", root}}})}});
    };

    grant(nullptr);
    auto token = login_user("observer1");
    auto view = run("detail", key, token);
    EXPECT_FALSE(view.data.at("can_edit").get<bool>());
    EXPECT_TRUE(view.data.at("edit_token").is_null());
    error([&] { run("save", body, token); }, 403, "permission_denied");
    grant("unit-a");
    token = sessions->login({{"username", "observer1"}, {"password", permanent}}, call()).first;
    error([&] { run("list", Json::object(), token); }, 404, "device_not_found");
    error([&] { run("detail", key, token); }, 404, "device_not_found");
}

TEST_F(WiringTest, ValidationAndRecheck) {
    EXPECT_THROW(parse_wiring(R"({"document":{"id":"a","id":"b"}})"), ApiError);
    auto invalid = body;
    auto& doc = invalid["document"];
    doc["nodes"][0]["x"] = -1;
    doc["nodes"][1]["tone"] = "red";
    doc["nodes"][1]["bindings"]["状态"]["type"] = "yk";
    doc["wires"][0]["tap"] = 1;
    doc["wires"][0]["id"] = "QF";
    doc["wires"][0]["to"] = "missing";
    EXPECT_GE(run("validate", invalid).data.at("issues").size(), 6u);
    error([&] { run("save", invalid); }, 422, "wiring_invalid");
    doc["demo"] = true;
    error([&] { run("save", invalid); }, 400, "unknown_field");
    run("save", body);
    sql("UPDATE cfg_point_yc SET unit='Hz';UPDATE cfg_point_yx SET owner_device_id='device-a';"
        "UPDATE cfg_device SET config_revision=2 WHERE node_kind='station';");
    auto read = run("detail", key).data;
    ASSERT_EQ(read.at("issues").size(), 2u);
    EXPECT_EQ(read.at("issues").back().at("path"), "/nodes/1/bindings/状态/point");
    body["expected_edit_token"] = read.at("edit_token");
    error([&] { run("save", body); }, 409, "config_revision_mismatch");
    body["expected_config_revision"] = "2";
    error([&] { run("save", body); }, 422, "wiring_invalid");
}

TEST_F(WiringTest, AuditRollbackAndStationClear) {
    sql("CREATE TRIGGER ems_web.reject_wiring BEFORE INSERT ON audit_log BEGIN SELECT "
        "RAISE(ABORT,'test'); END;");
    error([&] { run("save", body); }, 503, "audit_unavailable");
    EXPECT_EQ(run("list", Json::object()).data.at("total"), 0);
    sql("DROP TRIGGER ems_web.reject_wiring");
    run("save", body);
    DeviceService service(db, (dir / "upload").u8string());
    const Json clear = {{"device_id", "station-main"},
                        {"expected_config_revision", "1"},
                        {"confirmation_code", "station-main"},
                        {"station_code", "new"},
                        {"station_name", "New Station"}};
    auto actor = sessions->get(admin_token, call()).principal;
    auto result = service.execute("/api/device-management/clear", clear, actor, call().context);
    EXPECT_EQ(result.data.at("detached_drawings"), 1);
    auto after = run("detail", key);
    EXPECT_EQ(after.meta.at("config_revision"), "2");
    for (auto& n : body.at("document").at("nodes")) n["bindings"] = Json::object();
    EXPECT_EQ(after.data.at("document"), body.at("document"));
}

class AlarmRepository : public PersistentIdentity {
   protected:
    const core::StationId station{"station-main"};

    AlarmChange occurrence() const {
        AlarmChange event;
        event.event_id = core::EventId("occurred-a");
        event.alarm_id = model::AlarmId("alarm-a");
        event.station_id = station;
        event.device_id = core::DeviceId("device-a");
        event.event_time_us = 1794009600000000;

        event.change = AlarmOccurrence{"device-a:temp:high",
                                       "TEMP_HIGH",
                                       "电池温度高",
                                       model::AlarmSeverity::Critical,
                                       "电池",
                                       "站 / 单元 / 电池",
                                       "温度超过上限"};

        return event;
    }

    AlarmChange acknowledge(AlarmChange event) const {
        event.event_id = core::EventId("acknowledged-a");
        ++event.event_time_us;
        event.change = AlarmAcknowledgement{admin_id, "值班员", "已检查"};
        return event;
    }

    AlarmChangeResult apply(const AlarmChange& event) {
        const auto ctx = call().context;
        auto tx = take(db.database->begin(ctx));
        auto result = take(db.alarms->apply(*tx, event, ctx));
        take(tx->commit(ctx));
        return result;
    }

    AlarmArchiveProgress progress() {
        const auto ctx = call().context;
        auto tx = take(db.database->begin(ctx));
        return take(db.alarms->progress(*tx, station, ctx));
    }
};

class AlarmSeriesFixture final : public ITimeSeriesDatabase {
   public:
    explicit AlarmSeriesFixture(std::vector<AlarmArchiveItem>& rows) : rows_(rows) {}

    core::Status check_alarm_schema(const core::CallContext&) override { return core::ok_status(); }

    core::Status write_alarm(const AlarmArchiveItem& row, const core::CallContext&) override {
        rows_.push_back(row);
        return core::ok_status();
    }

    core::Result<std::vector<ArchivedAlarmRow>> read_alarms(const AlarmArchiveQuery& query,
                                                            const core::CallContext&) override {
        std::vector<ArchivedAlarmRow> result;
        for (const auto& row : rows_) {
            if (query.station_id != row.station_id || row.stream_seq > query.archived_seq ||
                (!query.alarm_id.empty() && query.alarm_id != row.alarm_id))
                continue;

            if (query.alarm_id.empty()) {
                const auto time = Json::parse(row.state_json).at("occurred_at_us");
                if (time < query.start_us || time > query.end_us) continue;
            }

            result.push_back({row.alarm_id, row.device_id, row.stream_seq,
                              query.events ? row.event_json : row.state_json});
        }

        return result;
    }

    core::Status write(const Sample&, const core::CallContext&) override {
        return core::ok_status();
    }

    core::Result<std::vector<Sample>> scan(const HistoryQuery&, const std::vector<SeriesMapping>&,
                                           std::uint32_t, const core::CallContext&) override {
        return std::vector<Sample>{};
    }

   private:
    std::vector<AlarmArchiveItem>& rows_;
};

TEST_F(AlarmRepository, WebMergesArchiveBeforeFilteringAndPreservesFirstConfirmation) {
    auto first = occurrence();
    first.event_time_us += 321;
    EXPECT_EQ(apply(first), AlarmChangeResult::Applied);
    auto other = first;
    other.alarm_id = model::AlarmId("alarm-b");
    other.event_id = core::EventId("occurred-b");
    other.device_id = core::DeviceId("device-b");
    std::get<AlarmOccurrence>(other.change).active_key = "other";
    EXPECT_EQ(apply(other), AlarmChangeResult::Applied);

    std::vector<AlarmArchiveItem> archived;
    AlarmSeriesFixture archive(archived);
    auto ctx = call().context;
    ASSERT_EQ(take(storage::archive_alarm_batch(*db.database, *db.alarms, archive, station, ctx)),
              2u);
    AlarmService service(db, {}, {}, [&]() -> core::Result<std::unique_ptr<ITimeSeriesDatabase>> {
        return std::unique_ptr<ITimeSeriesDatabase>(std::make_unique<AlarmSeriesFixture>(archived));
    });
    auto admin = sessions->get(admin_token, call()).principal;

    const auto operator_call = [&](const auto& path, const Json& body) {
        return service.execute(path, body, admin, call().context);
    };

    const Json ack = {{"alarm_ids", {"alarm-a", "missing"}}, {"remark", "　现场确认　"}};
    const auto receipt = operator_call("/api/alarms/acknowledge", ack).data.at("items");
    ASSERT_EQ(receipt.size(), 2u);
    EXPECT_EQ(receipt.at(0).at("status"), "acknowledged");
    EXPECT_EQ(receipt.at(1).at("status"), "failed");
    EXPECT_EQ(operator_call("/api/alarms/acknowledge", ack).data.at("items").at(0).at("status"),
              "already_acknowledged");

    auto cleared = first;
    cleared.event_id = core::EventId("cleared-a");
    cleared.event_time_us += 1;
    cleared.change = AlarmRecovery{};
    EXPECT_EQ(apply(cleared), AlarmChangeResult::Applied);

    const auto millis = first.event_time_us / 1000;
    Json filters = {{"view", "history"},
                    {"start_ms", millis},
                    {"end_ms", millis},
                    {"recovery", "cleared"},
                    {"acknowledgement", "acknowledged"},
                    {"page", 1},
                    {"page_size", 8}};
    const auto result = operator_call("/api/alarms/query", filters);
    ASSERT_EQ(result.data.at("total"), 1);
    EXPECT_EQ(result.data.at("summary").at("cleared"), 1);
    EXPECT_EQ(result.data.at("device_counts"),
              (Json{{"station-main", 1}, {"unit-b", 1}, {"device-b", 1}}));
    EXPECT_EQ(result.meta.at("alarm_archive").at("pending"), 2);
    const auto detail = operator_call("/api/alarms/detail", {{"alarm_id", "alarm-a"}}).data;
    ASSERT_EQ(detail.at("events").size(), 3u);
    EXPECT_EQ(detail.at("events").at(1).at("kind"), "acknowledged");
    EXPECT_EQ(detail.at("events").at(2).at("kind"), "cleared");
    EXPECT_EQ(detail.at("acknowledgement").at("remark"), "现场确认");
    EXPECT_EQ(detail.at("acknowledgement").at("display_name"), "管理员");

    filters.erase("page");
    filters.erase("page_size");
    filters["max_rows"] = 1;
    EXPECT_EQ(operator_call("/api/alarms/export", filters).data.at("items").size(), 1u);
    Principal scoped;
    scoped.subject_id = admin_id;
    scoped.permissions = {"alarm.read"};
    scoped.station_ids = {station.value()};
    scoped.device_roots = {"unit-a"};
    filters["device_root_id"] = "station-main";
    const auto authorized = service.execute("/api/alarms/export", filters, scoped, call().context);
    EXPECT_EQ(authorized.data.at("items").size(), 1u);
    EXPECT_FALSE(authorized.meta.contains("alarm_archive"));

    error(
        [&] {
            service.execute("/api/alarms/detail", {{"alarm_id", "alarm-b"}}, scoped,
                            call().context);
        },
        404, "alarm_not_found");

    error([&] { service.execute("/api/alarms/acknowledge", ack, scoped, call().context); }, 403,
          "permission_denied");
}

TEST_F(AlarmRepository, PersistsIndependentLifecycleAndContiguousArchive) {
    const auto first = occurrence();
    EXPECT_EQ(apply(first), AlarmChangeResult::Applied);
    EXPECT_EQ(apply(first), AlarmChangeResult::Duplicate);
    auto recovered = first;
    recovered.event_id = core::EventId("cleared-a");
    recovered.event_time_us += 2;
    recovered.change = AlarmRecovery{};
    EXPECT_EQ(apply(recovered), AlarmChangeResult::Applied);

    auto ack = acknowledge(first);
    EXPECT_EQ(apply(ack), AlarmChangeResult::Applied);
    EXPECT_EQ(apply(ack), AlarmChangeResult::Duplicate);
    ack.event_id = core::EventId("other-ack");
    std::get<AlarmAcknowledgement>(ack.change).remark = "不得覆盖";
    EXPECT_EQ(apply(ack), AlarmChangeResult::AlreadyAcknowledged);
    EXPECT_EQ(progress().committed_seq, 3);

    const auto ctx = call().context;
    {
        auto tx = take(db.database->begin(ctx));
        const auto state = take(db.alarms->find(*tx, station, first.alarm_id, ctx));
        ASSERT_TRUE(state);
        EXPECT_EQ(state->cleared_at_us, recovered.event_time_us);
        EXPECT_EQ(state->acknowledged_at_us, ack.event_time_us);
        EXPECT_FALSE(state->active_key);
        EXPECT_EQ(Json::parse(state->state_json).at("acknowledgement").at("remark"), "已检查");
    }

    for (const auto& event_id :
         {first.event_id, recovered.event_id, core::EventId("acknowledged-a")}) {
        auto tx = take(db.database->begin(ctx));
        const auto item = take(db.alarms->next_for_archive(*tx, station, ctx));
        ASSERT_TRUE(item);
        EXPECT_EQ(item->event_id, event_id);
        take(tx->rollback(ctx));

        if (item->stream_seq == 1) {
            auto bad_tx = take(db.database->begin(ctx));
            auto wrong = *item;
            ++wrong.stream_seq;
            EXPECT_EQ(core::error_of(db.alarms->mark_archived(*bad_tx, wrong, ctx)).code,
                      core::ErrorCode::Conflict);
            EXPECT_FALSE(core::is_ok(bad_tx->commit(ctx)));
        }

        for (int retry = 0; retry < 2; ++retry) {
            auto mark_tx = take(db.database->begin(ctx));
            take(db.alarms->mark_archived(*mark_tx, *item, ctx));
            take(mark_tx->commit(ctx));
        }
    }

    EXPECT_EQ(progress().archived_seq, 3);
    EXPECT_EQ(apply(first), AlarmChangeResult::Duplicate);

    auto recurrent = first;
    recurrent.event_id = core::EventId("occurred-b");
    recurrent.alarm_id = model::AlarmId("alarm-b");
    recurrent.event_time_us += 3;
    EXPECT_EQ(apply(recurrent), AlarmChangeResult::Applied);
    auto tx = take(db.database->begin(ctx));
    const auto active = take(db.alarms->active(*tx, station, {}, ctx));
    ASSERT_EQ(active.size(), 1U);
    EXPECT_EQ(active.front().alarm_id, recurrent.alarm_id);
    const auto audit = take(db.audit->list(*tx, 0, 200, ctx));
    EXPECT_EQ(std::count_if(audit.begin(), audit.end(),
                            [](const auto& row) { return row.action == "alarm.acknowledge"; }),
              1);
}

TEST_F(AlarmRepository, AuditFailureRollsBackConfirmationAndOutbox) {
    const auto first = occurrence();
    ASSERT_EQ(apply(first), AlarmChangeResult::Applied);
    sql("CREATE TRIGGER ems_web.reject_alarm_ack BEFORE INSERT ON audit_log "
        "WHEN NEW.action='alarm.acknowledge' BEGIN SELECT RAISE(ABORT, 'audit failure'); END;");
    const auto ctx = call().context;
    auto tx = take(db.database->begin(ctx));
    const auto ack = acknowledge(first);
    EXPECT_FALSE(core::is_ok(db.alarms->apply(*tx, ack, ctx)));
    EXPECT_FALSE(core::is_ok(tx->commit(ctx)));
    EXPECT_EQ(progress().committed_seq, 1);

    {
        auto read = take(db.database->begin(ctx));
        const auto state = take(db.alarms->find(*read, station, first.alarm_id, ctx));
        ASSERT_TRUE(state);
        EXPECT_FALSE(state->acknowledged_at_us);
    }

    sql("DROP TRIGGER ems_web.reject_alarm_ack;");
    EXPECT_EQ(apply(ack), AlarmChangeResult::Applied);
    EXPECT_EQ(progress().committed_seq, 2);
}

TEST_F(AlarmRepository, ArchiveRetriesTheSameHeadAfterPartialTimeSeriesWrite) {
    struct Series final : database::IAlarmTimeSeriesStore {
        std::vector<database::AlarmArchiveItem> attempts;

        core::Status check_alarm_schema(const core::CallContext&) override {
            return core::ok_status();
        }

        core::Status write_alarm(const database::AlarmArchiveItem& item,
                                 const core::CallContext&) override {
            attempts.push_back(item);
            if (attempts.size() == 1)
                return core::make_error(core::ErrorCode::Unavailable, core::WriteEffect::Unknown,
                                        "state row write failed");

            return core::ok_status();
        }
    } series;

    const auto first = occurrence();
    ASSERT_EQ(apply(first), AlarmChangeResult::Applied);
    ASSERT_EQ(apply(acknowledge(first)), AlarmChangeResult::Applied);

    const auto archive = [&] {
        return storage::archive_alarm_batch(*db.database, *db.alarms, series, station,
                                            call().context);
    };

    const auto failed = archive();
    ASSERT_FALSE(core::is_ok(failed));
    EXPECT_EQ(core::error_of(failed).effect, core::WriteEffect::Unknown);
    EXPECT_EQ(progress().archived_seq, 0);
    ASSERT_EQ(series.attempts.size(), 1U);

    EXPECT_EQ(take(archive()), 2U);
    EXPECT_EQ(progress().archived_seq, 2);
    ASSERT_EQ(series.attempts.size(), 3U);
    EXPECT_EQ(series.attempts[0].event_id, series.attempts[1].event_id);
    EXPECT_EQ(series.attempts[0].event_time_us, series.attempts[1].event_time_us);
    EXPECT_EQ(series.attempts[0].event_json, series.attempts[1].event_json);
    EXPECT_EQ(series.attempts[0].state_json, series.attempts[1].state_json);
    EXPECT_EQ(series.attempts[2].kind, model::AlarmLifecycle::Acknowledged);
    EXPECT_EQ(take(archive()), 0U);
}

TEST_F(AlarmRepository, RejectsConflictsWithoutConsumingArchiveSequence) {
    auto event = occurrence();
    ASSERT_EQ(apply(event), AlarmChangeResult::Applied);

    auto assert_conflict = [&](const AlarmChange& rejected) {
        const auto ctx = call().context;
        auto tx = take(db.database->begin(ctx));
        const auto result = db.alarms->apply(*tx, rejected, ctx);
        ASSERT_FALSE(core::is_ok(result));
        EXPECT_EQ(core::error_of(result).code, core::ErrorCode::Conflict);
        EXPECT_FALSE(core::is_ok(tx->commit(ctx)));
    };

    event.detail = "different payload";
    assert_conflict(event);
    event.event_id = core::EventId("second-occurrence");
    event.alarm_id = model::AlarmId("other-alarm");

    // 同一规则条件已有未恢复实例，数据库唯一键拒绝新发生。
    {
        const auto ctx = call().context;
        auto tx = take(db.database->begin(ctx));
        EXPECT_FALSE(core::is_ok(db.alarms->apply(*tx, event, ctx)));
        EXPECT_FALSE(core::is_ok(tx->commit(ctx)));
    }

    EXPECT_EQ(progress().committed_seq, 1);
}

TEST_F(PersistentIdentity, StrategyProcessReservesBeforeSendAndReconcilesAfterRestart) {
    using namespace strategy;
    Principal actor{"operator", {"monitor.read", "device.write", "command.yt"}, {"*"}, {"*"}};

    auto execute = [&](std::string kind, Json body) {
        return execute_strategy(db, "/api/strategy/" + kind, body, actor, call().context);
    };

    Json domain = {{"id", "station-main"},
                   {"label", "PCC"},
                   {"deadband", 0.1},
                   {"energy", "meter"},
                   {"routes", Json::array()},
                   {"units", Json::array({{{"id", "pcs"}, {"label", "PCS"}, {"p_set", "yt"}}})},
                   {"max_age_ms", 3000}};
    Json cfg = {{"domains", Json::array({domain})},
                {"cycle_ms", 1000},
                {"station_id", "station-main"},
                {"enable_output", true}};
    auto now = core::now_utc_micros() / 1000;
    std::string status = "Unknown";
    std::vector<Order> sent;
    double measured = 0;
    Plant plant{
        [&](ITransaction&, Json& s, const Json&, Millis t) {
            s["intervals"]["yt"] = 1000;
            return Input{
                80, 0, 100, 0,
                0,  t, t,   {{"pcs", "yt", "", measured, 0, 55, -100, 100, 0, 0, 100, 100}}};
        },
        [&](ITransaction&, const Order& order) {
            EXPECT_EQ(order.id, sent.at(0).id);
            return status;
        },
        [&](const Order& order) {
            auto ctx = call().context;
            auto tx = take(db.database->begin(ctx));
            auto rows = take(db.strategy->list(*tx, "station-main", false, ctx));
            EXPECT_EQ(Json::parse(rows.at(0).runtime_json).at("pending").at(0).at("id"), order.id);
            take(tx->commit(ctx));
            sent.push_back(order);
        }};
    EXPECT_EQ(cycle(db, cfg, "a", plant, now, call().context), 0u);
    auto initialState = execute("query", Json::object());
    ASSERT_TRUE(initialState.data.at("ready").at("manual").get<bool>());
    auto manual = initialState.data.at("settings").at("manual");
    manual.update(Json{{"direction", "discharge"}, {"power", 12}, {"reason", "test"}});
    Json body = {{"domain", "station-main"},
                 {"kind", "control"},
                 {"reason", "test"},
                 {"source", "manual"},
                 {"manual", manual},
                 {"expected_control", nullptr},
                 {"config_revision", initialState.meta.at("config_revision")},
                 {"request_id", "12345678-abcd-9876-0000"}};
    EXPECT_EQ(execute("control", body).data.at("control"), "manual");
    EXPECT_EQ(cycle(db, cfg, "b", plant, now + 100, call().context), 0u);
    EXPECT_EQ(cycle(db, cfg, "a", plant, now + 1000, call().context), 1u);
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_DOUBLE_EQ(sent[0].value, 12);
    EXPECT_EQ(cycle(db, cfg, "b", plant, now + 7000, call().context), 0u);

    auto active = [&] {
        auto ctx = call().context;
        auto tx = take(db.database->begin(ctx));
        auto rows = take(db.alarms->active(*tx, core::StationId("station-main"), {}, ctx));
        take(tx->commit(ctx));
        return rows.size();
    };

    EXPECT_EQ(active(), 1u);
    status = "Succeeded";
    measured = 12;
    EXPECT_EQ(cycle(db, cfg, "b", plant, now + 8000, call().context), 0u);
    EXPECT_EQ(active(), 0u);
    EXPECT_EQ(sent.size(), 1u);
}

TEST_F(PersistentIdentity, StrategyPowerReadSaveReplayAndMonitorOnly) {
    using namespace strategy;
    Principal actor{"operator", {"monitor.read", "device.write"}, {"*"}, {"*"}};

    auto execute = [&](std::string kind, Json body) {
        return execute_strategy(db, "/api/strategy/" + kind, body, actor, call().context);
    };

    auto empty = execute("query", Json::object());
    EXPECT_EQ(empty.data.at("power").at("gridConnected"), nullptr);
    EXPECT_TRUE(empty.data.at("power").at("meters").empty());
    Json domain = {{"id", "station-main"},
                   {"label", "PCC"},
                   {"deadband", 0.1},
                   {"grid", "pcc"},
                   {"energy", "kwh"},
                   {"routes", Json::array()},
                   {"emergency",
                    {{"device", "sw"},
                     {"port", "DI1"},
                     {"contact", "open"},
                     {"label", "Switch"},
                     {"mode", "stop"},
                     {"point", "yx1"}}},
                   {"units", Json::array({{{"id", "pcs"}, {"label", "PCS"}, {"p_set", "yt"}}})},
                   {"max_age_ms", 3000}};
    Json cfg = {{"domains", Json::array({domain})},
                {"cycle_ms", 1000},
                {"station_id", "station-main"},
                {"enable_output", false}};
    Plant plant{[](ITransaction&, Json&, const Json&, Millis t) {
                    return Input{
                        80, 0, 100, 0,
                        0,  t, t,   {{"pcs", "yt", "", 0, 0, 55, -100, 100, 0, 0, 100, 100}}};
                },
                {},
                [](const Order&) { FAIL() << "unexpected output"; }};
    EXPECT_EQ(cycle(db, cfg, "worker", plant, core::now_utc_micros() / 1000, call().context), 0u);
    auto w = execute("query", Json::object());
    EXPECT_FALSE(w.data.contains("binding"));
    EXPECT_FALSE(w.data.at("ready").at("manual").get<bool>());
    EXPECT_EQ(w.data.at("power").at("grid").back().at("actual"), 80);
    auto limits = w.data.at("settings").at("limits");
    EXPECT_EQ(limits.at("meter"), "pcc");
    limits["purchase"] = "limited";
    limits["purchaseMax"] = 60;
    Json body = {{"kind", "configure"},
                 {"domain", "station-main"},
                 {"config_revision", w.meta.at("config_revision")},
                 {"section", "limits"},
                 {"value", limits},
                 {"expected_control", nullptr},
                 {"request_id", "12345678-abcd-1234-1234"}};
    auto saved = execute("configure", body);
    EXPECT_EQ(execute("configure", body).meta, saved.meta);
    body["config_revision"] = saved.meta.at("config_revision");
    body["request_id"] = "12345678-abcd-1234-1235";
    body["section"] = "di";
    body["value"] = saved.data.at("settings").at("di");
    body["value"]["enabled"] = true;
    EXPECT_THROW(execute("configure", body), ApiError);
    body["reason"] = "    ";
    EXPECT_THROW(execute("configure", body), ApiError);
    body["reason"] = "接线核对";
    execute("configure", body);
    EXPECT_EQ(cycle(db, cfg, "worker", plant, core::now_utc_micros() / 1000, call().context), 0u);
    auto current = execute("query", Json::object());
    EXPECT_EQ(current.data.at("settings").at("limits"), limits);
    EXPECT_EQ(current.data.at("settings").at("di"), body.at("value"));
    EXPECT_EQ(current.data.at("control"), nullptr);
}

TEST_F(PersistentIdentity, StrategyAtomicSaveReplayAndScope) {
    Principal actor{"operator", {"monitor.read", "device.write", "command.yt"}, {"*"}, {"*"}};

    auto execute = [&](std::string kind, Json body) {
        return execute_strategy(db, "/api/strategy/" + kind, body, actor, call().context);
    };

    auto first = execute("query", Json::object());
    EXPECT_EQ(first.data.at("domain"), "station-main");
    auto plan = first.data.at("settings").at("plan");
    plan["enabled"] = true;
    plan["periods"] = Json::array({{{"start", 0}, {"end", 1440}, {"power", 20}}});
    Json body = {{"kind", "configure"},
                 {"domain", "station-main"},
                 {"config_revision", first.meta.at("config_revision")},
                 {"section", "plan"},
                 {"value", plan},
                 {"expected_control", nullptr},
                 {"request_id", "12345678-abcd-1234-0000"}};
    auto saved = execute("configure", body);
    EXPECT_NE(saved.meta.at("config_revision"), first.meta.at("config_revision"));
    EXPECT_EQ(execute("configure", body).meta, saved.meta);
    body["value"]["name"] = "conflict";
    EXPECT_THROW(execute("configure", body), ApiError);
    body["request_id"] = "12345678-abcd-1234-0001";
    EXPECT_THROW(execute("configure", body), ApiError);
    body["config_revision"] = saved.meta.at("config_revision");
    body["value"]["periods"].push_back({{"start", 60}, {"end", 80}, {"power", 10}});
    EXPECT_THROW(execute("configure", body), ApiError);
    EXPECT_EQ(execute("query", Json::object()).data.at("settings").at("plan"), plan);
    Json request = {{"kind", "control"},
                    {"domain", "station-main"},
                    {"source", "plan"},
                    {"reason", "test"},
                    {"expected_control", nullptr},
                    {"config_revision", saved.meta.at("config_revision")},
                    {"request_id", "12345678-abcd-1234-0002"}};
    EXPECT_THROW(execute("control", request), ApiError);
    auto ctx = call().context;
    auto tx = take(db.database->begin(ctx));
    auto row = take(db.strategy->list(*tx, "station-main", true, ctx)).at(0);
    auto state = Json::parse(row.runtime_json);
    state["available"] = true;
    state["revision"] = std::stoll(saved.meta.at("config_revision").get<std::string>());
    state["tick"] = core::now_utc_micros() / 1000;
    row.runtime_json = state.dump();
    take(db.strategy->save(*tx, row, ctx));
    take(tx->commit(ctx));
    EXPECT_EQ(execute("control", request).data.at("control"), "plan");
    EXPECT_EQ(execute("control", request).data.at("control"), "plan");
    actor.permissions = {"monitor.read"};
    EXPECT_THROW(execute("configure", body), ApiError);
    actor.device_roots = {"unit-a"};
    EXPECT_THROW(execute("query", Json::object()), ApiError);
}

TEST_F(PersistentIdentity, PersistentCookieRestrictedFirstPasswordAndNoSecrets) {
    auto user = create("observer1", "observer", "enabled");
    auto first = sessions->login({{"username", "observer1"}, {"password", initial}}, call());
    EXPECT_EQ(first.second.data.at("kind"), "password_change");
    EXPECT_FALSE(first.second.data.contains("permissions"));
    EXPECT_EQ(first.second.csrf.size(), 43u);
    error([&] { execute("/api/profile/me", {}, first.first); }, 403, "password_change_required");
    sessions->execute("/api/auth/password/complete", first.first,
                      {{"old_password", initial}, {"new_password", permanent}}, call());
    error([&] { sessions->get(first.first, call()); }, 401, "unauthenticated");
    auto token =
        sessions->login({{"username", "observer1"}, {"password", permanent}}, call()).first;
    SessionService restarted(auth);
    auto restored = restarted.get(token, call());
    EXPECT_EQ(restored.principal.role_code, "observer");
    EXPECT_FALSE(restored.principal.permissions.count("*"));
    EXPECT_FALSE(restored.principal.permissions.count("channel.read"));
    EXPECT_TRUE(restored.principal.permissions.count("device.read"));
    auto tx = take(db.database->begin(call().context));
    auto row =
        take(db.users->user(*tx, user.at("user_id"), false, IdentityLock::None, call().context));
    EXPECT_EQ(row->password_hash.rfind("$argon2id$", 0), 0u);
    auto s = take(db.users->session(*tx, digest_bytes(sha256(token)), call().context));
    ASSERT_TRUE(s);
    EXPECT_EQ(s->token_hash.size(), 32u);
    EXPECT_EQ(user.dump().find("password_hash"), std::string::npos);
    EXPECT_EQ(restored.data.dump().find(token), std::string::npos);
}

TEST_F(PersistentIdentity, RoleIsolationSelfRulesAndMassAssignment) {
    auto user = create("operator1", "operator", "enabled");
    auto token = login_user("operator1");
    auto state = sessions->get(token, call());
    EXPECT_TRUE(state.principal.permissions.count("command.yk"));
    EXPECT_FALSE(state.principal.permissions.count("device.write"));
    error([&] { execute("/api/users/list", {}, token); }, 403, "permission_denied");

    error(
        [&] {
            execute("/api/profile/update", {{"display_name", "伪造"}, {"role_code", "admin"}},
                    token);
        },
        400, "unknown_field");

    auto profile = execute("/api/profile/update", {{"display_name", std::string(64, 'a')}}, token);
    EXPECT_EQ(profile.at("display_name"), std::string(64, 'a'));
    error([&] { change("set-status", detail({{"user_id", admin_id}}), {{"status", "disabled"}}); },
          422, "self_management_forbidden");
    error([&] { execute("/api/users/detail", {}); }, 400, "invalid_argument");
    error([&] { execute("/api/users/reset-password", {{"temporary_password", initial}}); }, 400,
          "invalid_argument");
}

TEST_F(PersistentIdentity, FailureCountersCommitAndPolicyAppliesToExistingSessions) {
    auto user = create("observer1", "observer", "enabled");
    for (int i = 0; i < 6; ++i)
        error(
            [&] {
                sessions->login({{"username", "observer1"}, {"password", "WrongSafe!2026"}},
                                call());
            },
            401, "invalid_credentials");

    auto locked = detail(user);
    EXPECT_FALSE(locked.at("locked_until").is_null());
    error([&] { sessions->login({{"username", "observer1"}, {"password", initial}}, call()); }, 401,
          "invalid_credentials");
    auto tx = take(db.database->begin(call().context));
    auto row =
        take(db.users->user(*tx, user.at("user_id"), false, IdentityLock::None, call().context));
    ASSERT_TRUE(row);
    EXPECT_EQ(row->failed_attempts, 6);
    take(tx->rollback(call().context));
    change("unlock", locked);
    EXPECT_TRUE(detail(user).at("locked_until").is_null());
    auto policy = execute("/api/users/security-settings");
    auto body = policy;
    body["expected_edit_token"] = body.at("edit_token");
    body.erase("edit_token");
    body["idle_timeout_minutes"] = 20;
    auto saved = execute("/api/users/security-settings/update", body);
    EXPECT_EQ(saved.at("idle_timeout_minutes"), 20);
    error([&] { execute("/api/users/security-settings/update", body); }, 409, "edit_conflict");
    sql("UPDATE ems_web.auth_session SET last_interactive_at='2000-01-01 00:00:00.000' WHERE "
        "kind='full'");
    error([&] { sessions->get(admin_token, call()); }, 401, "unauthenticated");
}

TEST_F(PersistentIdentity, EditConflictsDeleteReservationAndUnfilteredStats) {
    auto first = create();
    auto stale = first;
    auto changed = change("update", first, {{"display_name", "新的名字"}});
    error([&] { change("update", stale, {{"display_name", "旧表单"}}); }, 409, "edit_conflict");
    auto list =
        execute("/api/users/list", {{"keyword", "observer1"}, {"page", 1}, {"page_size", 1}});
    EXPECT_EQ(list.at("total"), 1);
    EXPECT_EQ(list.at("stats").at("total"), 2);
    change("delete", changed);
    error([&] { create(); }, 409, "username_conflict");
    error([&] { detail(first); }, 404, "user_not_found");
    EXPECT_EQ(execute("/api/users/list").at("stats").at("total"), 1);
}

TEST_F(PersistentIdentity, AccessChangesRevokeSessionsAndRecentAuthenticationRequired) {
    auto user = create("operator1", "operator", "enabled");
    auto token = login_user("operator1");
    auto current = detail(user);
    change("set-access", current,
           {{"role_code", "observer"}, {"scope_mode", "selected"}, {"scopes", Json::array()}});
    error([&] { sessions->get(token, call()); }, 401, "unauthenticated");
    auto other = create("observer2");
    sql("UPDATE ems_web.auth_session SET auth_time='2000-01-01 00:00:00.000' WHERE kind='full'");
    error([&] { change("set-status", other, {{"status", "enabled"}}); }, 403,
          "reauthentication_required");
    sessions->execute("/api/auth/reauthenticate", admin_token, {{"password", permanent}}, call());
    auto enabled = change("set-status", other, {{"status", "enabled"}});
    EXPECT_EQ(enabled.at("status"), "enabled");
}

TEST_F(PersistentIdentity, SessionLimitOwnershipIdempotenceAndPollingDoesNotRenew) {
    auto user = create("observer1", "observer", "enabled");
    auto token = login_user("observer1");
    auto initial_state = sessions->get(token, call());
    auto before = execute("/api/profile/sessions/list", {}, token)
                      .at("items")
                      .at(0)
                      .at("last_interactive_at");
    sessions->get(token, call());

    EXPECT_EQ(execute("/api/profile/sessions/list", {}, token)
                  .at("items")
                  .at(0)
                  .at("last_interactive_at"),
              before);

    error(
        [&] {
            execute("/api/profile/sessions/revoke",
                    {{"session_id", sessions->get(admin_token, call()).principal.session_id}},
                    token);
        },
        404, "session_not_found");

    for (int i = 0; i < 3; ++i)
        sessions->login({{"username", "observer1"}, {"password", permanent}}, call());

    error([&] { sessions->get(token, call()); }, 401, "unauthenticated");
    auto list = execute("/api/users/sessions/list", {{"user_id", user.at("user_id")}});
    EXPECT_EQ(list.at("total"), 3);
    auto sid = list.at("items").at(0).at("session_id");
    execute("/api/users/sessions/revoke", {{"user_id", user.at("user_id")}, {"session_id", sid}});
    execute("/api/users/sessions/revoke", {{"user_id", user.at("user_id")}, {"session_id", sid}});
    EXPECT_EQ(execute("/api/users/sessions/list", {{"user_id", user.at("user_id")}}).at("total"),
              2);
}

TEST_F(PersistentIdentity, AuditFailureRollsBackUserAndFailedLoginCounter) {
    auto user = create("observer1", "observer", "enabled");
    sql("CREATE TRIGGER ems_web.reject_audit BEFORE INSERT ON audit_log BEGIN SELECT "
        "RAISE(ABORT,'test'); END;");
    error([&] { change("update", user, {{"display_name", "不应保存"}}); }, 503,
          "audit_unavailable");
    EXPECT_EQ(detail(user).at("display_name"), user.at("display_name"));

    error(
        [&] {
            sessions->login({{"username", "observer1"}, {"password", "WrongSafe!2026"}}, call());
        },
        503, "audit_unavailable");

    auto tx = take(db.database->begin(call().context));
    auto row =
        take(db.users->user(*tx, user.at("user_id"), false, IdentityLock::None, call().context));
    EXPECT_EQ(row->failed_attempts, 0);
}

TEST_F(PersistentIdentity, ScopeValidationAndCrossSchemaRollback) {
    auto capabilities = execute("/api/users/capabilities");
    EXPECT_FALSE(capabilities.at("scope_tree").empty());
    auto user = create();

    error(
        [&] {
            change("set-access", user,
                   {{"role_code", "observer"}, {"scope_mode", "all"}, {"scopes", Json::array()}});
        },
        422, "invalid_scope");

    error(
        [&] {
            change("set-access", user,
                   {{"role_code", "observer"},
                    {"scope_mode", "selected"},
                    {"scopes", Json::array({{{"station_id", "station-does-not-exist"},
                                             {"device_root_id", nullptr}}})}});
        },
        422, "invalid_scope");
}

TEST_F(PersistentIdentity, StationClearRequiresAuditAndPreservesAccounts) {
    auto user = create();
    auto actor = sessions->get(admin_token, call()).principal;
    DeviceService service(db, (dir / "upload").u8string());
    const Json clear = {{"device_id", "station-main"},
                        {"expected_config_revision", "1"},
                        {"confirmation_code", "station-main"},
                        {"station_code", "new-station"},
                        {"station_name", "New Station"}};
    sql("CREATE TRIGGER ems_web.reject_clear_audit BEFORE INSERT ON audit_log BEGIN SELECT "
        "RAISE(ABORT,'test'); END;");
    error([&] { service.execute("/api/device-management/clear", clear, actor, call().context); },
          503, "audit_unavailable");

    {
        auto ctx = call().context;
        auto tx = take(db.database->begin(ctx));
        DeviceQuery q;
        EXPECT_EQ(take(db.device_management->query(*tx, q, ctx)).total, 5);
        q.filters = {{"node_kind", "station"}};
        const auto root = take(db.device_management->query(*tx, q, ctx));
        EXPECT_EQ(std::get<CfgDeviceRow>(root.rows.front()).config_revision, 1);
    }

    sql("DROP TRIGGER ems_web.reject_clear_audit");
    const auto result =
        service.execute("/api/device-management/clear", clear, actor, call().context);
    EXPECT_EQ(result.meta.at("config_revision"), "2");
    EXPECT_EQ(detail(user).at("username"), user.at("username"));
    EXPECT_EQ(sessions->get(admin_token, call()).principal.subject_id, admin_id);
    auto ctx = call().context;
    auto tx = take(db.database->begin(ctx));
    DeviceQuery q;
    EXPECT_EQ(take(db.device_management->query(*tx, q, ctx)).total, 1);
    const auto events = take(db.audit->list(*tx, 0, 100, ctx));
    EXPECT_TRUE(std::any_of(events.begin(), events.end(), [](const auto& event) {
        return event.action == "device.clear" && event.outcome == "success";
    }));
}

TEST_F(PersistentIdentity, SubtreePairingNormalizationAndRevocationBeforeDeviceWrite) {
    auto user = create("observer1", "observer", "enabled");
    auto granted =
        change("set-access", user,
               {{"role_code", "observer"},
                {"scope_mode", "selected"},
                {"scopes",
                 Json::array({{{"station_id", "station-main"}, {"device_root_id", "unit-a"}},
                              {{"station_id", "station-main"}, {"device_root_id", "device-a"}},
                              {{"station_id", "station-main"}, {"device_root_id", "unit-a"}}})}});
    EXPECT_EQ(granted.at("scopes").size(), 1u);
    auto token = login_user("observer1");
    auto actor = sessions->get(token, call()).principal;
    {
        DeviceRequest request(db, actor, call().context, false);
        EXPECT_EQ(request.device("device-a").at("device_id"), "device-a");
        error([&] { request.device("device-b"); }, 404, "device_not_found");
        error([&] { request.device("station-main"); }, 404, "device_not_found");
        EXPECT_TRUE(request.navigation_visible("station-main"));
    }

    auto current = detail(user);
    auto whole = change(
        "set-access", current,
        {{"role_code", "observer"},
         {"scope_mode", "selected"},
         {"scopes",
          Json::array({{{"station_id", "station-main"}, {"device_root_id", nullptr}},
                       {{"station_id", "station-main"}, {"device_root_id", "station-main"}}})}});
    ASSERT_EQ(whole.at("scopes").size(), 1u);
    EXPECT_TRUE(whole.at("scopes").at(0).at("device_root_id").is_null());
    error([&] { DeviceRequest request(db, actor, call().context, true); }, 401, "unauthenticated");
}

TEST_F(PersistentIdentity, HttpPersistentUserLifecycleAndCsrf) {
    WebOptions options;
    options.port = 19764;
    options.allowed_origin = "http://127.0.0.1:19764";
    options.allowed_origins = {"http://127.0.0.1:5173"};
    options.workspace = (dir / "http-upload").u8string();
    options.document_root = (dir / "frontend").u8string();
    std::filesystem::create_directories(dir / "frontend");
    std::ofstream(dir / "frontend/index.html") << "<!doctype html><title>EMS test shell</title>";
#ifdef EMS_TEST_SHM
    // 只在本测试的临时库与独立共享内存段中注入站级汇总遥测。
    const bool browser_dashboard = std::getenv("EMS_WEB_DASHBOARD_VERIFY") != nullptr;
    const bool with_dashboard = !std::getenv("EMS_WEB_BROWSER_VERIFY") || browser_dashboard;

    struct Segment {
        std::string config;
        std::unique_ptr<rtdb::RealtimeClient> owner;
        std::shared_ptr<rtdb::PointClient> writer;

        ~Segment() {
            if (!owner) return;

            writer.reset();
            owner.reset();
            rtdb::RealtimeClient::cleanup(config, core::make_call_context(std::chrono::seconds(2)));
        }
    } segment;

    auto publish = [&](bool evening) {
        const auto now = core::now_utc_micros() / 1000;
        const std::map<std::string, double> readings{{"pv_power", evening ? 600 : 8600},
                                                     {"grid_power", evening ? 1800 : -1600},
                                                     {"storage_power", evening ? 3200 : -2400},
                                                     {"load_power", evening ? 5600 : 4600}};
        for (const auto& [id, value] : readings)
            EXPECT_EQ(
                take(segment.writer->update(id, value, model::Quality::Good, now, call().context)),
                rtdb::SampleResult::Applied);
    };
    if (with_dashboard) {
        options.realtime_scope_code = "station-main";
        segment.config = options.realtime_config = (dir / "dashboard.json").u8string();

        std::ofstream(dir / "dashboard.json") << Json{
            {"realtime",
             {{"backend",
               {{"type", "shm"},
                {"options",
                 {{"segment_name", "web_dashboard_" + random_token().substr(0, 24)},
                  {"segment_bytes", 1048576}}}}}}}}.dump();

        const auto ctx = call().context;
        auto tx = take(db.database->begin(ctx));
        CfgChannelRow channel;
        channel.channel_id = channel.code = "dashboard";
        take(db.device_management->put(*tx, channel, ctx));
        CfgBindingRow binding;
        binding.binding_id = binding.channel_id = "dashboard";
        binding.device_id = "device-a";
        binding.can_collect = 1;
        take(db.device_management->put(*tx, binding, ctx));

        for (const auto* id : {"pv_power", "grid_power", "storage_power", "load_power"}) {
            CfgPointYcRow point;
            point.point_id = point.code = point.name = id;
            point.owner_device_id = binding.device_id;
            point.binding_id = binding.binding_id;
            point.unit = "kW";
            point.value_type = "double";
            take(db.device_management->put(*tx, point, ctx));
        }

        auto records = take(db.device_config->load_configuration(*tx, ctx));
        take(tx->commit(ctx));
        segment.owner = take(rtdb::RealtimeClient::initialize(segment.config, ctx));
        segment.writer = take(rtdb::PointClient::open(
            segment.config, take(rtdb::configuration_catalog(records)), ctx));
        take(segment.writer->installWriter(ctx));
        publish(false);
    }
#endif
    if (std::getenv("EMS_WEB_BROWSER_VERIFY")) {
        sql("UPDATE cfg_device SET path='/' WHERE node_kind='station';"
            "UPDATE cfg_device SET config_revision=0,enabled=0 WHERE node_kind<>'station';"
            "UPDATE cfg_device SET path='/'||code,depth=1 WHERE node_kind='unit';"
            "UPDATE cfg_device SET path='/unit-a/device-a',depth=2,device_type_code='hvac',"
            "type_version='hvac-v1' WHERE device_id='device-a';"
            "UPDATE cfg_device SET path='/unit-b/device-b',depth=2,device_type_code='hvac',"
            "type_version='hvac-v1' WHERE device_id='device-b';"
            "INSERT INTO cfg_device_type(type_code,type_version,name,category,status,description,"
            "created_at,updated_at) VALUES('hvac','hvac-v1','HVAC','hvac','active','','','');");
#ifdef EMS_TEST_SHM
        if (browser_dashboard) {
            sql("UPDATE cfg_device SET enabled=1 WHERE device_id IN ('unit-a','device-a')");
            drogon::app().getLoop()->runEvery(6, [&, evening = false]() mutable {
                evening = !evening;
                publish(evening);
            });
        }
#endif
        options.port = 8080;
        options.allowed_origin = "http://127.0.0.1:8080";
        options.allowed_origins = {"http://127.0.0.1:5173"};

        options.document_root = (std::filesystem::path(EMS_WEB_SCHEMA_FILE)
                                     .parent_path()
                                     .parent_path()
                                     .parent_path()
                                     .parent_path() /
                                 "frontend/dist")
                                    .u8string();

        drogon::app().getLoop()->runAfter(600, [] { drogon::app().quit(); });
        run_web_with_database(options, db, std::make_shared<SessionService>(auth));
        return;
    }

    auto identity = std::make_shared<SessionService>(auth);
    (void)drogon::app();
    std::thread client_thread([&] {
        struct Quit {
            ~Quit() { drogon::app().quit(); }
        } quit;
        try {
            for (int i = 0; i < 200 && !drogon::app().isRunning(); ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));

            ASSERT_TRUE(drogon::app().isRunning());
            auto client = drogon::HttpClient::newHttpClient(options.allowed_origin);
            struct Browser {
                std::string cookie, csrf;
            };
            Browser admin, observer, anonymous;

            auto request = [&](const std::string& path, drogon::HttpMethod method, const Json& body,
                               const Browser& browser, bool csrf = true,
                               const std::string& origin = "") {
                auto req = drogon::HttpRequest::newHttpRequest();
                req->setPath(path);
                req->setMethod(method);
                req->addHeader("Origin", origin.empty() ? options.allowed_origin : origin);

                if (method == drogon::Post) {
                    req->setContentTypeCode(drogon::CT_APPLICATION_JSON);
                    req->setBody(body.dump());
                }

                if (!browser.cookie.empty()) req->addHeader("Cookie", browser.cookie);
                if (csrf && !browser.csrf.empty()) req->addHeader("X-CSRF-Token", browser.csrf);
                auto response = client->sendRequest(req, 10);
                if (response.first != drogon::ReqResult::Ok)
                    throw std::runtime_error("HTTP transport failed");

                return response.second;
            };

            auto data = [](const drogon::HttpResponsePtr& response) {
                return Json::parse(response->body().begin(), response->body().end()).at("data");
            };

            auto login = [&](Browser& browser, const std::string& name,
                             const std::string& password) {
                auto response = request("/api/auth/login", drogon::Post,
                                        {{"username", name}, {"password", password}}, anonymous);
                if (response->statusCode() != 200) throw std::runtime_error("HTTP login failed");

                auto cookie = response->getHeader("set-cookie");
                browser.cookie = cookie.substr(0, cookie.find(';'));

                if (browser.cookie.empty() && !response->cookies().empty()) {
                    auto saved = response->cookies().begin()->second;
                    browser.cookie = saved.key() + "=" + saved.value();
                }

                browser.csrf = data(response).at("csrf_token");
                return response;
            };

            EXPECT_EQ(request("/health/ready", drogon::Get, {}, anonymous)->statusCode(), 200);
            EXPECT_EQ(request("/api/auth/login-options", drogon::Get, {}, anonymous)->statusCode(),
                      200);
            EXPECT_EQ(request("/api/auth/login", drogon::Get, {}, anonymous)->statusCode(), 405);

            EXPECT_EQ(request("/api/auth/login", drogon::Post,
                              {{"username", "supervisor"}, {"password", permanent}}, anonymous,
                              true, "https://invalid.example")
                          ->statusCode(),
                      403);

            auto signed_in = login(admin, "supervisor", permanent);
            EXPECT_EQ(data(signed_in).at("kind"), "full");
            EXPECT_EQ(admin.csrf.size(), 43u);
            EXPECT_EQ(signed_in->getHeader("cache-control"), "no-store");
            const Json dashboard = {{"device_id", "station-main"}};
            EXPECT_EQ(request("/api/monitor/dashboard", drogon::Post, dashboard, admin, false)
                          ->statusCode(),
                      403);
            auto overview = request("/api/monitor/dashboard", drogon::Post, dashboard, admin);
            ASSERT_EQ(overview->statusCode(), 200) << overview->body();
            EXPECT_EQ(data(overview).at("station_device_id"), "station-main");
#ifdef EMS_TEST_SHM
            const auto first = data(overview).at("metrics");
            EXPECT_EQ(first.at("grid").at("value"), -1.6);
            EXPECT_EQ(first.at("storage").at("value"), -2.4);
            publish(true);
            auto next = request("/api/monitor/dashboard", drogon::Post, dashboard, admin);
            ASSERT_EQ(next->statusCode(), 200) << next->body();
            const auto second = data(next).at("metrics");
            EXPECT_EQ(second.at("grid").at("value"), 1.8);
            EXPECT_EQ(second.at("storage").at("value"), 3.2);
#endif
            const Json alarms = {{"view", "active"}, {"page", 1}, {"page_size", 8}};
            EXPECT_EQ(request("/api/strategy/query", drogon::Post, Json::object(), admin, false)
                          ->statusCode(),
                      403);
            auto workspace = request("/api/strategy/query", drogon::Post, Json::object(), admin);
            EXPECT_EQ(workspace->statusCode(), 200);
            auto settings = data(workspace).at("settings");
            auto plan = settings.at("plan");
            plan["name"] = "工作日";
            auto saved = request("/api/strategy/configure", drogon::Post,
                                 {{"domain", data(workspace).at("domain")},
                                  {"kind", "configure"},
                                  {"config_revision",
                                   Json::parse(workspace->body()).at("meta").at("config_revision")},
                                  {"expected_control", nullptr},
                                  {"request_id", "12345678-abcd-4321-0000"},
                                  {"section", "plan"},
                                  {"value", plan}},
                                 admin);
            EXPECT_EQ(saved->statusCode(), 200);
            EXPECT_EQ(data(saved).at("settings").at("plan"), plan);
            EXPECT_EQ(data(saved).at("settings").at("avc"), settings.at("avc"));
            EXPECT_EQ(request("/api/alarms/query", drogon::Get, {}, admin)->statusCode(), 405);
            EXPECT_EQ(
                request("/api/alarms/query", drogon::Post, alarms, admin, false)->statusCode(),
                403);
            const auto alarm_page = request("/api/alarms/query", drogon::Post, alarms, admin);
            ASSERT_EQ(alarm_page->statusCode(), 200);
            EXPECT_EQ(data(alarm_page).at("total"), 0);
            const auto missing_alarm =
                request("/api/alarms/detail", drogon::Post, {{"alarm_id", "missing"}}, admin);
            EXPECT_EQ(missing_alarm->statusCode(), 404);
            EXPECT_EQ(Json::parse(missing_alarm->body()).at("error").at("reason"),
                      "alarm_not_found");
            EXPECT_EQ(request("/api/users/list", drogon::Post, Json::object(), admin, false)
                          ->statusCode(),
                      403);
            EXPECT_EQ(request("/api/users/list", drogon::Post, Json::object(), admin)->statusCode(),
                      200);
            EXPECT_EQ(request("/api/users/list", drogon::Post, Json::object(), admin, true,
                              "http://127.0.0.1:5173")
                          ->statusCode(),
                      200);
            auto page = drogon::HttpRequest::newHttpRequest();
            page->setPath("/admin/devices/example/basic");
            page->addHeader("Accept", "text/html");
            auto shell = client->sendRequest(page, 10);
            ASSERT_EQ(shell.first, drogon::ReqResult::Ok);
            EXPECT_EQ(shell.second->statusCode(), 200);
            EXPECT_NE(shell.second->body().find("EMS test shell"), std::string_view::npos);

            for (const auto* route : {"/alarms", "/history"}) {
                page->setPath(route);
                auto frontend = client->sendRequest(page, 10);
                ASSERT_EQ(frontend.first, drogon::ReqResult::Ok);
                EXPECT_EQ(frontend.second->statusCode(), 200);
                EXPECT_NE(frontend.second->body().find("EMS test shell"), std::string_view::npos);
            }

            page->setPath("/api/unknown-route");
            auto unknown = client->sendRequest(page, 10);
            ASSERT_EQ(unknown.first, drogon::ReqResult::Ok);
            EXPECT_EQ(unknown.second->statusCode(), 404);
            auto create = request("/api/users/create", drogon::Post,
                                  {{"username", "http_observer"},
                                   {"display_name", "观察员"},
                                   {"temporary_password", initial},
                                   {"status", "enabled"}},
                                  admin);
            ASSERT_EQ(create->statusCode(), 201);
            auto user = data(create);
            EXPECT_EQ(user.at("role_code"), "observer");
            EXPECT_FALSE(user.contains("password_hash"));
            EXPECT_FALSE(user.contains("temporary_password"));
            auto restricted = login(observer, "http_observer", initial);
            EXPECT_EQ(data(restricted).at("kind"), "password_change");
            EXPECT_EQ(request("/api/profile/me", drogon::Get, {}, observer)->statusCode(), 403);
            EXPECT_EQ(
                request("/api/auth/reauthenticate", drogon::Post, {{"password", initial}}, observer)
                    ->statusCode(),
                403);
            auto changed =
                request("/api/auth/password/complete", drogon::Post,
                        {{"old_password", initial}, {"new_password", permanent}}, observer);
            ASSERT_EQ(changed->statusCode(), 200);
            EXPECT_TRUE(data(changed).at("reauthentication_required"));
            EXPECT_EQ(request("/api/auth/session", drogon::Get, {}, observer)->statusCode(), 401);
            login(observer, "http_observer", permanent);
            EXPECT_EQ(
                request("/api/users/list", drogon::Post, Json::object(), observer)->statusCode(),
                403);
            EXPECT_EQ(
                request("/api/channels/list", drogon::Post, Json::object(), observer)->statusCode(),
                403);
            auto profile = request("/api/profile/update", drogon::Post,
                                   {{"display_name", "新的观察员"}}, observer);
            ASSERT_EQ(profile->statusCode(), 200);
            EXPECT_EQ(data(profile).at("display_name"), "新的观察员");
            user = data(request("/api/users/detail", drogon::Post,
                                {{"user_id", user.at("user_id")}}, admin));
            auto access = request(
                "/api/users/set-access", drogon::Post,
                {{"user_id", user.at("user_id")},
                 {"expected_edit_token", user.at("edit_token")},
                 {"role_code", "operator"},
                 {"scope_mode", "selected"},
                 {"scopes",
                  Json::array({{{"station_id", "station-main"}, {"device_root_id", nullptr}}})}},
                admin);
            ASSERT_EQ(access->statusCode(), 200);
            user = data(access);
            EXPECT_EQ(request("/api/auth/session", drogon::Get, {}, observer)->statusCode(), 401);
            auto granted = login(observer, "http_observer", permanent);
            EXPECT_EQ(data(granted).at("user").at("role_code"), "operator");
            auto reset = request("/api/users/reset-password", drogon::Post,
                                 {{"user_id", user.at("user_id")},
                                  {"expected_edit_token", user.at("edit_token")},
                                  {"temporary_password", "ResetSafe!2026"}},
                                 admin);
            ASSERT_EQ(reset->statusCode(), 200);
            EXPECT_EQ(request("/api/profile/me", drogon::Get, {}, observer)->statusCode(), 401);
            EXPECT_EQ(data(login(observer, "http_observer", "ResetSafe!2026")).at("kind"),
                      "password_change");
            EXPECT_EQ(
                request("/api/auth/logout", drogon::Post, Json::object(), observer)->statusCode(),
                200);
            EXPECT_EQ(
                request("/api/auth/logout", drogon::Post, Json::object(), anonymous)->statusCode(),
                200);
            auto policy = data(request("/api/users/security-settings", drogon::Get, {}, admin));
            policy["expected_edit_token"] = policy.at("edit_token");
            policy.erase("edit_token");
            policy["login_notice"] = "通知\n请妥善保管密码";
            EXPECT_EQ(request("/api/users/security-settings/update", drogon::Post, policy, admin)
                          ->statusCode(),
                      200);
            EXPECT_EQ(data(request("/api/auth/login-options", drogon::Get, {}, anonymous))
                          .at("login_notice"),
                      "通知\n请妥善保管密码");
        } catch (const std::exception& e) {
            ADD_FAILURE() << e.what();
        }
    });
    run_web_with_database(options, db, identity);
    client_thread.join();
}

TEST(IdentityCodec, UnicodeLengthWeakPasswordAndCryptoBounds) {
    std::string name;
    for (int i = 0; i < 64; ++i) name += "陈";
    EXPECT_EQ(identity_text({{"name", name}}, "name", 64), name);
    EXPECT_THROW(identity_text({{"name", name + "陈"}}, "name", 64), ApiError);
    EXPECT_THROW(identity_text({{"name", std::string("\xc0\xaf", 2)}}, "name", 64), ApiError);
    EXPECT_THROW(validate_password("Password123!", "somebody", 12), ApiError);
    EXPECT_FALSE(verify_password("secret", "$argon2id$v=19$m=999999999,t=3,p=1$broken$broken"));
    EXPECT_EQ(random_csrf().size(), 43u);
    EXPECT_EQ(hmac_sha256("key", "The quick brown fox jumps over the lazy dog"),
              "f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8");
}

TEST(IdentityHost, KeyCreationNeverOverwritesExistingKey) {
    auto path = std::filesystem::temp_directory_path() / random_token();
    create_identity_key(path.u8string());
    auto key = load_identity_key(path.u8string());
    EXPECT_EQ(key.size(), 64u);
    EXPECT_THROW(create_identity_key(path.u8string()), std::exception);
    EXPECT_EQ(load_identity_key(path.u8string()), key);
    std::filesystem::remove(path);
}
}  // namespace
}  // namespace ems::web
