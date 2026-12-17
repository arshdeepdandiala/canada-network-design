#include <gtest/gtest.h>

#include <numeric>
#include <stdexcept>

#include "netdesign/instance.hpp"

namespace netdesign {
namespace {

const std::string kSmall = std::string(ND_DATA_DIR) + "/small";
const std::string kCanada = std::string(ND_DATA_DIR) + "/canada";

TEST(Instance, LoadsTheSmallInstance) {
    const Instance inst = load_instance(kSmall);
    EXPECT_EQ(inst.num_sites(), 8);
    EXPECT_EQ(inst.num_cities(), 34);
    EXPECT_EQ(inst.num_scenarios(), 6);
    EXPECT_EQ(inst.cost.size(), 8U * 34U);
    EXPECT_NEAR(std::accumulate(inst.probability.begin(), inst.probability.end(), 0.0), 1.0, 1e-12);
    EXPECT_EQ(inst.sites[0].name, "Surrey");
    EXPECT_EQ(inst.cities[0].name, "Toronto");
    EXPECT_DOUBLE_EQ(inst.penalty, 800.0);
}

TEST(Instance, LoadsTheCanadaInstance) {
    const Instance inst = load_instance(kCanada, 50);
    EXPECT_EQ(inst.num_sites(), 24);
    EXPECT_EQ(inst.num_cities(), 329);
    EXPECT_EQ(inst.num_scenarios(), 50);
    EXPECT_NEAR(inst.probability[0], 1.0 / 50, 1e-12);
    // Every unit cost includes $6 handling and stays below the third-party price.
    for (double c : inst.cost) {
        EXPECT_GE(c, 6.0);
        EXPECT_LT(c, inst.penalty);
    }
}

TEST(Instance, ScenarioViews) {
    const Instance inst = load_instance(kSmall);
    const Instance two = inst.first_scenarios(2);
    EXPECT_EQ(two.num_scenarios(), 2);
    EXPECT_DOUBLE_EQ(two.probability[1], 0.5);
    EXPECT_DOUBLE_EQ(two.d(3, 1), inst.d(3, 1));

    const Instance mean = inst.mean_value();
    ASSERT_EQ(mean.num_scenarios(), 1);
    double expected = 0.0;
    for (int s = 0; s < inst.num_scenarios(); ++s)
        expected += inst.probability[static_cast<std::size_t>(s)] * inst.d(0, s);
    EXPECT_NEAR(mean.d(0, 0), expected, 1e-9);

    const Instance today = inst.today();
    EXPECT_DOUBLE_EQ(today.d(5, 0), inst.cities[5].base_demand);
}

TEST(Instance, DesignsByName) {
    const Instance inst = load_instance(kSmall);
    const Design y = design_from_names(inst, {"Calgary", "Surrey"});
    EXPECT_EQ(std::accumulate(y.begin(), y.end(), 0), 2);
    EXPECT_EQ(design_to_string(inst, y), "Surrey, Calgary");
    EXPECT_THROW((void)design_from_names(inst, {"Atlantis"}), std::invalid_argument);
}

TEST(Instance, MissingDirectoryThrows) {
    EXPECT_THROW((void)load_instance("/no/such/dir"), std::runtime_error);
}

}  // namespace
}  // namespace netdesign
