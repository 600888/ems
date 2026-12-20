#include <gtest/gtest.h>

#include <fstream>

#include "stgy/bindings.h"
#include "stgy/strategy.h"

namespace ems::strategy {
namespace {
constexpr Millis now = 1780272000000;

struct Strategy : testing::Test {
    Json s = initial("pcc");
    Input in{20, 1000, 500, 0,
             0,  now,  now, {{"pcs", "p", "q", 0, 0, 55, -100, 100, -100, 100, 100, 100}}};

    void SetUp() override {
        s["zone"] = "UTC";
        s["control"] = "plan";
        auto& plan = s["settings"]["plan"];
        plan["enabled"] = true;
        plan["periods"] = Json::array({{{"start", 0}, {"end", 1440}, {"power", 30}}});
    }
};

TEST_F(Strategy, ExportPriorityAndDynamicBounds) {
    auto& e = s["settings"]["export"];
    e["enabled"] = true;
    e["margin"] = 5;
    e["charge"] = true;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, 15);
    in.pv_rise = 20;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, -5);
    in.units[0].low = 0;
    EXPECT_TRUE(advance(s, in, now).empty());
    in.units.push_back(in.units[0]);
    EXPECT_THROW(advance(s, in, now), std::invalid_argument);
}

TEST_F(Strategy, WindowPersistsAndHandlesCounterReset) {
    auto& d = s["settings"]["demand"];
    d["limit"] = 20;
    d["enabled"] = true;
    d["lead"] = 0;
    d["discharge"] = true;
    in.grid = 50;
    s["settings"]["plan"]["periods"][0]["power"] = 0;
    EXPECT_NEAR(advance(s, in, now).at(0).value, 30, 0.01);
    in.energy += 5;
    in.energy_time = in.time = now + 60000;
    s = Json::parse(s.dump());
    EXPECT_DOUBLE_EQ(advance(s, in, in.time).at(0).value, 50);
    in.energy = 1;
    EXPECT_THROW(advance(s, in, in.time), std::invalid_argument);
}

TEST_F(Strategy, ManualBoundsAndExpiry) {
    s["settings"]["export"]["enabled"] = true;
    advance(s, in, now);
    auto m = s["settings"]["manual"];
    m["direction"] = "discharge";
    m["power"] = 50;
    m["reason"] = "test";
    m["minutes"] = 1;
    Json b = {{"manual", m}, {"source", "manual"}, {"reason", "test"}};
    EXPECT_THROW(control(s, b, "user", now), std::invalid_argument);
    b["manual"]["power"] = 10;
    control(s, b, "user", now);
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, 10);
    expire(s, now + 60000);
    EXPECT_EQ(s.at("control"), "plan");
    EXPECT_TRUE(s.at("task").is_null());
}

TEST_F(Strategy, IndependentRemoteChannelsAndExpiry) {
    s["control"] = "grid";
    advance(s, in, now);

    for (auto k : {"agc", "avc"}) {
        auto& c = s["settings"][k];
        c["enabled"] = true;
        c["channel"] = "master";
        c["min"] = -80;
        c["max"] = 80;
        s["routes"].push_back({{"id", "master"}, {"actor", "north"}, {"section", k}});
        Json b = {{"section", k},
                  {"sent_at", now},
                  {"channel", "master"},
                  {"power", std::string(k) == "agc" ? 20 : -30}};
        EXPECT_THROW(receive(s, b, "other", now), std::invalid_argument);
        receive(s, b, "north", now);
        EXPECT_THROW(receive(s, b, "north", now), std::invalid_argument);
    }

    auto result = advance(s, in, now);
    ASSERT_EQ(result.size(), 2u);
    EXPECT_EQ(result[0].point, "p");
    EXPECT_DOUBLE_EQ(result[0].value, 20);
    EXPECT_EQ(result[1].point, "q");
    EXPECT_DOUBLE_EQ(result[1].value, -30);
    expire(s, now + 15001);
    EXPECT_TRUE(s["remote"].empty());
}

TEST_F(Strategy, VppAndDispatchRequireExplicitTakeoverAndNewTargets) {
    advance(s, in, now);
    s["settings"]["vpp"]["platform"] = "pool";
    s["platforms"].push_back({{"value", "pool"}, {"access", "control"}});
    s["routes"].push_back({{"id", "pool"}, {"actor", "aggregator"}, {"section", "vpp"}});
    Json heartbeat = {{"section", "vpp"}, {"sent_at", now}, {"channel", "pool"}};
    receive(s, heartbeat, "aggregator", now);
    EXPECT_EQ(s["control"], "plan");
    control(s, {{"source", "vpp"}, {"platform", "pool"}}, "operator", now);
    heartbeat["sent_at"] = now + 1;
    heartbeat["power"] = 25;
    receive(s, heartbeat, "aggregator", now + 1);
    EXPECT_DOUBLE_EQ(advance(s, in, now + 1).at(0).value, 25);
    s["settings"]["dispatch"]["channel"] = "schedule";
    s["settings"]["dispatch"]["format"] = "schedule";
    s["routes"].push_back({{"id", "schedule"}, {"actor", "scheduler"}, {"section", "dispatch"}});
    Json schedule = {{"section", "dispatch"}, {"sent_at", now + 2}, {"channel", "schedule"}};
    receive(s, schedule, "scheduler", now + 2);
    control(s, {{"source", "dispatch"}}, "operator", now + 2);
    EXPECT_TRUE(s["remote"].empty());
    schedule["sent_at"] = now + 3;
    schedule["periods"] = Json::array({{{"start", 0}, {"end", 1440}, {"power", -20}}});
    receive(s, schedule, "scheduler", now + 3);
    EXPECT_DOUBLE_EQ(advance(s, in, now + 3).at(0).value, -20);
    expire(s, now + 16000);
    EXPECT_TRUE(s["remote"].empty());
}

TEST_F(Strategy, LinearInterpolationAndMissingPeriods) {
    auto& periods = s["settings"]["plan"]["periods"];
    periods[0]["end"] = 60;
    periods.push_back({{"start", 60}, {"end", 120}, {"power", -30}});
    EXPECT_EQ(plan_value(periods, 30, true), 0);
    EXPECT_EQ(plan_value(periods, 30, false), 30);
    EXPECT_TRUE(plan_value(periods, 120, false).is_null());
}

TEST_F(Strategy, SiteBindingsCheckQualityPermissionAndUnits) {
    std::ifstream file(EMS_STRATEGY_EXAMPLE);
    Json cfg;
    file >> cfg;
    validate_site(cfg);
    cfg["enable_output"] = true;
    EXPECT_THROW(validate_site(cfg), std::invalid_argument);
    auto& d = cfg["domains"][0];
    d["commissioned"] = true;
    validate_site(cfg);
    bind_domain(s, d);
    s["cycleMs"] = 1000;
    database::DeviceConfigRecords records;
    Json data;

    auto put = [&](const std::string& id, const std::string& unit, double v) {
        database::CfgPointYcRow p;
        p.point_id = p.code = id;
        p.unit = unit;
        p.owner_device_id = "example-pcs";
        records.points_yc.push_back(p);
        data[id] = v;
    };

    for (auto id : {"grid-connected", "pcs-remote", "pcs-fault", "bms-fault", "bms-charge-allowed",
                    "bms-discharge-allowed"}) {
        database::CfgPointYxRow p;
        p.point_id = id;
        records.points_yx.push_back(p);
        data[id] = std::string(id).find("fault") == std::string::npos;
    }

    for (auto id : {"pcs-active", "pcc-active", "pcs-charge-max", "pcs-discharge-max",
                    "bms-charge-max", "bms-discharge-max", "pv-actual", "pv-upper", "pv-lower"})
        put(id, "kW", 50);

    put("pcs-reactive", "kvar", 0);
    put("pcs-reactive-low", "kvar", -100);
    put("pcs-reactive-high", "kvar", 100);
    put("bms-soc", "%", 10);

    for (auto id : {"pcs-active", "pcs-reactive"}) {
        database::CfgPointYtRow p;
        p.point_id = std::string(id) + "-set";
        p.owner_device_id = "example-pcs";
        p.feedback_json = Json::array({{{"point_code", id}}}).dump();
        p.unit = std::string(id) == "pcs-active" ? "kW" : "kvar";
        records.points_yt.push_back(p);
    }

    int quality = 0;

    Reader reader = [&](const std::string&, const std::string& id) {
        return Json{{"quality", quality}, {"timestamp", now}, {"value", data.at(id)}};
    };

    EXPECT_DOUBLE_EQ(strategy::sample(s, d, records, reader, now).units.at(0).high, 0);
    data["bms-soc"] = 11;
    EXPECT_DOUBLE_EQ(strategy::sample(s, d, records, reader, now).units.at(0).high, 0);
    data["bms-soc"] = 35;
    EXPECT_DOUBLE_EQ(strategy::sample(s, d, records, reader, now).units.at(0).high, 50);
    quality = 1;
    EXPECT_THROW(strategy::sample(s, d, records, reader, now), std::invalid_argument);
    quality = 0;
    EXPECT_THROW(strategy::sample(s, d, records, reader, now + 4000), std::invalid_argument);
    data["pcs-fault"] = true;
    EXPECT_THROW(strategy::sample(s, d, records, reader, now), std::invalid_argument);
    data["pcs-fault"] = false;

    d["emergency"] = {{"device", "switch"},
                      {"port", "DI1"},
                      {"contact", "closed"},
                      {"label", "急停"},
                      {"mode", "stop"},
                      {"point", "di1"},
                      {"inverter_stopped", "pcs-fault"}};

    database::CfgPointYxRow di;
    di.point_id = "di1";
    di.owner_device_id = "switch";
    records.points_yx.push_back(di);
    bind_domain(s, d);
    s["settings"]["di"]["enabled"] = true;
    data["di1"] = true;
    EXPECT_THROW(strategy::sample(s, d, records, reader, now), std::invalid_argument);
    EXPECT_EQ(s["control"], nullptr);
    EXPECT_EQ(s["power"]["emergency"]["inverter"], "未停机");
    data["di1"] = false;
    EXPECT_NO_THROW(strategy::sample(s, d, records, reader, now));
    EXPECT_EQ(s["control"], nullptr);
    data["grid-connected"] = false;
    EXPECT_THROW(strategy::sample(s, d, records, reader, now), std::invalid_argument);
    EXPECT_EQ(s["power"]["gridConnected"], false);
    data["grid-connected"] = true;
    records.points_yc.front().unit = "MW";
    EXPECT_THROW(strategy::sample(s, d, records, reader, now), std::invalid_argument);
}

TEST_F(Strategy, SolarLimitDoesNotRelaxStorageBeforeFeedback) {
    auto& e = s["settings"]["export"];
    e["enabled"] = e["pv"] = e["charge"] = true;
    e["margin"] = 5;
    in.grid = -10;
    in.units.front().low = 0;
    in.solar = {"pv", 80, 80, 0, 100, 10};
    auto orders = advance(s, in, now);
    ASSERT_EQ(orders.size(), 1u);
    EXPECT_EQ(orders[0].point, "pv");
    EXPECT_DOUBLE_EQ(orders[0].value, 70);
    EXPECT_EQ(s["exportGap"], 15);
}
}  // namespace
}  // namespace ems::strategy
