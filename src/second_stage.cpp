#include "netdesign/second_stage.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <stdexcept>
#include <thread>

#include "Highs.h"

namespace netdesign {

namespace {

std::size_t idx(int i) {
    return static_cast<std::size_t>(i);
}

}  // namespace

SecondStage::SecondStage(const Instance& instance) : inst_(&instance), highs_(std::make_unique<Highs>()) {
    const int n_i = instance.num_sites();
    const int n_j = instance.num_cities();
    const int n_x = n_i * n_j;

    HighsLp lp;
    lp.num_col_ = n_x + n_j;
    lp.num_row_ = n_j + n_i;
    lp.sense_ = ObjSense::kMinimize;
    lp.col_cost_.resize(idx(lp.num_col_));
    lp.col_lower_.assign(idx(lp.num_col_), 0.0);
    lp.col_upper_.assign(idx(lp.num_col_), kHighsInf);
    for (int i = 0; i < n_i; ++i) {
        for (int j = 0; j < n_j; ++j) lp.col_cost_[idx(i * n_j + j)] = instance.c(i, j);
    }
    for (int j = 0; j < n_j; ++j) lp.col_cost_[idx(n_x + j)] = instance.penalty;
    lp.row_lower_.assign(idx(lp.num_row_), 0.0);
    lp.row_upper_.assign(idx(lp.num_row_), 0.0);
    for (int i = 0; i < n_i; ++i) lp.row_lower_[idx(n_j + i)] = -kHighsInf;

    // Column-wise matrix: x_ij is in demand row j and capacity row n_j + i; z_j only in demand row j.
    auto& a = lp.a_matrix_;
    a.format_ = MatrixFormat::kColwise;
    a.num_col_ = lp.num_col_;
    a.num_row_ = lp.num_row_;
    a.start_.assign(1, 0);
    for (int i = 0; i < n_i; ++i) {
        for (int j = 0; j < n_j; ++j) {
            a.index_.push_back(j);
            a.value_.push_back(1.0);
            a.index_.push_back(n_j + i);
            a.value_.push_back(1.0);
            a.start_.push_back(static_cast<HighsInt>(a.index_.size()));
        }
    }
    for (int j = 0; j < n_j; ++j) {
        a.index_.push_back(j);
        a.value_.push_back(1.0);
        a.start_.push_back(static_cast<HighsInt>(a.index_.size()));
    }

    highs_->setOptionValue("output_flag", std::getenv("ND_DEBUG") != nullptr);
    highs_->setOptionValue("threads", 1);
    highs_->setOptionValue("solver", "simplex");
    highs_->setOptionValue("presolve", "off");  // keep the basis between solves
    if (highs_->passModel(lp) != HighsStatus::kOk) throw std::runtime_error("HiGHS rejected the second-stage LP");

    x_cols_.resize(idx(n_x));
    for (int k = 0; k < n_x; ++k) x_cols_[idx(k)] = k;
    demand_rows_.resize(idx(n_j));
    for (int j = 0; j < n_j; ++j) demand_rows_[idx(j)] = j;
    capacity_rows_.resize(idx(n_i));
    for (int i = 0; i < n_i; ++i) capacity_rows_[idx(i)] = n_j + i;
}

SecondStage::~SecondStage() = default;
SecondStage::SecondStage(SecondStage&&) noexcept = default;
SecondStage& SecondStage::operator=(SecondStage&&) noexcept = default;

ScenarioResult SecondStage::solve(std::span<const double> y, int s) {
    const Instance& inst = *inst_;
    const int n_i = inst.num_sites();
    const int n_j = inst.num_cities();
    const auto& d = inst.demand[idx(s)];

    // Solvers return y a hair outside [0, 1]; a negative bound would make the LP infeasible.
    std::vector<double> open(idx(n_i));
    for (int i = 0; i < n_i; ++i) open[idx(i)] = std::clamp(y[idx(i)], 0.0, 1.0);
    std::vector<double> lower(x_cols_.size(), 0.0);
    std::vector<double> upper(x_cols_.size());
    for (int i = 0; i < n_i; ++i) {
        for (int j = 0; j < n_j; ++j) upper[idx(i * n_j + j)] = d[idx(j)] * open[idx(i)];
    }
    highs_->changeColsBounds(static_cast<HighsInt>(x_cols_.size()), x_cols_.data(), lower.data(), upper.data());
    highs_->changeRowsBounds(static_cast<HighsInt>(demand_rows_.size()), demand_rows_.data(), d.data(), d.data());
    std::vector<double> cap_lower(idx(n_i), -kHighsInf);
    std::vector<double> cap_upper(idx(n_i));
    for (int i = 0; i < n_i; ++i) cap_upper[idx(i)] = inst.sites[idx(i)].capacity * open[idx(i)];
    highs_->changeRowsBounds(static_cast<HighsInt>(capacity_rows_.size()), capacity_rows_.data(), cap_lower.data(),
                             cap_upper.data());

    auto solved = [&] {
        return highs_->run() != HighsStatus::kError && highs_->getModelStatus() == HighsModelStatus::kOptimal;
    };
    if (!solved()) {
        // A warm start can occasionally stall on these degenerate LPs: retry once from scratch.
        highs_->clearSolver();
        if (!solved()) {
            throw std::runtime_error("second-stage LP not solved to optimality: " +
                                     highs_->modelStatusToString(highs_->getModelStatus()));
        }
    }
    const HighsSolution& sol = highs_->getSolution();

    ScenarioResult r;
    r.cost = highs_->getInfo().objective_function_value;
    r.coef.assign(idx(n_i), 0.0);
    r.flow.assign(idx(n_i), 0.0);
    for (int j = 0; j < n_j; ++j) {
        r.unmet += sol.col_value[idx(n_i * n_j + j)];
        r.constant += d[idx(j)] * sol.row_dual[idx(j)];
    }
    for (int i = 0; i < n_i; ++i) {
        double coef = inst.sites[idx(i)].capacity * std::min(sol.row_dual[idx(n_j + i)], 0.0);
        for (int j = 0; j < n_j; ++j) {
            const auto k = idx(i * n_j + j);
            coef += d[idx(j)] * std::min(sol.col_dual[k], 0.0);
            r.flow[idx(i)] += sol.col_value[k];
        }
        r.coef[idx(i)] = coef;
    }
    return r;
}

void solve_scenarios(std::span<SecondStage> workers, std::span<const double> y, std::vector<ScenarioResult>& results,
                     int num_scenarios) {
    results.resize(idx(num_scenarios));
    const auto k = workers.size();
    if (k <= 1) {
        for (int s = 0; s < num_scenarios; ++s) results[idx(s)] = workers[0].solve(y, s);
        return;
    }
    std::vector<std::exception_ptr> errors(k);
    {
        std::vector<std::jthread> pool;
        pool.reserve(k);
        for (std::size_t w = 0; w < k; ++w) {
            pool.emplace_back([&, w] {
                try {
                    for (auto s = w; s < idx(num_scenarios); s += k)
                        results[s] = workers[w].solve(y, static_cast<int>(s));
                } catch (...) {
                    errors[w] = std::current_exception();
                }
            });
        }
    }  // jthreads join here
    for (const auto& e : errors) {
        if (e) std::rethrow_exception(e);
    }
}

Evaluation evaluate(const Instance& instance, const Design& design, int threads) {
    std::vector<double> y(design.begin(), design.end());
    std::vector<SecondStage> workers;
    for (int w = 0; w < std::max(1, threads); ++w) workers.emplace_back(instance);
    std::vector<ScenarioResult> results;
    solve_scenarios(workers, y, results, instance.num_scenarios());

    Evaluation e;
    for (int i = 0; i < instance.num_sites(); ++i) e.fixed_cost += instance.sites[idx(i)].fixed_cost * y[idx(i)];
    e.expected_flow.assign(idx(instance.num_sites()), 0.0);
    for (int s = 0; s < instance.num_scenarios(); ++s) {
        const double p = instance.probability[idx(s)];
        const auto& r = results[idx(s)];
        e.expected_second += p * r.cost;
        e.expected_unmet += p * r.unmet;
        e.scenario_cost.push_back(e.fixed_cost + r.cost);
        for (std::size_t i = 0; i < r.flow.size(); ++i) e.expected_flow[i] += p * r.flow[i];
    }
    return e;
}

ScenarioResult aggregate(const Instance& instance, const std::vector<ScenarioResult>& results) {
    ScenarioResult out;
    out.coef.assign(idx(instance.num_sites()), 0.0);
    for (std::size_t s = 0; s < results.size(); ++s) {
        const double p = instance.probability[s];
        out.cost += p * results[s].cost;
        out.unmet += p * results[s].unmet;
        out.constant += p * results[s].constant;
        for (std::size_t i = 0; i < out.coef.size(); ++i) out.coef[i] += p * results[s].coef[i];
    }
    return out;
}

}  // namespace netdesign
