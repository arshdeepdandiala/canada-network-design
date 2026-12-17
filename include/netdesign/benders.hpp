#pragma once

#include <vector>

#include "netdesign/instance.hpp"
#include "netdesign/solve.hpp"

namespace netdesign {

struct BendersOptions {
    bool multi_cut = true;     // one cut per scenario per iteration; false: one aggregated cut
    bool lp_phase = true;      // first solve the master as an LP until its bound stalls (McDaniel and Devine 1977)
    int threads = 1;           // std::jthread workers for the scenario LPs
    double gap = 1e-4;         // stop when (upper - lower) / upper is at most this
    double time_limit = 3600;  // seconds
    int max_iterations = 10000;
    double lp_phase_stall = 1e-5;  // LP phase ends when the bound improves by less than this, relatively
    bool verbose = false;
};

/// One line of the Benders log.
struct BendersProgress {
    int iteration = 0;
    double seconds = 0.0;
    bool integer_phase = false;
    double lower = 0.0;  // master objective: a lower bound once the master is solved as a MIP
    double upper = 0.0;  // best design evaluated so far
    int cuts_added = 0;
};

/// Benders decomposition of the two-stage model (docs/plan.md, section 4): a master over the open/close
/// decisions y and one estimate theta_s per scenario, and the scenario transportation LPs as subproblems.
/// The master is re-solved by HiGHS after each round of cuts; the incumbent is passed back as a start.
[[nodiscard]] SolveResult solve_benders(const Instance& instance, const BendersOptions& options = {},
                                        std::vector<BendersProgress>* history = nullptr);

}  // namespace netdesign
