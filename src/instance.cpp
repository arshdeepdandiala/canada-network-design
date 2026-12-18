#include "netdesign/instance.hpp"

#include <algorithm>
#include <fstream>
#include <numeric>
#include <sstream>
#include <stdexcept>

namespace netdesign {

namespace {

std::size_t idx(int i) {
    return static_cast<std::size_t>(i);
}

std::vector<std::string> split(const std::string& line) {
    std::vector<std::string> out;
    std::string field;
    std::istringstream in(line);
    while (std::getline(in, field, ',')) {
        if (!field.empty() && field.back() == '\r') field.pop_back();
        out.push_back(field);
    }
    return out;
}

/// Rows of a CSV file without its header.
std::vector<std::vector<std::string>> read_csv(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    std::vector<std::vector<std::string>> rows;
    std::string line;
    std::getline(in, line);
    while (std::getline(in, line)) {
        if (!line.empty() && line != "\r") rows.push_back(split(line));
    }
    return rows;
}

double number(const std::string& s, const std::filesystem::path& file) {
    try {
        std::size_t used = 0;
        const double v = std::stod(s, &used);
        if (used != s.size()) throw std::invalid_argument(s);
        return v;
    } catch (const std::exception&) {
        throw std::runtime_error(file.string() + ": not a number: '" + s + "'");
    }
}

void read_scenarios(Instance& inst, const std::filesystem::path& path, int max_scenarios) {
    inst.demand.clear();
    inst.probability.clear();
    for (const auto& row : read_csv(path)) {
        if (max_scenarios > 0 && inst.num_scenarios() >= max_scenarios) break;
        if (row.size() != inst.cities.size() + 2) throw std::runtime_error(path.string() + ": wrong number of columns");
        inst.probability.push_back(number(row[1], path));
        std::vector<double> d(inst.cities.size());
        for (std::size_t j = 0; j < d.size(); ++j) {
            d[j] = number(row[j + 2], path);
            if (d[j] < 0) throw std::runtime_error(path.string() + ": negative demand");
        }
        inst.demand.push_back(std::move(d));
    }
    if (inst.demand.empty()) throw std::runtime_error(path.string() + ": no scenarios");
    const double total = std::accumulate(inst.probability.begin(), inst.probability.end(), 0.0);
    for (double& p : inst.probability) p /= total;
}

}  // namespace

Instance load_instance(const std::filesystem::path& dir, int max_scenarios) {
    Instance inst;
    for (const auto& r : read_csv(dir / "sites.csv")) {
        if (r.size() != 7) throw std::runtime_error("sites.csv: expected 7 columns");
        inst.sites.push_back({r[1], r[2], number(r[5], "sites.csv"), number(r[6], "sites.csv")});
    }
    for (const auto& r : read_csv(dir / "cities.csv")) {
        if (r.size() != 7) throw std::runtime_error("cities.csv: expected 7 columns");
        inst.cities.push_back({r[1], r[2], number(r[5], "cities.csv"), number(r[6], "cities.csv")});
    }
    if (inst.sites.empty() || inst.cities.empty()) throw std::runtime_error("instance needs sites and cities");

    const auto costs = read_csv(dir / "costs.csv");
    if (costs.size() != inst.sites.size()) throw std::runtime_error("costs.csv: one row per site expected");
    for (const auto& r : costs) {
        if (r.size() != inst.cities.size() + 1) throw std::runtime_error("costs.csv: one column per city expected");
        for (std::size_t j = 1; j < r.size(); ++j) inst.cost.push_back(number(r[j], "costs.csv"));
    }
    for (const auto& r : read_csv(dir / "params.csv")) {
        if (r.size() == 2 && r[0] == "penalty") inst.penalty = number(r[1], "params.csv");
    }
    if (inst.penalty <= 0) throw std::runtime_error("params.csv: penalty must be positive");
    read_scenarios(inst, dir / "scenarios.csv", max_scenarios);
    return inst;
}

Instance Instance::first_scenarios(int count) const {
    Instance out = *this;
    out.demand.resize(std::min(idx(count), demand.size()));
    out.probability.assign(out.demand.size(), 1.0 / static_cast<double>(out.demand.size()));
    return out;
}

Instance Instance::mean_value() const {
    Instance out = *this;
    std::vector<double> mean(cities.size(), 0.0);
    for (int s = 0; s < num_scenarios(); ++s) {
        for (std::size_t j = 0; j < cities.size(); ++j) mean[j] += probability[idx(s)] * demand[idx(s)][j];
    }
    out.demand = {mean};
    out.probability = {1.0};
    return out;
}

Instance Instance::today() const {
    Instance out = *this;
    std::vector<double> base(cities.size());
    for (std::size_t j = 0; j < cities.size(); ++j) base[j] = cities[j].base_demand;
    out.demand = {base};
    out.probability = {1.0};
    return out;
}

Instance Instance::with_scenarios(const std::filesystem::path& scenarios_csv, int max_scenarios) const {
    Instance out = *this;
    read_scenarios(out, scenarios_csv, max_scenarios);
    return out;
}

Instance Instance::scaled(double fixed, double transport, double demand_factor) const {
    Instance out = *this;
    for (auto& site : out.sites) site.fixed_cost *= fixed;
    for (double& c : out.cost) c *= transport;
    for (auto& scenario : out.demand) {
        for (double& d : scenario) d *= demand_factor;
    }
    return out;
}

Instance Instance::without_sites(const std::vector<std::string>& names) const {
    Instance out = *this;
    out.sites.clear();
    out.cost.clear();
    for (int i = 0; i < num_sites(); ++i) {
        const Site& site = sites[idx(i)];
        if (std::find(names.begin(), names.end(), site.name) != names.end()) continue;
        out.sites.push_back(site);
        const auto row = cost.begin() + static_cast<std::ptrdiff_t>(idx(i) * cities.size());
        out.cost.insert(out.cost.end(), row, row + static_cast<std::ptrdiff_t>(cities.size()));
    }
    if (out.sites.size() + names.size() != sites.size())
        throw std::invalid_argument("without_sites: unknown site name");
    return out;
}

int Instance::site_index(const std::string& name) const {
    for (int i = 0; i < num_sites(); ++i) {
        if (sites[idx(i)].name == name) return i;
    }
    throw std::invalid_argument("unknown site: " + name);
}

Design design_from_names(const Instance& instance, const std::vector<std::string>& names) {
    Design y(instance.sites.size(), 0);
    for (const auto& n : names) y[idx(instance.site_index(n))] = 1;
    return y;
}

std::string design_to_string(const Instance& instance, const Design& design) {
    std::string out;
    for (std::size_t i = 0; i < design.size(); ++i) {
        if (design[i] == 0) continue;
        if (!out.empty()) out += ", ";
        out += instance.sites[i].name;
    }
    return out;
}

}  // namespace netdesign
