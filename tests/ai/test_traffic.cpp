// Ambient traffic on synthetic road networks: MM2's route choice, lane
// order, stopping at lights, spawning density and lane changes.
#include "ai/AmbientRoute.h"
#include "ai/Traffic.h"
#include "ai/VehicleData.h"
#include "ai/World.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>

using namespace mm2;

namespace {

// A straight two-way road from `a` (ends[1], center.front()) to `b`
// (ends[0], center.back()) with `lanes` lanes per side 4 m apart (lane 0 at
// 2 m), sidewalks at 3.5 m beyond the outer lane between a curb and an edge,
// laid out as the retail files do: the first side's lanes stored in their
// own travel order (towards a), the second side's towards b.
city::AiPath road(int id, Vec3 a, Vec3 b, std::uint32_t nodeA, std::uint32_t nodeB, int lanes = 1,
                  int sections = 4) {
    city::AiPath p;
    p.id = static_cast<std::uint16_t>(id);
    p.flags = 0x8; // flat
    const float outer = 4.0f * static_cast<float>(lanes);
    p.halfWidth = outer + 3.0f;
    const Vec3 d = (b - a).normalized();
    const Vec3 left{d.z, 0.0f, -d.x};
    for (int i = 0; i < sections; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sections - 1);
        p.center.push_back(lerp(a, b, t));
        p.xAxis.push_back(left);
        p.yAxis.push_back(Vec3::yAxis());
        p.zAxis.push_back(-d);
        p.wAxis.push_back(d);
        if (i > 0)
            p.centerLengths.push_back(a.dist(b) * t);
    }
    auto side = [&](float sign, bool reversed) {
        city::AiRoadSide s;
        s.numLanes = static_cast<std::uint16_t>(lanes);
        s.numSidewalks = 1;
        for (int l = 0; l < lanes; ++l) {
            std::vector<Vec3> lane;
            for (int i = 0; i < sections; ++i) {
                const int k = reversed ? sections - 1 - i : i;
                const float offset = 2.0f + 4.0f * static_cast<float>(l);
                lane.push_back(p.center[static_cast<std::size_t>(k)] + left * (sign * offset));
            }
            s.polylines.push_back(lane);
        }
        std::vector<Vec3> walk, curb, edge;
        for (int i = 0; i < sections; ++i) {
            walk.push_back(p.center[static_cast<std::size_t>(i)] + left * (sign * (outer + 1.5f)));
            curb.push_back(p.center[static_cast<std::size_t>(i)] + left * (sign * outer));
            edge.push_back(p.center[static_cast<std::size_t>(i)] + left * (sign * (outer + 3.0f)));
        }
        s.polylines.push_back(walk);
        s.polylines.push_back(curb);
        s.polylines.push_back(edge);
        return s;
    };
    p.left = side(1.0f, true);
    p.right = side(-1.0f, false);
    p.ends[0].intersection = nodeB;
    p.ends[1].intersection = nodeA;
    p.ends[0].vehicleRule = 3;
    p.ends[1].vehicleRule = 3;
    return p;
}

void linkIntersections(city::AiMap& map) {
    for (auto& node : map.intersections)
        for (std::size_t k = 0; k < node.paths.size(); ++k) {
            auto& p = map.paths[node.paths[k]];
            for (auto& e : p.ends)
                if (e.intersection == node.id)
                    e.roadIndex = static_cast<std::uint16_t>(k);
        }
}

// A square block, 200 m a side: road k runs from corner k to corner k + 1.
// Corner 1 has traffic lights on both of its roads.
city::AiMap square() {
    city::AiMap map;
    const Vec3 corner[4] = {{0, 0, 0}, {0, 0, -200}, {200, 0, -200}, {200, 0, 0}};
    for (int k = 0; k < 4; ++k)
        map.paths.push_back(road(k, corner[k], corner[(k + 1) % 4], static_cast<std::uint32_t>(k),
                                 static_cast<std::uint32_t>((k + 1) % 4)));
    for (int k = 0; k < 4; ++k)
        map.intersections.push_back(
            {static_cast<std::uint16_t>(k), 0, corner[k],
             {static_cast<std::uint32_t>((k + 3) % 4), static_cast<std::uint32_t>(k)}});
    map.paths[0].ends[0].vehicleRule = 1; // road 0 arriving at corner 1
    map.paths[1].ends[1].vehicleRule = 1; // road 1 arriving at corner 1
    linkIntersections(map);
    return map;
}

// A crossroads at the origin with four two-lane roads coming in from 200 m
// away, listed by angle as MM2 bakes them: west, south, east, north.
city::AiMap crossroads() {
    city::AiMap map;
    const Vec3 far[4] = {{-200, 0, 0}, {0, 0, 200}, {200, 0, 0}, {0, 0, -200}};
    map.intersections.push_back({0, 0, {0, 0, 0}, {0, 1, 2, 3}});
    for (int k = 0; k < 4; ++k) {
        const Vec3 near = far[k].normalized() * 15.0f;
        map.paths.push_back(road(k, far[k], near, static_cast<std::uint32_t>(k + 1), 0, 2));
        map.intersections.push_back(
            {static_cast<std::uint16_t>(k + 1), 0, far[k], {static_cast<std::uint32_t>(k)}});
    }
    linkIntersections(map);
    return map;
}

ai::VehicleData sedan() {
    ai::VehicleData d;
    d.model = "test";
    d.size = {2.0f, 1.5f, 4.5f};
    return d;
}

} // namespace

TEST(AiRoute, IntersectionOrderAndLaneRules) {
    const auto map = crossroads();
    const auto net = ai::RoadNetwork::build(map, {});
    ai::Random rng(3);
    // A car from the south (road 1) heading north towards the crossroads.
    std::map<int, std::set<std::pair<int, int>>> picks; // lane -> {(road, next lane)}
    for (int lane = 0; lane < 2; ++lane)
        for (int i = 0; i < 200; ++i) {
            ai::RailLink next;
            ASSERT_TRUE(ai::chooseNextLaneLink(net, {1, 1, lane}, rng, next));
            EXPECT_EQ(next.dir, -1); // leaving the crossroads, towards ends[1]
            picks[lane].insert({next.path, next.lane});
        }
    // Lane 0 (the leftmost) turns left into the west road or goes straight on
    // north, into lane 0; the last lane turns right (east) or goes straight,
    // into the last lane (aiMap::ChooseNextLeftStraightLink / RightStraightLink).
    EXPECT_EQ(picks[0], (std::set<std::pair<int, int>>{{0, 0}, {3, 0}}));
    EXPECT_EQ(picks[1], (std::set<std::pair<int, int>>{{2, 1}, {3, 1}}));
    // The path after this one in the intersection's list is to its right.
    EXPECT_EQ(ai::solveTurnType(net, {1, 1, 0}, 2, -1), ai::TurnType::Right);
    EXPECT_EQ(ai::solveTurnType(net, {1, 1, 0}, 0, -1), ai::TurnType::Left);
    EXPECT_EQ(ai::solveTurnType(net, {1, 1, 0}, 3, -1), ai::TurnType::Straight);
}

TEST(AiRoute, ClosedSidesAreNeverChosen) {
    auto map = crossroads();
    map.paths[0].left.roadType = 1; // nothing may leave westwards
    const auto net = ai::RoadNetwork::build(map, {});
    ai::Random rng(5);
    for (int i = 0; i < 200; ++i) {
        ai::RailLink next;
        ASSERT_TRUE(ai::chooseNextLaneLink(net, {1, 1, 0}, rng, next));
        EXPECT_NE(next.path, 0);
    }
}

TEST(AiRoadNetwork, DriveOnLeftReversesRoadsAsMM2) {
    const auto map = crossroads();
    ai::NetworkOptions opts;
    opts.driveOnLeft = true;
    const auto net = ai::RoadNetwork::build(map, opts);
    // The south road, northbound (direction +1): lane 0 is the leftmost lane,
    // now the outer one on the west side of the centre line.
    const auto& info = net.paths()[1];
    const auto& lane0 = net.lanes()[static_cast<std::size_t>(info.lanesOf(1)[0])];
    const auto& lane1 = net.lanes()[static_cast<std::size_t>(info.lanesOf(1)[1])];
    EXPECT_NEAR(lane0.line.points.front().x, -6.0f, 1e-4f);
    EXPECT_NEAR(lane1.line.points.front().x, -2.0f, 1e-4f);
    EXPECT_GT(lane0.line.points.front().z, lane0.line.points.back().z); // still northbound
    // Sidewalks stay where they are.
    const auto& walk = net.sidewalks()[static_cast<std::size_t>(info.sidewalks[1])];
    EXPECT_NEAR(walk.centre.points.front().x, 9.5f, 1e-4f);
}

// OpenMM2: the density changes during a race. Off has no cars; a density again fills the area.
TEST(AiTraffic, DensityChangesRebuildThePool) {
    const auto map = square();
    const auto net = ai::RoadNetwork::build(map, {});
    ai::TrafficLights lights;
    lights.build(net);
    ai::TrafficSettings settings;
    settings.density = 1.0f;
    ai::Traffic traffic(net, lights, {sedan()}, settings, 1);
    traffic.populateAll();
    traffic.step(ai::kAiStepSeconds, {1000, 0, 1000}, {}, 0);
    ASSERT_GT(traffic.cars().size(), 0u);

    traffic.setDensity(0.0f);
    traffic.step(ai::kAiStepSeconds, {1000, 0, 1000}, {}, 0);
    EXPECT_FLOAT_EQ(traffic.density(), 0.0f);
    EXPECT_EQ(traffic.cars().size(), 0u);

    traffic.setDensity(1.0f);
    traffic.populateAll();
    traffic.step(ai::kAiStepSeconds, {1000, 0, 1000}, {}, 0);
    EXPECT_GT(traffic.cars().size(), 0u);
    EXPECT_EQ(traffic.poolFree(), ai::kAmbientPoolSize - static_cast<int>(traffic.cars().size()));
}

namespace {
struct ParkedExternal : ai::Traffic::ExternalVehicle {
    int currentRoadIdx(const int*, const bool*, int* vert) const override {
        *vert = 0;
        return -1;
    }
};
} // namespace

// A rebuild leaves the external vehicles (the cable cars) their entries and
// places in the lists, keeps the slots' types while the pool keeps its cars,
// and neither reseeds nor draws from a shared stream then.
TEST(AiTraffic, DensityChangesKeepExternalsAndSlots) {
    const auto map = square();
    const auto net = ai::RoadNetwork::build(map, {});
    ai::TrafficLights lights;
    lights.build(net);
    ai::TrafficSettings settings;
    settings.density = 0.0f; // the race loaded without traffic
    settings.poolSize = 40;
    ai::VehicleData a = sedan(), b = sedan();
    a.model = "a";
    b.model = "b";
    settings.types = {{"a", 0.5f, 0.0f}, {"b", 1.0f, 0.0f}};
    ai::Random random(7);
    ai::Traffic traffic(net, lights, {a, b}, settings, random);
    ParkedExternal cableCar;
    const int entry = traffic.addExternal(&cableCar);
    EXPECT_EQ(entry, 40);
    traffic.listOnRoad(entry, 0, 1, 1);
    traffic.listAtIntersection(entry, 2);
    auto listed = [&] {
        const auto road = traffic.roadVehicles(0, 1, 1);
        const auto node = traffic.intersectionVehicles(2);
        return std::ranges::count(road, entry) == 1 && std::ranges::count(node, entry) == 1;
    };

    traffic.setDensity(1.0f);
    traffic.populateAll();
    traffic.step(ai::kAiStepSeconds, {1000, 0, 1000}, {}, 0);
    ASSERT_FALSE(traffic.cars().empty());
    EXPECT_TRUE(traffic.isExternal(entry));
    EXPECT_TRUE(listed());
    std::map<int, std::string> models;
    for (const ai::AmbientCar& c : traffic.cars()) {
        EXPECT_LT(c.id, 40);
        EXPECT_FALSE(traffic.isExternal(c.id));
        models[c.id] = c.model;
    }

    const std::uint32_t before = random.state();
    traffic.setDensity(0.5f);
    EXPECT_EQ(random.state(), before);
    traffic.populateAll();
    traffic.step(ai::kAiStepSeconds, {1000, 0, 1000}, {}, 0);
    EXPECT_TRUE(listed());
    for (const ai::AmbientCar& c : traffic.cars()) {
        if (models.contains(c.id)) {
            EXPECT_EQ(c.model, models[c.id]) << c.id;
        }
    }

    traffic.setDensity(0.0f);
    traffic.step(ai::kAiStepSeconds, {1000, 0, 1000}, {}, 0);
    EXPECT_TRUE(traffic.cars().empty());
    EXPECT_TRUE(traffic.isExternal(entry));
    EXPECT_TRUE(listed());
}

TEST(AiTraffic, DensityOfANewArea) {
    // aiMap::AdjustAmbients: about density * 0.2 / 8 cars per metre of usable
    // lane (centre length - 5 m per lane) when the area is populated.
    const auto map = square();
    const auto net = ai::RoadNetwork::build(map, {});
    ai::TrafficLights lights;
    lights.build(net);
    ai::TrafficSettings settings;
    settings.density = 1.0f;
    ai::Traffic traffic(net, lights, {sedan()}, settings, 1);
    traffic.populateAll();
    traffic.step(ai::kAiStepSeconds, {1000, 0, 1000}, {}, 0);
    const float usable = 4.0f * 2.0f * (200.0f - 5.0f);
    const int expected = static_cast<int>(usable * 0.2f / 8.0f);
    EXPECT_NEAR(static_cast<int>(traffic.cars().size()), expected, 1);
    EXPECT_EQ(traffic.poolFree(), ai::kAmbientPoolSize - static_cast<int>(traffic.cars().size()));
}

TEST(AiTraffic, CarsStopAtRedAndGoOnGreen) {
    const auto map = square();
    const auto net = ai::RoadNetwork::build(map, {});
    ai::TrafficLights lights;
    lights.build(net);
    lights.forceAll(ai::LightState::Red);
    ai::TrafficSettings settings;
    settings.density = 1.0f;
    ai::Traffic traffic(net, lights, {sedan()}, settings, 42);
    traffic.populateAll();
    const Vec3 player{1000, 0, 1000}; // far away
    for (int i = 0; i < 30 * 90; ++i)
        traffic.step(ai::kAiStepSeconds, player, {}, 0);
    // Every car arriving at the red corner waits before the line; nobody is
    // in the corner's turn.
    int queued = 0;
    for (const auto& car : traffic.cars()) {
        const auto d = traffic.debug(car.id);
        ASSERT_GE(d.lane, 0);
        const auto& lane = net.lanes()[static_cast<std::size_t>(d.lane)];
        if (lane.toIntersection != 1)
            continue;
        EXPECT_FALSE(d.turning);
        EXPECT_LT(d.s, lane.line.length);
        if (car.speed < 0.05f)
            ++queued;
    }
    EXPECT_GT(queued, 2);
    // Back to cycling: traffic goes through the corner again.
    lights.reset();
    std::set<int> crossed;
    for (int i = 0; i < 30 * 60; ++i) {
        lights.update(ai::kAiStepSeconds);
        traffic.step(ai::kAiStepSeconds, player, {}, 0);
        for (const auto& car : traffic.cars()) {
            const auto d = traffic.debug(car.id);
            if (d.turning && d.lane >= 0 && net.lanes()[static_cast<std::size_t>(d.lane)].toIntersection == 1)
                crossed.insert(car.id);
        }
    }
    EXPECT_GT(crossed.size(), 2u);
}

TEST(AiTraffic, CarsKeepTheirDistance) {
    // Round and round the block: no car ever drives into the one ahead.
    const auto map = square();
    const auto net = ai::RoadNetwork::build(map, {});
    ai::TrafficLights lights;
    lights.build(net);
    ai::TrafficSettings settings;
    settings.density = 1.0f;
    ai::Traffic traffic(net, lights, {sedan()}, settings, 7);
    traffic.populateAll();
    int minDistanceViolations = 0;
    for (int i = 0; i < 30 * 120; ++i) {
        lights.update(ai::kAiStepSeconds);
        traffic.step(ai::kAiStepSeconds, {1000, 0, 1000}, {}, 0);
        for (const auto& car : traffic.cars()) {
            const auto d = traffic.debug(car.id);
            if (d.lead >= 0 && !d.turning && !d.changingLane && d.leadDistance < 4.0f)
                ++minDistanceViolations;
        }
    }
    EXPECT_EQ(minDistanceViolations, 0);
}

// MM1's aiMap::Init: every type gets its quota (share x count x 0.01) plus
// one car, pass after pass, until the pool is full.
TEST(Mm1Traffic, TypesComeInTurnByMm1sShares) {
    const std::vector<int> order = ai::mm1AmbientTypeOrder(ai::kMm1AmbientShares, 100);
    ASSERT_EQ(order.size(), 100u);
    for (int t = 0; t < 13; ++t)
        EXPECT_EQ(order[static_cast<std::size_t>(t)], t); // the first pass: each type once, in order
    std::array<int, 13> counts{};
    for (int t : order)
        ++counts[static_cast<std::size_t>(t)];
    // Pass 11 is cut short after vasedanl and vacompact.
    EXPECT_EQ(counts, (std::array<int, 13>{11, 12, 6, 4, 12, 6, 4, 11, 4, 4, 11, 11, 4}));
    // Shares adding up to less than 100: MM1's loop stops after a pass gives out nothing (here after 8
    // cars); OpenMM2 hands out the rest in turn.
    EXPECT_EQ(ai::mm1AmbientTypeOrder(std::array{50, 10}, 10),
              (std::vector<int>{0, 1, 0, 1, 0, 0, 0, 0, 0, 1}));
    EXPECT_TRUE(ai::mm1AmbientTypeOrder({}, 10).empty());
    EXPECT_TRUE(ai::mm1AmbientTypeOrder(ai::kMm1AmbientShares, 0).empty());
}

// An MM1 city's pool (city::AiMap::mm1) takes its types by that rule; MM2's
// draws each (pickType).
TEST(Mm1Traffic, AnMm1CitysPoolTakesMm1sTypes) {
    auto map = square();
    map.mm1 = true;
    const auto net = ai::RoadNetwork::build(map, {});
    ai::TrafficLights lights;
    lights.build(net);
    ai::TrafficSettings settings;
    settings.density = 1.0f;
    settings.poolSize = 10;
    settings.types = {{"vasedans", 0.5f, 0.0f}, {"vabus", 1.0f, 0.0f}};
    ai::VehicleData car = sedan(), bus = sedan();
    car.model = "vasedans";
    bus.model = "vabus";
    ai::Traffic traffic(net, lights, {car, bus}, settings, 1);
    traffic.populateAll();
    traffic.step(ai::kAiStepSeconds, {1000, 0, 1000}, {}, 0);
    ASSERT_FALSE(traffic.cars().empty());
    // Shares 10 and 3 of 10 cars: quotas 1 and 0 (1.0f is 100 x 0.01f in 32-bit floats).
    const std::vector<int> order{0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    EXPECT_EQ(ai::mm1AmbientTypeOrder(std::array{10, 3}, 10), order);
    for (const ai::AmbientCar& c : traffic.cars())
        EXPECT_EQ(c.model, order[static_cast<std::size_t>(c.id)] == 0 ? "vasedans" : "vabus") << c.id;
}

TEST(Mm1VehicleData, ReadsMm1sAiVehicleDataBlock) {
    // An aiVehicleData block laid out as MM1's mm1/tune/<model>.aivehicledata (invented values).
    const char* text = "aiVehicleData :12345678 {\n"
                       "    NodeName \"testcar\"\n"
                       "    Size 2.5 1.5 5\n"
                       "    Mass 1234 \n"
                       "    Friction 0.65 \n"
                       "    SuspensionLimit 0.125 \n"
                       "    TireRadius 0.42 \n"
                       "    FLOff -0.9 0.35 -1.75\n"
                       "    FROff 0.9\t0.35 -1.75\n"
                       "    BLOff -0.9 0.35 1.6\n"
                       "    BROff 0.9 0.35 1.6\n"
                       "}\n";
    const auto d = ai::parseMm1VehicleData("TESTCAR", text);
    ASSERT_TRUE(d);
    EXPECT_EQ(d->model, "testcar");
    EXPECT_FLOAT_EQ(d->size.z, 5.0f);
    EXPECT_FLOAT_EQ(d->mass, 1234.0f);
    EXPECT_FLOAT_EQ(d->friction, 0.65f);
    EXPECT_FLOAT_EQ(d->limit, 0.125f);
    EXPECT_FLOAT_EQ(d->wheelRadius, 0.42f);
    EXPECT_EQ(d->wheelCount, 4);
    EXPECT_FLOAT_EQ(d->wheels[0].x, -0.9f);
    EXPECT_FLOAT_EQ(d->wheels[1].x, 0.9f); // a tab between the numbers
    EXPECT_FLOAT_EQ(d->wheels[1].y, 0.35f);
    EXPECT_FLOAT_EQ(d->wheels[3].z, 1.6f);
    EXPECT_FLOAT_EQ(d->cg.y, 1.5f * 0.5f); // inferred: MM1 gives none
    EXPECT_FALSE(ai::parseMm1VehicleData("x", "nothing here"));
}
