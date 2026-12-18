#include "netdesign/benders.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <stdexcept>

#include "Highs.h"
#include "netdesign/second_stage.hpp"

namespace netdesign {

namespace {

std::size_t idx(int i) {
    return static_cast<std::size_t>(i);
}

constexpr double kCutTolerance = 1e-6;  // relative violation below which a cut is not added
constexpr double kScale = 1e-6;         // the master works in millions of dollars, for better-conditioned cuts

}  // namespace

SolveResult solve_benders(const Instance& inst, const BendersOptions& opt, std::vector<BendersProgress>* history) {
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    auto elapsed = [&] { return std::chrono::duration<double>(Clock::now() - t0).count(); };

    const int n_i = inst.num_sites();
    const int n_s = inst.num_scenarios();
    const int n_theta = opt.multi_cut ? n_s : 1;

    // Master: min sum_i f_i y_i + sum_s p_s theta_s (or + theta), y in [0,1], theta >= 0 (costs are non-negative).
    Highs master;
    master.setOptionValue("output_flag", false);
    master.setOptionValue("threads", 1);
    master.setOptionValue("mip_rel_gap", 1e-9);
    {
        HighsLp lp;
        lp.num_col_ = n_i + n_theta;
        lp.num_row_ = 0;
        lp.sense_ = ObjSense::kMinimize;
        for (int i = 0; i < n_i; ++i) lp.col_cost_.push_back(kScale * inst.sites[idx(i)].fixed_cost);
        for (int t = 0; t < n_theta; ++t) lp.col_cost_.push_back(opt.multi_cut ? inst.probability[idx(t)] : 1.0);
        lp.col_lower_.assign(idx(lp.num_col_), 0.0);
        lp.col_upper_.assign(idx(n_i), 1.0);
        lp.col_upper_.resize(idx(lp.num_col_), kHighsInf);
        lp.a_matrix_.format_ = MatrixFormat::kColwise;
        lp.a_matrix_.num_col_ = lp.num_col_;
        lp.a_matrix_.start_.assign(idx(lp.num_col_) + 1, 0);
        if (master.passModel(lp) != HighsStatus::kOk) throw std::runtime_error("HiGHS rejected the Benders master");
    }
    std::vector<int> y_cols(idx(n_i));
    for (int i = 0; i < n_i; ++i) y_cols[idx(i)] = i;
    auto set_integer = [&](bool integer) {
        const std::vector<HighsVarType> types(idx(n_i), integer ? HighsVarType::kInteger : HighsVarType::kContinuous);
        master.changeColsIntegrality(n_i, y_cols.data(), types.data());
    };
    bool integer_phase = !opt.lp_phase;
    set_integer(integer_phase);

    std::vector<SecondStage> workers;
    for (int w = 0; w < std::max(1, opt.threads); ++w) workers.emplace_back(inst);
    std::vector<ScenarioResult> results;

    SolveResult best;
    best.objective = std::numeric_limits<double>::infinity();
    std::vector<double> best_theta;  // second-stage costs of the incumbent, to warm-start the master MIP
    double lower = 0.0;
    double previous_lp_lower = -1.0;

    // Solves all scenarios at y, updates the incumbent if y is 0/1, and adds the violated cuts.
    auto separate = [&](const std::vector<double>& y, const std::vector<double>& theta) {
        solve_scenarios(workers, y, results, n_s);
        best.lp_solves += n_s;
        const bool integral = std::all_of(y.begin(), y.end(), [](double v) { return v < 1e-6 || v > 1 - 1e-6; });
        if (integral) {
            double total = 0.0;
            for (int i = 0; i < n_i; ++i) total += inst.sites[idx(i)].fixed_cost * std::round(y[idx(i)]);
            for (int s = 0; s < n_s; ++s) total += inst.probability[idx(s)] * results[idx(s)].cost;
            if (total < best.objective) {
                best.objective = total;
                best.design.assign(idx(n_i), 0);
                for (int i = 0; i < n_i; ++i) best.design[idx(i)] = y[idx(i)] > 0.5 ? 1 : 0;
                best_theta.clear();
                if (opt.multi_cut) {
                    for (const auto& r : results) best_theta.push_back(kScale * r.cost);
                } else {
                    best_theta.push_back(kScale * aggregate(inst, results).cost);
                }
            }
        }
        std::vector<ScenarioResult> cuts;
        if (opt.multi_cut) {
            cuts = results;
        } else {
            cuts.push_back(aggregate(inst, results));
        }
        int added = 0;
        std::vector<HighsInt> index(idx(n_i) + 1);
        std::vector<double> value(idx(n_i) + 1);
        for (int t = 0; t < n_theta; ++t) {
            const ScenarioResult& c = cuts[idx(t)];
            const double cost = kScale * c.cost;
            if (theta[idx(t)] >= cost - kCutTolerance * std::max(1.0, cost)) continue;  // not violated
            // theta_t - sum_i coef_i y_i >= constant
            HighsInt nz = 0;
            for (int i = 0; i < n_i; ++i) {
                if (c.coef[idx(i)] != 0.0) {
                    index[idx(nz)] = i;
                    value[idx(nz)] = -kScale * c.coef[idx(i)];
                    ++nz;
                }
            }
            index[idx(nz)] = n_i + t;
            value[idx(nz)] = 1.0;
            ++nz;
            master.addRow(kScale * c.constant, kHighsInf, nz, index.data(), value.data());
            ++added;
        }
        return added;
    };

    int iteration = 0;
    while (iteration < opt.max_iterations && elapsed() < opt.time_limit) {
        ++iteration;
        if (integer_phase && !best.design.empty()) {
            HighsSolution start;
            start.value_valid = true;
            start.col_value.assign(best.design.begin(), best.design.end());
            start.col_value.insert(start.col_value.end(), best_theta.begin(), best_theta.end());
            master.setSolution(start);
        }
        master.setOptionValue("time_limit", std::max(1.0, opt.time_limit - elapsed()));
        master.run();
        if (master.getModelStatus() != HighsModelStatus::kOptimal) {  // retry once from scratch
            master.clearSolver();
            master.run();
        }
        const HighsModelStatus status = master.getModelStatus();
        if (status != HighsModelStatus::kOptimal) {
            best.status = "Master " + master.modelStatusToString(status);
            break;
        }
        const auto& col = master.getSolution().col_value;
        const double master_value = master.getInfo().objective_function_value / kScale;
        // A MIP master solved to a 1e-9 gap gives a valid bound; take HiGHS's dual bound to be safe.
        const double bound = integer_phase ? master.getInfo().mip_dual_bound / kScale : master_value;
        lower = std::max(lower, bound);
        const std::vector<double> y(col.begin(), col.begin() + n_i);
        const std::vector<double> theta(col.begin() + n_i, col.end());

        const int added = separate(y, theta);
        best.bound = lower;
        if (history != nullptr) history->push_back({iteration, elapsed(), integer_phase, lower, best.objective, added});
        if (opt.verbose) {
            std::fprintf(stderr, "%4d %6.2fs %s lower %.0f upper %.0f cuts %d\n", iteration, elapsed(),
                         integer_phase ? "MIP" : "LP ", lower, best.objective, added);
        }

        if (!integer_phase) {
            const bool stalled = previous_lp_lower > 0 && lower - previous_lp_lower <= opt.lp_phase_stall * lower;
            previous_lp_lower = lower;
            if (added == 0 || stalled) {
                // Round the LP design for a first incumbent (and its cuts), then switch on integrality.
                std::vector<double> rounded(y.size());
                for (std::size_t i = 0; i < y.size(); ++i) rounded[i] = y[i] >= 0.5 ? 1.0 : 0.0;
                (void)separate(rounded, std::vector<double>(idx(n_theta), 0.0));
                integer_phase = true;
                set_integer(true);
            }
            continue;
        }
        if (best.objective - lower <= opt.gap * best.objective || added == 0) {
            best.status = "Optimal";
            break;
        }
    }
    if (best.status.empty()) best.status = iteration >= opt.max_iterations ? "Iteration limit" : "Time limit";
    best.iterations = iteration;
    best.bound = std::min(lower, best.objective);
    best.seconds = elapsed();
    return best;
}

}  // namespace netdesign
