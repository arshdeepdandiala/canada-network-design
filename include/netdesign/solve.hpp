#pragma once

#include <string>
#include <vector>

#include "netdesign/instance.hpp"

namespace netdesign {

/// What a solver returns. objective and bound are expected annual cost, $; gap = (objective - bound) / objective.
struct SolveResult {
    Design design;
    double objective = 0.0;
    double bound = 0.0;
    double seconds = 0.0;
    std::string status;
    long long nodes = 0;      // branch-and-bound nodes (full MILP)
    int iterations = 0;       // Benders iterations
    long long lp_solves = 0;  // second-stage LPs solved (Benders) or designs evaluated (brute force)
    [[nodiscard]] double gap() const { return objective > 0 ? (objective - bound) / objective : 0.0; }
};

struct MilpOptions {
    bool strong = true;        // add the linking rows x_ijs <= d_js y_i, constraint (3)
    double time_limit = 3600;  // seconds
    double mip_gap = 1e-4;     // relative gap at which HiGHS stops
    int threads = 1;           // HiGHS threads
    bool verbose = false;
};

/// The extensive form of the two-stage model (docs/plan.md, section 3) solved by HiGHS branch and cut.
[[nodiscard]] SolveResult solve_extensive(const Instance& instance, const MilpOptions& options = {});

/// Evaluates all 2^|I| designs exactly and returns the best. For small instances only (|I| <= 16).
[[nodiscard]] SolveResult brute_force(const Instance& instance, int threads = 1);

}  // namespace netdesign
