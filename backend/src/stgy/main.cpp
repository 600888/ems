#include <common/core/time.h>
#include <rtdb/client/point_client.h>
#include <rtdb/model/configuration_catalog.h>

#include <atomic>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

#include "runner.h"

namespace {
using namespace ems;
using namespace ems::strategy;
volatile std::sig_atomic_t stopped = 0;

void stop(int) { stopped = 1; }

template <class T>
T require(core::Result<T> result) {
    if (!core::is_ok(result)) throw std::runtime_error(core::error_of(result).message);
    return std::move(std::get<0>(result));
}

struct Adapter {
    database::MySqlDatabaseContext db;
    std::string path, scope, endpoint;
    database::DeviceConfigRecords records;
    std::shared_ptr<rtdb::PointClient> points;
    std::shared_ptr<rtdb::CommandClient> commands;
    Millis loaded = -1;
    core::CallContext ctx;

    void connect() {
        if (!commands)
            commands = require(
                rtdb::CommandClient::open(path, {rtdb::ScopeKind::Station, scope}, endpoint, ctx));
    }

    Input measure(database::ITransaction& tx, Json& s, const Json& domain, Millis now) {
        auto revision = s.at("revision").get<Millis>();
        if (!points || loaded != revision) {
            points.reset();
            records = require(db.device_config->load_configuration(tx, ctx));
            auto catalog = require(rtdb::configuration_catalog(records));
            check(catalog->configVersion() == std::to_string(revision),
                  "strategy_catalog_mismatch");
            points = require(rtdb::PointClient::open(path, catalog, ctx));
            loaded = revision;
        }

        auto input = strategy::sample(
            s, domain, records,
            [&](const std::string& type, const std::string& id) {
                return Json::parse(require(points->readPointJson(type, id, ctx)));
            },
            now);
        if (s.at("armed") == true) {
            connect();

            for (auto& id : s.at("outputs")) {
                auto device = require(commands->resolveDevice(id, revision, ctx));
                check(!device.empty(), "collector_not_ready");
            }
        }

        return input;
    }

    std::string status(database::ITransaction& tx, const Order& order) {
        auto row = require(db.collector_commands->find(tx, scope, order.id, false, ctx));
        if (row) {
            check(row->point_id == order.point && row->config_revision == order.revision &&
                      row->value == order.value,
                  "command_identity_conflict");
            return row->status;
        }

        connect();
        auto r = commands->readCommand(order.id, ctx);
        if (!core::is_ok(r)) return "Unknown";

        const auto& record = core::value_of(r);
        check(record.request.point_id == order.point &&
                  record.request.config_revision == order.revision &&
                  record.request.value == order.value,
              "command_identity_conflict");
        return record.status;
    }

    void run(const Json& cfg, const std::string& owner) {
        const int duration = cfg.at("cycle_ms");
        ctx = core::make_call_context(std::chrono::milliseconds(duration));
        Plant plant{
            [this](auto& tx, auto& s, const auto& domain, Millis now) {
                return measure(tx, s, domain, now);
            },
            [this](auto& tx, const Order& order) { return status(tx, order); },
            [this](const Order& order) {
                require(commands->submitCommand(
                    {order.id, order.point, order.value, order.revision, order.expires}, ctx));
            }};
        cycle(db, cfg, owner, plant, core::now_utc_micros() / 1000, ctx);
    }
};

int execute(int argc, char** argv) {
    std::filesystem::path file = "conf/strategy.json";
    bool once = false, validate = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--config" && i + 1 < argc)
            file = std::filesystem::u8path(argv[++i]);
        else if (arg == "--once")
            once = true;
        else if (arg == "--check")
            validate = true;
        else
            throw std::invalid_argument("usage: ems-strategy [--config file] [--check | --once]");
    }

    std::ifstream stream(file);
    check(stream.good(), "strategy_config_not_found");
    Json cfg;
    stream >> cfg;
    validate_site(cfg);

    auto path = [&](const char* key) {
        return (file.parent_path() / std::filesystem::u8path(cfg.at(key).get<std::string>()))
            .u8string();
    };

    Adapter a;
    a.path = path("rtdb_config");
    a.scope = cfg.at("scope_code").get<std::string>();
    a.endpoint = cfg.at("command_endpoint").get<std::string>();
    auto dbPath = path("database_config");
    std::cout << "ems-strategy domains=" << cfg.at("domains").size()
              << " output=" << cfg.at("enable_output") << std::endl;
    if (validate) return 0;

    std::signal(SIGINT, stop);
    std::signal(SIGTERM, stop);
    std::string owner = unique_id();
    auto interval = std::chrono::milliseconds(cfg.at("cycle_ms").get<int>());
    if (cfg.at("domains").empty()) {
        std::cout << "No commissioned domains. Standby." << std::endl;
        while (!once && !stopped) std::this_thread::sleep_for(interval);
        return 0;
    }

    auto options = require(database::load_mysql_options(dbPath));
    options.require_configuration_schema = options.require_command_schema =
        options.require_alarm_schema = true;
    a.db = require(database::connect_mysql_database(
        options, core::make_call_context(std::chrono::seconds(8))));

    do {
        auto start = std::chrono::steady_clock::now();
        try {
            a.run(cfg, owner);
        } catch (const std::exception& e) {
            std::cerr << "strategy cycle suspended: " << e.what() << std::endl;
            a.commands.reset();
            a.points.reset();
            if (once) return 1;
        }

        if (!once && !stopped) std::this_thread::sleep_until(start + interval);
    } while (!once && !stopped);

    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return execute(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "ems-strategy: " << e.what() << std::endl;
        return 1;
    }
}
