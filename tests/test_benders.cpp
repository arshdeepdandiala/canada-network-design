#include <gtest/gtest.h>

#include <string>
#include <tuple>
#include <vector>

#include "netdesign/benders.hpp"
#include "netdesign/instance.hpp"
#include "netdesign/second_stage.hpp"
#include "netdesign/solve.hpp"

namespace netdesign {
namespace {

const std::string kSmall = std::string(ND_DATA_DIR) + "/small";
const std::string kCanada = std::string(ND_DATA_DIR) + "/canada";

// (multi_cut, lp_phase, threads)
class BendersVariants : public ::testing::TestWithParam<std::tuple<bool, bool, int>> {};

TEST_P(BendersVariants, MatchesBruteForce) {
    const Instance inst = load_instance(kSmall);
    const SolveResult exact = brute_force(inst);
    BendersOptions opt;
    std::tie(opt.multi_cut, opt.lp_phase, opt.threads) = GetParam();
    opt.gap = 1e-9;
    const SolveResult r = solve_benders(inst, opt);
    EXPECT_EQ(r.status, "Optimal");
    EXPECT_NEAR(r.objective, exact.objective, 1e-6 * exact.objective);
    EXPECT_EQ(design_to_string(inst, r.design), design_to_string(inst, exact.design));
    EXPECT_LE(r.bound, r.objective + 1e-6);
    EXPECT_NEAR(evaluate(inst, r.design).total(), r.objective, 1e-6 * r.objective);
}

INSTANTIATE_TEST_SUITE_P(All, BendersVariants,
                         ::testing::Combine(::testing::Bool(), ::testing::Bool(), ::testing::Values(1, 3)),
                         [](const auto& p) {
                             return std::string(std::get<0>(p.param) ? "Multi" : "Single") +
                                    (std::get<1>(p.param) ? "LpPhase" : "NoLpPhase") + "Threads" +
                                    std::to_string(std::get<2>(p.param));
                         });

TEST(Benders, MatchesTheFullMilpOnTheCanadaInstance) {
    const Instance inst = load_instance(kCanada, 3);
    MilpOptions milp;
    milp.mip_gap = 1e-6;
    const SolveResult full = solve_extensive(inst, milp);
    BendersOptions opt;
    opt.gap = 1e-6;
    opt.threads = 2;
    const SolveResult r = solve_benders(inst, opt);
    ASSERT_EQ(full.status, "Optimal");
    ASSERT_EQ(r.status, "Optimal");
    EXPECT_NEAR(r.objective, full.objective, 1e-5 * full.objective);
}

TEST(Benders, BoundsMoveTheRightWay) {
    const Instance inst = load_instance(kCanada, 4);
    std::vector<BendersProgress> history;
    const SolveResult r = solve_benders(inst, {}, &history);
    ASSERT_FALSE(history.empty());
    for (std::size_t k = 1; k < history.size(); ++k) {
        EXPECT_GE(history[k].lower, history[k - 1].lower - 1e-6);
        EXPECT_LE(history[k].upper, history[k - 1].upper + 1e-6);
    }
    EXPECT_LE(r.gap(), 1e-4);
    EXPECT_FALSE(history.back().lower > history.back().upper * (1 + 1e-9));
}

TEST(Benders, StopsAtTheIterationLimit) {
    const Instance inst = load_instance(kCanada, 4);
    BendersOptions opt;
    opt.max_iterations = 2;
    const SolveResult r = solve_benders(inst, opt);
    EXPECT_EQ(r.iterations, 2);
    EXPECT_NE(r.status, "Optimal");
}

}  // namespace
}  // namespace netdesign
