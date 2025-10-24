// RiftAI - simple AI behaviors using RiftAPI eventually link to VAELITHAI (raggedy_anndy + SMIE)
#pragma once
#include <vector>
#include <algorithm>
#include <cmath>
#include <unordered_set>
#include "include/RiftAPI/RiftAPI.hpp"
#include <iostream>

#ifndef RAI_DEBUG
#define RAI_DEBUG 1
#endif
#if RAI_DEBUG
#define RAI_LOG_FIRE  1
#define RAI_LOG_MELEE 1
#else
#define RAI_LOG_FIRE  0
#define RAI_LOG_MELEE 0
#endif

namespace RiftAI {

    class Brain {
    public:
        explicit Brain(RiftAPI::API& api) : api_(api) {}

        // Tunables
        void setPlayerTag(const char* t) { playerTag_ = t ? t : playerTag_; }
        void setMinionTag(const char* t) { minionTag_ = t ? t : minionTag_; }
        void setChaseSpeed(float s) { chaseSpeed_ = s; }
        void setArriveR(float r) { arriveR_ = r; }
        void setAttackR(float r) { attackR_ = r; }
        void setAtkCD(float s) { attackCD_ = s; }

		// dt = delta time (seconds)
        void update(float dt) {
            if (dt <= 0.f) return;

            // collect ranged set once
            std::vector<RF::EntityID> rangedVec;
            std::unordered_set<uint32_t> ranged;
            if (auto& tc = api_.get().tagCollect) {
                tc("ai_ranged", rangedVec);
                ranged.reserve(rangedVec.size() * 2);
                for (auto e : rangedVec) ranged.insert(e.v);
            }

            // --- discover a primary player target (optional)
            players_.clear();
            RF::EntityID player{};
            RiftAPI::Vec3 goal{};
            bool havePlayer = false;

            if (auto& tagCollect = api_.get().tagCollect) tagCollect(playerTag_, players_);
            if (!players_.empty()) {
                const RF::EntityID p = players_.front();
                if (auto& isAlive = api_.get().isAlive; !isAlive || isAlive(p)) {
                    const auto pt = api_.get().getTransform(p);
                    goal = RiftAPI::Vec3{ pt.px, pt.py, pt.pz };
                    player = p; havePlayer = true;
                }
            }
            // NOTE: do NOT return here; wanderers still tick without a player

            // --- MINIONS: only if we have a valid player
            if (havePlayer) {
                minions_.clear();
                if (auto& tagCollect = api_.get().tagCollect) tagCollect(minionTag_, minions_);

                for (RF::EntityID m : minions_) {
                    if (auto& isAlive = api_.get().isAlive; isAlive && !isAlive(m)) continue;

                    const auto mt = api_.get().getTransform(m);
                    const float dx = goal.x - mt.px;
                    const float dy = goal.y - mt.py;
                    const float d2 = dx * dx + dy * dy;
                    const float dist = std::sqrt(std::max(d2, 0.0f));

                    if (auto& face = api_.get().faceYaw; face) face(m, std::atan2(-dx, dy));

                    const bool isRanged = ranged.count(m.v) != 0;

                    // Ranged requires LOS; melee ignores LOS for now
                    if (isRanged) {
                        if (auto& los = api_.get().losRay; los) {
                            const RiftAPI::Vec3 a{ mt.px, mt.py, mt.pz };
                            if (!los(a, goal)) {
                                // drift toward last known
                                steerVelocity_(m, dx, dy, dt, chaseSpeed_ * 0.35f);
                                continue;
                            }
                        }
                    }

                    if (isRanged) {
                        auto& cd = cooldown_[m.v]; cd -= dt;
                        if (cd <= 0.f && dist <= 18.0f) {
#if RAI_LOG_FIRE
                            std::cout << "[ai] ranged fire eid=" << m.v << " d=" << dist << "\n";
#endif
                            if (auto& bow = api_.get().fireBow; bow) {
                                RiftAPI::Vec3 tgt{ goal.x, goal.y, goal.z + 1.2f };
                                bow(m, tgt, /*range*/18.f, /*dmg*/45);
                            }
                            else if (auto& fire = api_.get().fireRay; fire) {
                                RiftAPI::Vec3 tgt{ goal.x, goal.y, goal.z + 0.6f };
                                fire(m, tgt);
                            }
                            cd = isRanged ? cd_bow_ : cd_melee_;
                        }
                        // spacing (optional)
                        if (dist < attackR_) steerVelocity_(m, -dx, -dy, dt, chaseSpeed_ * 0.75f);
                        else if (dist > arriveR_) steerVelocity_(m, dx, dy, dt, chaseSpeed_);
                        else steerVelocity_(m, dx, dy, dt, chaseSpeed_ * (dist / arriveR_));
                    }
                    else {
                        // melee
                        auto& cd = cooldown_[m.v]; cd -= dt;
                        if (dist <= attackR_ && cd <= 0.f) {
#if RAI_LOG_MELEE
                            std::cout << "[ai] melee TRY eid=" << m.v << " d=" << dist << "\n";
#endif
                            if (auto& swing = api_.get().meleeSwing; swing) {
                                swing(m, attackR_, /*dmg*/35); // physics sweep + damage inside
                            }
                            else if (auto& dmg = api_.get().applyDamage; dmg) {
                                dmg(player, m, 5); // fallback
                            }
                            cd = isRanged ? cd_bow_ : cd_melee_;
                        }
                        else {
                            const float targetSpeed =
                                (dist > arriveR_) ? chaseSpeed_
                                : (dist < 1e-3f ? 0.f : chaseSpeed_ * (dist / arriveR_));
                            steerVelocity_(m, dx, dy, dt, targetSpeed);
                        }
                    }
                }
            } // end minions

            // --- WANDERERS: always tick, independent of player
            wanderers_.clear();
            if (auto& tc = api_.get().tagCollect) tc(wandererTag_, wanderers_);

            for (RF::EntityID w : wanderers_) {
                // seed
                auto& WD = wander_[w.v];
                const auto wt = api_.get().getTransform(w);
                RiftAPI::Vec3 pos{ wt.px, wt.py, wt.pz };
                if (WD.rng == 0) {
                    WD.home = pos;
                    WD.rng = (w.v ^ 0x9e3779b9u);
                    WD.speed = 2.0f + 1.5f * wrand01_(WD.rng);
                    WD.radius = 12.f + 12.f * wrand01_(WD.rng);
                    WD.hasGoal = false;
                }

                if (WD.idleS > 0.f) {
                    WD.idleS -= dt;
                    if (auto& vel = api_.get().setDesiredVelocity) vel(w, RiftAPI::Vec3{ 0,0,0 });
                    continue;
                }

                const float gx = WD.goal.x - pos.x, gy = WD.goal.y - pos.y;
                const float g2 = gx * gx + gy * gy;
                const bool needGoal = !WD.hasGoal || g2 < 0.6f * 0.6f;

                if (needGoal) {
                    if (wrand01_(WD.rng) < 0.18f) WD.idleS = 0.5f + 1.2f * wrand01_(WD.rng);
                    WD.goal = pick_wander_goal_(WD, pos);
                    WD.hasGoal = true;
                }

                const float dx = WD.goal.x - pos.x, dy = WD.goal.y - pos.y;
                const float len2 = dx * dx + dy * dy;
                if (len2 > 1e-6f) {
                    const float inv = 1.0f / std::sqrt(len2);
                    const float vx = dx * inv * WD.speed;
                    const float vy = dy * inv * WD.speed;
                    if (auto& vel = api_.get().setDesiredVelocity) vel(w, RiftAPI::Vec3{ vx, vy, 0 });
                    if (auto& face = api_.get().faceYaw) face(w, std::atan2(-dx, dy));
                }
                else {
                    if (auto& vel = api_.get().setDesiredVelocity) vel(w, RiftAPI::Vec3{ 0,0,0 });
                }

                // soft leash
                const float hx = pos.x - WD.home.x, hy = pos.y - WD.home.y;
                const float h2 = hx * hx + hy * hy;
                const float leash = 1.25f * WD.radius;
                if (h2 > leash * leash) {
                    WD.goal = pick_wander_goal_(WD, WD.home);
                    WD.hasGoal = true;
                }
            }
        }



    private:
        RiftAPI::API& api_;
        std::vector<RF::EntityID> players_;
        std::vector<RF::EntityID> minions_;
		std::vector<RF::EntityID> bosses_;
		std::vector<RF::EntityID> guards_;
        std::vector<RF::EntityID> ranged_minions_;
        std::unordered_map<uint32_t, float> cooldown_; // per-minion attack cd

        const char* playerTag_ = "player";
        const char* minionTag_ = "ai_minion";
        const char* bossTag_ = "ai_boss";
		const char* rangedTag_ = "ai_ranged";
        const char* wandererTag_ = "ai_wanderer";
        const char* guardTag_ = "ai_guard";

        float chaseSpeed_ = 6.5f;   // m/s
        float arriveR_ = 1.0f;   // m
        float attackR_ = 2.6f;   // m
        float attackCD_ = 0.90f;   // s
        float cd_melee_ = 0.9f;
        float cd_bow_ = 1.4f;
        float cd_gun_ = 0.5f;

        void steerVelocity_(RF::EntityID m, float dx, float dy, float /*dt*/, float speed) {
            if (!api_.get().setDesiredVelocity) return;
            if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(speed)) return;

            const float len2 = dx * dx + dy * dy;
            if (len2 < 1e-12f || speed <= 0.f) {
                api_.get().setDesiredVelocity(m, RiftAPI::Vec3{ 0,0,0 });
                return;
            }
            const float inv = 1.0f / std::sqrt(len2);
            const float vx = dx * inv * speed;
            const float vy = dy * inv * speed;
            if (!std::isfinite(vx) || !std::isfinite(vy)) return;

            api_.get().setDesiredVelocity(m, RiftAPI::Vec3{ vx, vy, 0 });
        }
        struct WanderData {
            RiftAPI::Vec3 home{ 0,0,0 };
            RiftAPI::Vec3 goal{ 0,0,0 };
            float  idleS = 0.f;
            float  speed = 2.2f;   // wander speed
            float  radius = 18.f;   // roam radius around home
            uint32_t rng = 0;
            bool   hasGoal = false;
        };
        std::unordered_map<uint32_t, WanderData> wander_;
        std::vector<RF::EntityID> wanderers_;

        static inline float wrand01_(uint32_t& s) {
            // xorshift32
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            return (s & 0x00ffffffu) / 16777216.0f;
        }
        RiftAPI::Vec3 pick_wander_goal_(WanderData& W, const RiftAPI::Vec3& cur) {
            // biased to the ring 30–100% of radius
            float r = W.radius * (0.30f + 0.70f * wrand01_(W.rng));
            float a = 6.2831853f * wrand01_(W.rng);
            RiftAPI::Vec3 g{ W.home.x + r * std::cos(a), W.home.y + r * std::sin(a), cur.z };
            if (auto& proj = api_.get().projectToNav) g = proj(g); // snap to nav if available
            return g;
        }

    };

} // namespace RiftAI
