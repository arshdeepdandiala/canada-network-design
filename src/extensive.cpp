#include <chrono>
#include <cmath>
#include <cstddef>
#include <stdexcept>

#include "Highs.h"
#include "netdesign/second_stage.hpp"
#include "netdesign/solve.hpp"

namespace netdesign {

namespace {

std::size_t idx(long long i) {
    return static_cast<std::size_t>(i);
}

}  // namespace

SolveResult solve_extensive(const Instance& inst, const MilpOptions& opt) {
    const auto t0 = std::chrono::steady_clock::now();
    const long long n_i = inst.num_sites();
    const long long n_j = inst.num_cities();
    const long long n_s = inst.num_scenarios();
    const long long block = n_i * n_j + n_j;  // x and z columns of one scenario
    auto col_x = [&](long long s, long long i, long long j) { return n_i + s * block + i * n_j + j; };
    auto col_z = [&](long long s, long long j) { return n_i + s * block + n_i * n_j + j; };

    HighsLp lp;
    lp.num_col_ = static_cast<HighsInt>(n_i + n_s * block);
    lp.sense_ = ObjSense::kMinimize;
    lp.col_cost_.assign(idx(lp.num_col_), 0.0);
    lp.col_lower_.assign(idx(lp.num_col_), 0.0);
    lp.col_upper_.assign(idx(lp.num_col_), kHighsInf);
    lp.integrality_.assign(idx(lp.num_col_), HighsVarType::kContinuous);
    for (long long i = 0; i < n_i; ++i) {
        lp.col_cost_[idx(i)] = inst.sites[idx(i)].fixed_cost;
        lp.col_upper_[idx(i)] = 1.0;
        lp.integrality_[idx(i)] = HighsVarType::kInteger;
    }
    for (long long s = 0; s < n_s; ++s) {
        const double p = inst.probability[idx(s)];
        for (long long i = 0; i < n_i; ++i) {
            for (long long j = 0; j < n_j; ++j)
                lp.col_cost_[idx(col_x(s, i, j))] = p * inst.c(static_cast<int>(i), static_cast<int>(j));
        }
        for (long long j = 0; j < n_j; ++j) lp.col_cost_[idx(col_z(s, j))] = p * inst.penalty;
    }

    // Row-wise matrix. y columns come first, so every row's indices are increasing.
    auto& a = lp.a_matrix_;
    a.format_ = MatrixFormat::kRowwise;
    a.start_.assign(1, 0);
    auto end_row = [&](double lower, double upper) {
        lp.row_lower_.push_back(lower);
        lp.row_upper_.push_back(upper);
        a.start_.push_back(static_cast<HighsInt>(a.index_.size()));
    };
    auto entry = [&](long long col, double value) {
        a.index_.push_back(static_cast<HighsInt>(col));
        a.value_.push_back(value);
    };
    for (long long s = 0; s < n_s; ++s) {
        for (long long j = 0; j < n_j; ++j) {  // (1) demand
            for (long long i = 0; i < n_i; ++i) entry(col_x(s, i, j), 1.0);
            entry(col_z(s, j), 1.0);
            const double d = inst.d(static_cast<int>(j), static_cast<int>(s));
            end_row(d, d);
        }
        for (long long i = 0; i < n_i; ++i) {  // (2) capacity
            entry(i, -inst.sites[idx(i)].capacity);
            for (long long j = 0; j < n_j; ++j) entry(col_x(s, i, j), 1.0);
            end_row(-kHighsInf, 0.0);
        }
        if (opt.strong) {
            for (long long i = 0; i < n_i; ++i) {  // (3) linking
                for (long long j = 0; j < n_j; ++j) {
                    entry(i, -inst.d(static_cast<int>(j), static_cast<int>(s)));
                    entry(col_x(s, i, j), 1.0);
                    end_row(-kHighsInf, 0.0);
                }
            }
        }
    }
    lp.num_row_ = static_cast<HighsInt>(lp.row_lower_.size());
    a.num_col_ = lp.num_col_;
    a.num_row_ = lp.num_row_;

    Highs highs;
    highs.setOptionValue("output_flag", opt.verbose);
    highs.setOptionValue("time_limit", opt.time_limit);
    highs.setOptionValue("mip_rel_gap", opt.mip_gap);
    highs.setOptionValue("threads", opt.threads);
    if (highs.passModel(lp) != HighsStatus::kOk) throw std::runtime_error("HiGHS rejected the extensive form");
    highs.run();

    SolveResult r;
    r.status = highs.modelStatusToString(highs.getModelStatus());
    const HighsInfo& info = highs.getInfo();
    r.nodes = info.mip_node_count;
    r.bound = info.mip_dual_bound;
    if (info.primal_solution_status == kSolutionStatusFeasible) {
        const auto& x = highs.getSolution().col_value;
        r.design.resize(idx(n_i));
        for (long long i = 0; i < n_i; ++i) r.design[idx(i)] = x[idx(i)] > 0.5 ? 1 : 0;
        r.objective = info.objective_function_value;
    }
    r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return r;
}

SolveResult brute_force(const Instance& inst, int threads) {
    const auto t0 = std::chrono::steady_clock::now();
    const int n_i = inst.num_sites();
    if (n_i > 16) throw std::invalid_argument("brute_force: at most 16 sites");
    SolveResult best;
    best.objective = INFINITY;
    for (unsigned mask = 0; mask < (1U << static_cast<unsigned>(n_i)); ++mask) {
        Design y(idx(n_i));
        for (int i = 0; i < n_i; ++i) y[idx(i)] = static_cast<char>((mask >> static_cast<unsigned>(i)) & 1U);
        const double total = evaluate(inst, y, threads).total();
        ++best.lp_solves;
        if (total < best.objective) {
            best.objective = total;
            best.design = y;
        }
    }
    best.bound = best.objective;
    best.status = "Optimal";
    best.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return best;
}

}  // namespace netdesign
