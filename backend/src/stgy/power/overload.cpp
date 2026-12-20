#include <algorithm>
#include <cmath>
#include <set>

#include "power.h"
#include "stgy/dispatch/dispatch.h"

namespace ems::strategy::power {
namespace {
template <class F>
void transformers(const Json& v, F visit) {
    visit(v);

    if (v.at("parallel") == true)
        for (auto& t : v.at("others")) visit(t);
}
}  // namespace

void validate_overload(const Json& v, const Json& s) {
    const auto& meters = s.at("power").at("meters");
    bool parallel = v.at("parallel");
    check(!meters.empty(), "power_meter_unbound");
    check(parallel ? meters.size() > 2 && v.at("others").size() + 2 == meters.size()
                   : v.at("others").empty(),
          "invalid_parallel_binding");
    std::set<std::string> seen;

    transformers(v, [&](const Json& t) {
        check(t.is_object() && (&v == &t || t.size() == 3) && t.at("meter").is_string() &&
                  t.at("capacity").is_number() && t.at("capacity") > 0 && t.at("capacity") <= 1e8 &&
                  t.at("factor").is_number() && t.at("factor") > 0 && t.at("factor") <= 1,
              "invalid_overload");
        check(has(meters, t.at("meter")) && seen.insert(t.at("meter").get<std::string>()).second &&
                  (parallel != (t.at("meter") == meters.front().at("value"))),
              "invalid_parallel_binding");
    });
}

double overload(const Json& s, const Input& in, double actual) {
    auto& v = s.at("settings").at("overload");
    if (v.at("enabled") != true) return -inf;

    validate_overload(v, s);
    double lower = -inf;

    transformers(v, [&](const Json& t) {
        double load = in.grid, share = 1.;
        if (v.at("parallel") == true) {
            const auto id = t.at("meter").get<std::string>();
            load = in.loads.at(id);
            share = s.at("shares").at(id);
        }

        double cap = t.at("capacity").get<double>() * t.at("factor").get<double>();
        lower = std::max(lower, actual + in.pv_drop + (load - cap) / share);
    });

    return lower;
}
}  // namespace ems::strategy::power
