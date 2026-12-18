#include <gtest/gtest.h>

#include <algorithm>
#include <random>
#include <vector>

#include "netdesign/instance.hpp"
#include "netdesign/second_stage.hpp"

namespace netdesign {
namespace {

const std::string kSmall = std::string(ND_DATA_DIR) + "/small";

double cut_value(const ScenarioResult& r, const std::vector<double>& y) {
    double v = r.constant;
    for (std::size_t i = 0; i < y.size(); ++i) v += r.coef[i] * y[i];
    return v;
}

double total_demand(const Instance& inst, int s) {
    double t = 0.0;
    for (int j = 0; j < inst.num_cities(); ++j) t += inst.d(j, s);
    return t;
}

TEST(SecondStage, AllClosedBuysEverythingFromThirdParties) {
    const Instance inst = load_instance(kSmall);
    SecondStage sub(inst);
    const std::vector<double> y(8, 0.0);
    const ScenarioResult r = sub.solve(y, 0);
    EXPECT_NEAR(r.cost, inst.penalty * total_demand(inst, 0), 1e-6 * r.cost);
    EXPECT_NEAR(r.unmet, total_demand(inst, 0), 1e-6);
    for (double c : r.coef) EXPECT_LE(c, 1e-9);
}

TEST(SecondStage, UncapacitatedMatchesNearestOpenSite) {
    Instance inst = load_instance(kSmall);
    for (auto& site : inst.sites) site.capacity = 1e12;
    SecondStage sub(inst);
    const std::vector<double> y{1, 0, 0, 1, 0, 1, 0, 0};
    for (int s = 0; s < inst.num_scenarios(); ++s) {
        double expected = 0.0;
        for (int j = 0; j < inst.num_cities(); ++j) {
            double best = inst.penalty;
            for (int i = 0; i < inst.num_sites(); ++i) {
                if (y[static_cast<std::size_t>(i)] > 0) best = std::min(best, inst.c(i, j));
            }
            expected += best * inst.d(j, s);
        }
        EXPECT_NEAR(sub.solve(y, s).cost, expected, 1e-7 * expected);
    }
}

// The cut is tight at the design it came from, for 0/1 and fractional designs.
TEST(SecondStage, CutIsTightAtTheSolvedDesign) {
    const Instance inst = load_instance(kSmall);
    SecondStage sub(inst);
    std::mt19937 rng(3);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (int trial = 0; trial < 20; ++trial) {
        std::vector<double> y(8);
        for (auto& v : y) v = trial % 2 == 0 ? (unit(rng) < 0.5 ? 1.0 : 0.0) : unit(rng);
        const int s = trial % inst.num_scenarios();
        const ScenarioResult r = sub.solve(y, s);
        EXPECT_NEAR(cut_value(r, y), r.cost, 1e-6 * r.cost) << "trial " << trial;
    }
}

// A cut from one design never overestimates the cost of another (Benders optimality cut validity).
TEST(SecondStage, CutsAreValidLowerBoundsEverywhere) {
    const Instance inst = load_instance(kSmall);
    SecondStage sub(inst);
    std::mt19937 rng(5);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::vector<std::vector<double>> designs;
    for (int k = 0; k < 12; ++k) {
        std::vector<double> y(8);
        for (auto& v : y) v = unit(rng) < 0.4 ? 1.0 : 0.0;
        designs.push_back(y);
    }
    for (int s = 0; s < inst.num_scenarios(); ++s) {
        std::vector<ScenarioResult> results;
        for (const auto& y : designs) results.push_back(sub.solve(y, s));
        for (const auto& cut : results) {
            for (std::size_t k = 0; k < designs.size(); ++k) {
                EXPECT_LE(cut_value(cut, designs[k]), results[k].cost * (1 + 1e-7) + 1e-6);
            }
        }
    }
}

// Master solvers return y a hair outside [0, 1]; that must not make the LP infeasible.
TEST(SecondStage, ToleratesDesignsJustOutsideTheUnitBox) {
    const Instance inst = load_instance(kSmall);
    SecondStage sub(inst);
    const std::vector<double> clean{1, 0, 0, 1, 0, 1, 0, 0};
    const std::vector<double> noisy{1 + 1e-12, -1e-12, -1e-11, 1, 0, 1 + 1e-10, -1e-12, 0};
    EXPECT_NEAR(sub.solve(noisy, 0).cost, sub.solve(clean, 0).cost, 1e-6);
}

TEST(SecondStage, ThreadsGiveTheSameCosts) {
    const Instance inst = load_instance(kSmall);
    const std::vector<double> y{1, 1, 0, 1, 0, 1, 1, 0};
    std::vector<SecondStage> one;
    one.emplace_back(inst);
    std::vector<SecondStage> three;
    for (int w = 0; w < 3; ++w) three.emplace_back(inst);
    std::vector<ScenarioResult> a;
    std::vector<ScenarioResult> b;
    solve_scenarios(one, y, a, inst.num_scenarios());
    solve_scenarios(three, y, b, inst.num_scenarios());
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t s = 0; s < a.size(); ++s) EXPECT_NEAR(a[s].cost, b[s].cost, 1e-7 * a[s].cost);
}

TEST(Evaluate, TotalsAndFlows) {
    const Instance inst = load_instance(kSmall);
    const Design y = design_from_names(inst, {"Surrey", "Calgary", "Winnipeg"});
    const Evaluation e = evaluate(inst, y, 2);
    double fixed = 0.0;
    for (const auto& name : {"Surrey", "Calgary", "Winnipeg"}) {
        fixed += inst.sites[static_cast<std::size_t>(inst.site_index(name))].fixed_cost;
    }
    EXPECT_DOUBLE_EQ(e.fixed_cost, fixed);
    EXPECT_EQ(e.scenario_cost.size(), 6U);
    double mean = 0.0;
    for (double c : e.scenario_cost) mean += c / 6.0;
    EXPECT_NEAR(mean, e.total(), 1e-6 * mean);
    for (std::size_t i = 0; i < y.size(); ++i) {
        if (y[i] == 0) {
            EXPECT_NEAR(e.expected_flow[i], 0.0, 1e-6);
        }
        EXPECT_LE(e.expected_flow[i], inst.sites[i].capacity + 1e-6);
    }
}

}  // namespace
}  // namespace netdesign
