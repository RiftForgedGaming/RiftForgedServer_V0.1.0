#include "pch.h"
#include "include/RiftGameSim/RiftGameSim.hpp"

#include <array>
#include <unordered_map>
#include <string>
#include <vector>
#include <iostream>
#include <cstdint>

namespace {

    static int gFails = 0;

    static void Fail(const char* expr, const char* file, int line) {
        ++gFails;
        std::cerr << "[FAIL] " << file << ":" << line << " :: " << expr << "\n";
    }

#define CHECK(x) do { if (!(x)) ::Fail(#x, __FILE__, __LINE__); } while (0)
#define CHECK_EQ(a,b) do { auto _a=(a); auto _b=(b); if (!(_a==_b)) { ++::gFails; std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " :: " #a " == " #b "  (got " << _a << " vs " << _b << ")\n"; } } while(0)

    static inline std::uint32_t Id32FromStr(const std::string& s) {
        return static_cast<std::uint32_t>(std::hash<std::string>{}(s));
    }
    static inline std::uint64_t Id64FromStr(const std::string& s) {
        return static_cast<std::uint64_t>(std::hash<std::string>{}(s));
    }

    struct TestParticleBank final : public RiftParticles::IParticleBank {
        std::array<int, static_cast<size_t>(RiftParticles::Particle::COUNT)> c{};

        int count(RiftParticles::Particle p) const override {
            return c[static_cast<size_t>(p)];
        }

        bool consume(RiftParticles::Particle p, int qty) override {
            if (qty < 0) return false;
            auto& v = c[static_cast<size_t>(p)];
            if (v < qty) return false;
            v -= qty;
            return true;
        }
    };

    struct TestElementsBank final : public RiftElements::IMaterialBank {
        std::unordered_map<RiftElements::ElementId, int> elements;
        std::unordered_map<RiftElements::MaterialId, int> mats;

        void addElement(RiftElements::ElementId e, int qty) { elements[e] += qty; }
        void addMaterial(RiftElements::MaterialId m, int qty) { mats[m] += qty; }

        int countElement(RiftElements::ElementId e) const override {
            auto it = elements.find(e);
            return (it == elements.end()) ? 0 : it->second;
        }

        bool consumeElement(RiftElements::ElementId e, int qty) override {
            auto& v = elements[e];
            if (qty >= 0) {
                if (v < qty) return false;
                v -= qty;
            }
            else {
                v += (-qty);
            }
            return true;
        }

        int countMaterial(RiftElements::MaterialId m) const override {
            auto it = mats.find(m);
            return (it == mats.end()) ? 0 : it->second;
        }

        bool consumeMaterial(RiftElements::MaterialId m, int qty) override {
            auto& v = mats[m];
            if (qty >= 0) {
                if (v < qty) return false;
                v -= qty;
            }
            else {
                v += (-qty);
            }
            return true;
        }

        bool grantMaterial(RiftElements::MaterialId m, int qty) override {
            if (qty < 0) return false;
            mats[m] += qty;
            return true;
        }
    };

    struct TestCraftMatBank final : public RiftCraft::IMaterialBank {
        std::unordered_map<RiftCraft::MaterialId, int> mats;

        void add(RiftCraft::MaterialId m, int qty) { mats[m] += qty; }

        int count(RiftCraft::MaterialId m) const override {
            auto it = mats.find(m);
            return (it == mats.end()) ? 0 : it->second;
        }

        bool consume(RiftCraft::MaterialId m, int qty) override {
            if (qty < 0) return false;
            auto& v = mats[m];
            if (v < qty) return false;
            v -= qty;
            return true;
        }

        bool grant(RiftCraft::MaterialId m, int qty) override {
            if (qty < 0) return false;
            mats[m] += qty;
            return true;
        }
    };

    struct TestCraftParticleBank final : public RiftCraft::IParticleBank {
        std::unordered_map<std::string, int> p;

        void add(const std::string& id, int qty) { p[id] += qty; }

        int count(const std::string& pid) const override {
            auto it = p.find(pid);
            return (it == p.end()) ? 0 : it->second;
        }

        bool consume(const std::string& pid, int qty) override {
            if (qty < 0) return false;
            auto& v = p[pid];
            if (v < qty) return false;
            v -= qty;
            return true;
        }
    };

    static void Test_Boot_And_Particles(RF::GameSim::RiftGameSim& sim) {
        RF::GameSim::ContentPaths paths{};
        CHECK(sim.BootContent(paths));

        const auto ironE = Id32FromStr("ELM_IRON");

        auto tri = RiftParticles::Triad::Canonical(
            RiftParticles::Particle::SOL,
            RiftParticles::Particle::SOL,
            RiftParticles::Particle::GLA
        );

        auto prev = sim.PreviewTriad(tri);
        CHECK(prev.status == RiftParticles::SynthesizeStatus::OK);
        CHECK(prev.element.has_value());
        CHECK_EQ(*prev.element, ironE);

        TestParticleBank bank{};
        bank.c[static_cast<size_t>(RiftParticles::Particle::SOL)] = 2;
        bank.c[static_cast<size_t>(RiftParticles::Particle::GLA)] = 1;

        RiftParticles::ElementId outE = 0;
        auto st = sim.SynthesizeTriad(bank, tri, outE, 1, true);
        CHECK(st == RiftParticles::SynthesizeStatus::OK);
        CHECK_EQ(outE, ironE);

        CHECK_EQ(bank.count(RiftParticles::Particle::SOL), 0);
        CHECK_EQ(bank.count(RiftParticles::Particle::GLA), 0);
    }

    static void Test_Elements_T2(RF::GameSim::RiftGameSim& sim) {
        const auto ironE = Id32FromStr("ELM_IRON");
        const auto oreId = Id32FromStr("ORE_IRON_T2");
        const auto barId = Id32FromStr("BAR_IRON_T2");

        RiftElements::GateContext gBadRL{ "SMELT", 9 };
        auto p0 = sim.PreviewMatter(ironE, RiftElements::Catalyst::SOL, gBadRL);
        CHECK(p0.first == RiftElements::Status::RL_FORBIDDEN);

        RiftElements::GateContext gFusion{ "SMELT", 10 };
        auto p1 = sim.PreviewMatter(ironE, RiftElements::Catalyst::SOL, gFusion);
        CHECK(p1.first == RiftElements::Status::OK);
        CHECK(p1.second.has_value());
        CHECK_EQ(*p1.second, oreId);

        TestElementsBank mb{};
        mb.addElement(ironE, 4);

        RiftElements::MaterialId outOre = 0;
        auto s1 = sim.FuseElementToMatter(mb, ironE, RiftElements::Catalyst::SOL, gFusion, 1, outOre);
        CHECK(s1 == RiftElements::Status::OK);
        CHECK_EQ(outOre, oreId);

        auto s2 = sim.FuseElementToMatter(mb, ironE, RiftElements::Catalyst::SOL, gFusion, 1, outOre);
        CHECK(s2 == RiftElements::Status::OK);
        CHECK_EQ(outOre, oreId);

        CHECK_EQ(mb.countElement(ironE), 0);
        CHECK_EQ(mb.countMaterial(oreId), 2);

        RiftElements::GateContext gRefine{ "FORGE", 20 };
        auto p2 = sim.PreviewRefine(oreId, oreId, RiftElements::Catalyst::SOL, gRefine);
        CHECK(p2.first == RiftElements::Status::OK);
        CHECK(p2.second.has_value());
        CHECK_EQ(*p2.second, barId);

        RiftElements::MaterialId outBar = 0;
        auto s3 = sim.RefineToStock(mb, oreId, oreId, RiftElements::Catalyst::SOL, gRefine, 1, outBar);
        CHECK(s3 == RiftElements::Status::OK);
        CHECK_EQ(outBar, barId);

        CHECK_EQ(mb.countMaterial(oreId), 0);
        CHECK_EQ(mb.countMaterial(barId), 1);
    }

    static void Test_Components(RF::GameSim::RiftGameSim& sim) {
        const auto core = Id64FromStr("PRT_EDGECORE_IRON_T2");
        const auto grip = Id64FromStr("PRT_GRIP_IRON_T2");
        const auto guard = Id64FromStr("PRT_GUARD_IRON_T2");

        RiftComponents::AssembleSpec spec{};
        spec.klass = "BladeWeapon";
        spec.core = core;
        spec.handling = grip;
        spec.mod = guard;

        auto pt = sim.PreviewAssembleTier(spec);
        CHECK(pt.first == RiftComponents::Status::OK);
        CHECK(pt.second.has_value());

        auto as = sim.Assemble(spec, 10);
        CHECK(as.first == RiftComponents::Status::OK);
        CHECK(as.second.has_value());

        const auto& item = *as.second;
        CHECK(item.klass == "BladeWeapon");
        CHECK(item.core == core);
        CHECK(item.handling == grip);
        CHECK(item.mod == guard);

        auto sw = sim.SwapPart(item, "CORE", core, 10);
        CHECK(sw.first == RiftComponents::Status::OK);
        CHECK(sw.second.has_value());
        CHECK(sw.second->core == core);
    }

    static void Test_Crafting_Safe(RF::GameSim::RiftGameSim& sim) {
        if (sim.CraftContentLoaded()) {
            std::cout << "[Info] Crafting content loaded (skipping strict UNKNOWN_RECIPE checks).\n";
            return;
        }

        RiftCraft::Gate g{ "FORGE", 99 };

        RiftCraft::PartId outP = 0;
        auto s = sim.FusePart(1, 2, g, outP);

        CHECK(s != RiftCraft::Status::OK);
        CHECK(s != RiftCraft::Status::BANK_ERROR);
    }

} // anon

int main() {
    std::cout << "== RiftGameSim_Tests ==\n";

    RF::GameSim::RiftGameSim sim{};

    Test_Boot_And_Particles(sim);
    Test_Elements_T2(sim);
    Test_Components(sim);
    Test_Crafting_Safe(sim);

    if (gFails == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }

    std::cout << "TEST FAILURES: " << gFails << "\n";
    return 1;
}
