#pragma once

#include <memory>
#include <span>
#include <vector>

#include "netdesign/instance.hpp"

class Highs;

namespace netdesign {

/// The second-stage cost Q_s(y) of one scenario and the Benders optimality cut it gives:
///   Q_s(y') >= constant + sum_i coef[i] * y'_i   for every y', with equality at the y that was solved.
struct ScenarioResult {
    double cost = 0.0;         // Q_s(y): transport plus third-party cost, $ per year
    double unmet = 0.0;        // pallets bought from a third party, sum_j z_js
    double constant = 0.0;     // sum_j d_js v_js
    std::vector<double> coef;  // u_i w_is + sum_j d_js t_ijs, one per site (<= 0)
    std::vector<double> flow;  // pallets through each site, sum_j x_ijs
};

/// The transportation LP of docs/plan.md for one scenario and a fixed design (constraints (1)-(3)), kept in one
/// HiGHS object so that each new design or scenario starts from the previous basis.
///
/// Columns: x_ij (site-major), then z_j. Rows: demand (1) for every city, then capacity (2) for every site.
/// The linking constraint (3), x_ij <= d_js y_i, is a column upper bound, so its dual is the reduced cost of x_ij.
/// y may be fractional (the Benders LP phase); cuts stay valid.
class SecondStage {
public:
    explicit SecondStage(const Instance& instance);
    ~SecondStage();
    SecondStage(SecondStage&&) noexcept;
    SecondStage& operator=(SecondStage&&) noexcept;
    SecondStage(const SecondStage&) = delete;
    SecondStage& operator=(const SecondStage&) = delete;

    /// Solves scenario s for design y (values in [0, 1]). Throws std::runtime_error if HiGHS fails.
    [[nodiscard]] ScenarioResult solve(std::span<const double> y, int s);

private:
    const Instance* inst_;
    std::unique_ptr<Highs> highs_;
    std::vector<int> x_cols_;
    std::vector<int> demand_rows_;
    std::vector<int> capacity_rows_;
};

/// Summary of a design over all scenarios of an instance.
struct Evaluation {
    double fixed_cost = 0.0;            // sum_i f_i y_i
    double expected_second = 0.0;       // sum_s p_s Q_s(y)
    double expected_unmet = 0.0;        // pallets per year bought from third parties, expected
    std::vector<double> scenario_cost;  // f.y + Q_s(y) for every scenario
    std::vector<double> expected_flow;  // pallets per year through each site, expected
    [[nodiscard]] double total() const { return fixed_cost + expected_second; }
};

/// Solves every scenario for design y on `threads` std::jthread workers (each with its own SecondStage).
/// results[s] receives scenario s. Scenario s always goes to worker s % threads.
void solve_scenarios(std::span<SecondStage> workers, std::span<const double> y, std::vector<ScenarioResult>& results,
                     int num_scenarios);

/// Expected cost of a 0/1 design over all scenarios of `instance`.
[[nodiscard]] Evaluation evaluate(const Instance& instance, const Design& design, int threads = 1);

/// Probability-weighted sum of the cuts in `results`: the single (aggregated) cut.
[[nodiscard]] ScenarioResult aggregate(const Instance& instance, const std::vector<ScenarioResult>& results);

}  // namespace netdesign
