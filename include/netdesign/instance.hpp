#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace netdesign {

/// A candidate distribution centre: site i in docs/plan.md.
struct Site {
    std::string name;
    std::string province;
    double fixed_cost = 0.0;  // f_i, $ per year
    double capacity = 0.0;    // u_i, pallets per year
};

/// A demand zone: city j.
struct City {
    std::string name;
    std::string province;
    double population = 0.0;
    double base_demand = 0.0;  // today's demand, pallets per year
};

/// A two-stage stochastic facility location instance (docs/plan.md, section 3).
struct Instance {
    std::vector<Site> sites;                  // I
    std::vector<City> cities;                 // J
    std::vector<double> cost;                 // c_ij, row-major sites x cities, $ per pallet
    std::vector<std::vector<double>> demand;  // d_js, one vector over cities per scenario
    std::vector<double> probability;          // p_s, sums to 1
    double penalty = 0.0;                     // pi, $ per pallet not served from a DC

    [[nodiscard]] int num_sites() const { return static_cast<int>(sites.size()); }
    [[nodiscard]] int num_cities() const { return static_cast<int>(cities.size()); }
    [[nodiscard]] int num_scenarios() const { return static_cast<int>(demand.size()); }

    [[nodiscard]] double c(int i, int j) const {
        return cost[static_cast<std::size_t>(i) * cities.size() + static_cast<std::size_t>(j)];
    }
    [[nodiscard]] double d(int j, int s) const {
        return demand[static_cast<std::size_t>(s)][static_cast<std::size_t>(j)];
    }

    /// Keeps the first `count` scenarios, with equal probabilities.
    [[nodiscard]] Instance first_scenarios(int count) const;
    /// One scenario: the probability-weighted mean demand (for the mean-value design).
    [[nodiscard]] Instance mean_value() const;
    /// One scenario: today's demand (base_demand).
    [[nodiscard]] Instance today() const;
    /// The same network with a new scenario set from a scenarios CSV (e.g. the out-of-sample file).
    [[nodiscard]] Instance with_scenarios(const std::filesystem::path& scenarios_csv, int max_scenarios = 0) const;
    /// Costs and demand scaled for sensitivity analysis: f_i by `fixed`, c_ij by `transport`, d_js by `demand`.
    [[nodiscard]] Instance scaled(double fixed, double transport, double demand) const;
    /// The same instance without the named candidate sites (they cannot be opened).
    [[nodiscard]] Instance without_sites(const std::vector<std::string>& names) const;
    /// Index of the site with this name. Throws std::invalid_argument if there is none.
    [[nodiscard]] int site_index(const std::string& name) const;
};

/// A network design: y_i for every site.
using Design = std::vector<char>;

/// Reads sites.csv, cities.csv, costs.csv, params.csv and scenarios.csv from `dir`.
/// max_scenarios > 0 keeps only the first ones (probabilities rescaled). Throws std::runtime_error on bad input.
[[nodiscard]] Instance load_instance(const std::filesystem::path& dir, int max_scenarios = 0);

/// Design with exactly the named sites open.
[[nodiscard]] Design design_from_names(const Instance& instance, const std::vector<std::string>& names);
/// Names of the open sites, comma-separated.
[[nodiscard]] std::string design_to_string(const Instance& instance, const Design& design);

}  // namespace netdesign
