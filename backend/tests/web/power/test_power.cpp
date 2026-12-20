#include <gtest/gtest.h>

#include <fstream>

#include "stgy/bindings.h"
#include "stgy/power/power.h"

namespace ems::strategy {
namespace {
constexpr Millis now = 1780272000000;

struct Power : testing::Test {
    Json s = initial("pcc");
    Input in{20, 1000, 500, 0,
             0,  now,  now, {{"pcs", "p", "q", 0, 0, 55, -100, 100, -100, 100, 100, 100}}};
    Json& c = s["settings"];
    Json& target = c["plan"]["periods"];
    Json site;

    void SetUp() override {
        std::ifstream file(EMS_STRATEGY_EXAMPLE);
        file >> site;
        auto& d = site["domains"][0];
        d["rated_kw"] = 100;
        d["soc_recharge_kw"] = 8;
        d["transformers"] = Json::array({{{"meter", "a"}, {"label", "T1"}, {"share", 0.4}},
                                         {{"meter", "b"}, {"label", "T2"}, {"share", 0.6}}});
        d["emergency"] = {{"device", "switch"}, {"port", "DI1"},  {"contact", "closed"},
                          {"label", "急停"},    {"mode", "stop"}, {"point", "di1"}};
        d["lc_online"] = "lc";
        validate_site(site);
        bind_domain(s, d);
        s["online"]["lcLoss"] = true;
        s["control"] = "plan";
        c["plan"]["enabled"] = true;
        target = Json::array({{{"start", 0}, {"end", 1440}, {"power", 30}}});
    }
};

TEST_F(Power, GridBoundsSurviveDisabledDemandAndExport) {
    auto& v = c["limits"];

    v.update(Json{{"purchase", "limited"},
                  {"purchaseMax", 10},
                  {"feed", "limited"},
                  {"feedUnit", "%"},
                  {"feedMax", 5},
                  {"external", true},
                  {"externalKw", 20}});

    validate("limits", v, s);
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, 26);
    target[0]["power"] = -80;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, 10);
    in.grid = -20;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, -30);
    target[0]["power"] = 30;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, -14);
    auto protection = c.at("export");
    protection.update(Json{{"enabled", true}, {"margin", 11}});
    EXPECT_THROW(validate("export", protection, s), std::invalid_argument);
    v["phase"] = "phase";
    EXPECT_THROW(validate("limits", v, s), std::invalid_argument);
    v["phase"] = "total";
    s["power"]["ratedKw"] = nullptr;
    EXPECT_THROW(validate("limits", v, s), std::invalid_argument);
}

TEST_F(Power, ParallelLoadUsesTightestTransformerAndRequiresUniqueBindings) {
    auto& v = c["overload"];
    v.update(Json{
        {"enabled", true}, {"parallel", true}, {"meter", "a"}, {"capacity", 100}, {"factor", 0.8}});
    v["others"].push_back({{"meter", "b"}, {"capacity", 100}, {"factor", 1}});
    validate("overload", v, s);
    in.loads = {{"a", 84}, {"b", 112}};
    target[0]["power"] = -20;
    EXPECT_TRUE(advance(s, in, now).empty());
    EXPECT_NEAR(s.at("gap").get<double>(), 20, 1e-6);
    v["dynamic"] = true;
    EXPECT_NEAR(advance(s, in, now).at(0).value, 20, 1e-6);
    v["others"][0]["meter"] = "a";
    EXPECT_THROW(validate("overload", v, s), std::invalid_argument);
    site["domains"][0]["transformers"][0]["share"] = 0.2;
    EXPECT_THROW(validate_site(site), std::invalid_argument);
}

TEST_F(Power, BackupLatchesAndDoesNotOverrideBmsOrTakeOwnership) {
    auto& v = c["backup"];
    v.update(Json{
        {"enabled", true}, {"trigger", 25}, {"reserve", 35}, {"power", 50}, {"priority", 0.2}});
    validate("backup", v, s);
    in.units[0].soc = 24;
    s["control"] = nullptr;
    EXPECT_TRUE(advance(s, in, now).empty());
    s["control"] = "plan";
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, -20);
    in.units[0].soc = 30;
    in.units[0].low = -6;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, -6);
    in.units[0].soc = 35;
    EXPECT_TRUE(advance(s, in, now).empty());
    in.units[0].soc = 36;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, 30);
}

TEST_F(Power, SocHysteresisBalanceAndIslandIsolation) {
    auto& v = c["socGrid"];
    v.update(Json{{"min", 10}, {"max", 95}, {"sync", true}, {"balance", true}});
    validate("socGrid", v, s);
    c["socIsland"]["min"] = 80;
    in.units[0].soc = 5;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, -8);
    in.units[0].soc = 13;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, -8);
    in.units[0].soc = 15;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, 30);
    in.units.push_back({"pcs2", "p2", "q2", 0, 0, 60, -100, 100, -100, 100, 100, 100});
    auto commands = advance(s, in, now);
    ASSERT_EQ(commands.size(), 1u);
    EXPECT_EQ(commands.front().point, "p2");
    v["lowReset"] = 12;
    EXPECT_THROW(validate("socGrid", v, s), std::invalid_argument);
}

TEST_F(Power, InterlockRevokesAndDoesNotAutomaticallyResume) {
    auto& v = c["di"];
    v["enabled"] = true;
    validate("di", v, s);
    power::interlock(s, true, now);
    EXPECT_EQ(s["control"], nullptr);
    power::interlock(s, true, now + 1);
    power::interlock(s, false, now + 2);
    EXPECT_EQ(s["control"], nullptr);
    EXPECT_EQ(power::view(s, now + 2)["events"]["di"].size(), 2u);
    EXPECT_EQ(power::view(s, now + 4000)["emergency"], nullptr);
    v["mode"] = "trip";
    EXPECT_THROW(validate("di", v, s), std::invalid_argument);
}

TEST_F(Power, ConnectionLossRampsAndRecordsEdges) {
    auto& v = c["lcLoss"];
    v["enabled"] = true;
    v["ramp"] = 2;
    validate("lcLoss", v, s);
    s["online"]["lcLoss"] = false;
    in.units[0].actual = 20;
    EXPECT_DOUBLE_EQ(advance(s, in, now).at(0).value, 10);
    EXPECT_DOUBLE_EQ(advance(s, in, now + 1000).at(0).value, 0);
    s["online"]["lcLoss"] = true;
    EXPECT_DOUBLE_EQ(advance(s, in, now + 2000).at(0).value, 30);
    EXPECT_EQ(s["power"]["events"]["fault"].size(), 2u);
    v["action"] = "stop";
    EXPECT_THROW(validate("lcLoss", v, s), std::invalid_argument);
}

TEST_F(Power, DispatchLossCountsInterruptionsOnlyWithinWindowAndHonorsTakeover) {
    c["dispatch"]["channel"] = "scheduler";
    s["channels"]["dispatch"] = Json::array({{{"value", "scheduler"}, {"label", "调度"}}});
    auto& v = c["dispatchLoss"];
    v.update(Json{{"enabled", true}, {"timeout", 500}, {"count", 2}, {"window", 3}});
    s["beats"]["dispatch"] = {{"id", "scheduler"}, {"time", now}};
    in.units[0].actual = 20;
    EXPECT_DOUBLE_EQ(advance(s, in, now + 500).at(0).value, 30);
    s["beats"]["dispatch"]["time"] = now + 600;
    advance(s, in, now + 600);
    EXPECT_DOUBLE_EQ(advance(s, in, now + 1100).at(0).value, 30);
    EXPECT_EQ(s["power"]["peers"]["dispatchLoss"]["count"], 2);
    s["control"] = "dispatch";
    EXPECT_DOUBLE_EQ(advance(s, in, now + 1200).at(0).value, 0);
    s["beats"]["dispatch"]["time"] = now + 5000;
    in.time = now + 5000;
    EXPECT_TRUE(advance(s, in, now + 5000).empty());
    EXPECT_EQ(s["power"]["peers"]["dispatchLoss"]["count"], 0);
    EXPECT_EQ(s["power"]["events"]["fault"].size(), 2u);
}

TEST_F(Power, TelemetryKeepsBoundedBucketsAndMasksStaleData) {
    for (int i = 0; i < 300; i++) {
        in.time = now + i * 60000;
        advance(s, in, in.time);
    }

    auto p = power::view(s, in.time);
    EXPECT_EQ(p.at("grid").size(), 241u);
    EXPECT_EQ(p.at("loads").at("pcc-active"), p.at("grid"));
    EXPECT_EQ(p.at("units").front().at("soc"), 55);
    auto stale = power::view(s, in.time + 3001);
    EXPECT_EQ(stale["grid"].back()["actual"], nullptr);
    EXPECT_EQ(stale["rechargePower"], nullptr);
    EXPECT_TRUE(stale["peers"].empty());
    EXPECT_EQ(s["power"]["grid"].back()["actual"], 20);
}
}  // namespace
}  // namespace ems::strategy
