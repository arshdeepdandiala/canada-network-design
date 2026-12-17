#include <gtest/gtest.h>

#include "netdesign/instance.hpp"
#include "netdesign/second_stage.hpp"
#include "netdesign/solve.hpp"

namespace netdesign {
namespace {

const std::string kSmall = std::string(ND_DATA_DIR) + "/small";

// Brute force over all 2^8 designs is the ground truth for the small instance.
class ExtensiveVsBruteForce : public ::testing::TestWithParam<bool> {};

TEST_P(ExtensiveVsBruteForce, SameOptimum) {
    const Instance inst = load_instance(kSmall);
    const SolveResult exact = brute_force(inst, 2);
    MilpOptions opt;
    opt.strong = GetParam();
    opt.mip_gap = 1e-9;
    const SolveResult milp = solve_extensive(inst, opt);
    EXPECT_EQ(milp.status, "Optimal");
    EXPECT_NEAR(milp.objective, exact.objective, 1e-6 * exact.objective);
    EXPECT_EQ(design_to_string(inst, milp.design), design_to_string(inst, exact.design));
    // The MILP's objective is what its design really costs.
    EXPECT_NEAR(evaluate(inst, milp.design).total(), milp.objective, 1e-6 * milp.objective);
}

INSTANTIATE_TEST_SUITE_P(StrongAndWeak, ExtensiveVsBruteForce, ::testing::Values(true, false),
                         [](const auto& p) { return p.param ? "Strong" : "Weak"; });

TEST(Extensive, MeanValueAndTodayAreSingleScenarioModels) {
    const Instance inst = load_instance(kSmall);
    for (const Instance& one : {inst.mean_value(), inst.today()}) {
        const SolveResult r = solve_extensive(one);
        EXPECT_EQ(r.status, "Optimal");
        EXPECT_NEAR(r.objective, brute_force(one).objective, 1e-4 * r.objective);
    }
}

TEST(BruteForce, RefusesLargeInstances) {
    Instance inst = load_instance(kSmall);
    inst.sites.resize(17, inst.sites[0]);
    EXPECT_THROW((void)brute_force(inst), std::invalid_argument);
}

}  // namespace
}  // namespace netdesign
