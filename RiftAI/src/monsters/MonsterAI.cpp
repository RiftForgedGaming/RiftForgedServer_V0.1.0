// MonsterAI.cpp implementation
#include "pch.h"
#include "MonsterAI.hpp"
#include <algorithm>
#include <cmath>

using namespace RiftAI;

static inline uint32_t eid_u32(RF::EntityID e) { return e.v; }
static inline float lenXY(const RiftAPI::Vec3& a, const RiftAPI::Vec3& b) {
    const float dx = b.x - a.x, dy = b.y - a.y; return std::sqrt(dx * dx + dy * dy);
}

// Nearby::id can be uint32_t or RF::EntityID depending on your Adapter.
// These helpers unify conversions so the threat map always uses uint32 keys.
static inline RF::EntityID to_eid(uint32_t u) { RF::EntityID e{}; e.v = u; return e; }
static inline RF::EntityID to_eid(RF::EntityID e) { return e; }

static inline uint32_t to_u32(uint32_t u) { return u; }
static inline uint32_t to_u32(RF::EntityID e) { return e.v; }

void MonsterAI::Attach(RF::EntityID id, const RiftAPI::Vec3& spawnPos,
    const MonsterTuning& tun, RiftAPI::API* apiRef,
    RFB::EventBus* busRef, uint16_t producer)
{
    self = id; home = spawnPos; T = tun; api = apiRef; bus = busRef; producerId = producer;
    state = MonsterState::Idle;
    lastStateChangeS = 0.f; lastResetS = -9999.f;
}

uint8_t MonsterAI::AiFlags() const {
    uint8_t f = 0;
    if (state == MonsterState::Combat)    f |= 0x1;
    if (state == MonsterState::Evading)   f |= 0x2;
    if (state == MonsterState::Returning) f |= 0x4;
    return f;
}

void MonsterAI::OnDamaged(RF::EntityID instigator, float amount, float nowS) {
    auto& e = threat[eid_u32(instigator)]; // key is uint32
    e.threat += (amount > 1.f ? amount : 1.f);
    e.lastHitS = nowS;
    if (state == MonsterState::Idle) { target = instigator; setState(MonsterState::Combat, nowS); }
}

void MonsterAI::OnTick(float dt, float nowS) {
    switch (state) {
    case MonsterState::Idle:      tickIdle(nowS, dt); break;
    case MonsterState::Combat:    tickCombat(nowS, dt); break;
    case MonsterState::Returning: tickReturning(nowS, dt); break;
    case MonsterState::Evading:   tickEvading(nowS, dt); break;
    }
}

void MonsterAI::setState(MonsterState s, float now) {
    state = s; lastStateChangeS = now;
    publish(EVT_MONSTER_STATE, MonsterStateEvt{ self, static_cast<uint8_t>(s) }, RFB::Stage::Gameplay);
}

bool MonsterAI::beyondLeash(const RiftAPI::Vec3& me) const { return lenXY(me, home) > T.leashRadius; }
bool MonsterAI::inAggroRange(const RiftAPI::Vec3& me) const { return lenXY(me, home) <= T.aggroRadius; }
bool MonsterAI::inAOI(const RiftAPI::Vec3& me) const { return lenXY(me, home) <= T.aoiRadius; }

// If your API grows an LOS hook later, swap this to call it.
bool MonsterAI::hasLOS(const RiftAPI::Vec3& a, const RiftAPI::Vec3& b) const {
    (void)a; (void)b;
    return true;
}

void MonsterAI::tryAcquire(float now) {
    if ((now - lastResetS) < T.reaggroCooldownS) return;
    if (!api) return;

    const auto meT = api->getTransform(self);
    RiftAPI::Vec3 me{ meT.px,meT.py,meT.pz };

    std::vector<RiftAPI::Nearby> hits;
    api->querySphere(me, T.aoiRadius, 0, hits);

    float best = -1.f; RF::EntityID pick{};
    for (auto& nb : hits) {
        RF::EntityID e = to_eid(nb.id);
        if (!api->isAlive(e)) continue;
        const auto tposT = api->getTransform(e);
        RiftAPI::Vec3 tpos{ tposT.px,tposT.py,tposT.pz };
        const float d = lenXY(me, tpos);
        if (d <= T.aggroRadius && hasLOS(me, tpos)) {
            auto& te = threat[to_u32(nb.id)];    // key by uint32_t
            const float seed = 1.f + (T.aggroRadius - d);
            if (te.threat < seed) te.threat = seed;
            if (te.threat > best) { best = te.threat; pick = e; }
        }
    }
    if (pick.v) {
        target = pick;
        publish(EVT_MONSTER_AGGRO, MonsterAggroEvt{ self, pick }, RFB::Stage::Gameplay);
        setState(MonsterState::Combat, now);
        lastSeenTargetS = now; lastSeenLOS_S = now;
    }
}

void MonsterAI::tickIdle(float now, float) {
    tryAcquire(now);
}

void MonsterAI::tickCombat(float now, float dt) {
    if (!api) { setState(MonsterState::Returning, now); return; }

    const auto meT = api->getTransform(self);
    RiftAPI::Vec3 me{ meT.px,meT.py,meT.pz };

    if (!target.v || !api->isAlive(target)) {
        softResetThreat(); setState(MonsterState::Returning, now); return;
    }
    const auto tt = api->getTransform(target);
    RiftAPI::Vec3 tp{ tt.px,tt.py,tt.pz };

    if (hasLOS(me, tp)) lastSeenLOS_S = now;
    if (lenXY(me, home) > T.leashRadius ||
        (now - lastSeenLOS_S) > T.losGraceS ||
        (now - lastSeenTargetS) > T.lostTargetTimeoutS)
    {
        publish(EVT_MONSTER_LEASH, MonsterLeashEvt{ self, target, home }, RFB::Stage::Gameplay);
        setState(MonsterState::Returning, now);
        return;
    }
    lastSeenTargetS = now;

    const float d = lenXY(me, tp);
    if (T.isRanged) {
        if (d < T.rangedPrefMin) {
            const float inv = (d > 1e-3f) ? (1.f / d) : 0.f;
            api->setDesiredVelocity(self, RiftAPI::Vec3{ (me.x - tp.x) * inv * 2.8f, (me.y - tp.y) * inv * 2.8f, 0.f });
        }
        else if (d > T.rangedPrefMax) {
            const float inv = (d > 1e-3f) ? (1.f / d) : 0.f;
            api->setDesiredVelocity(self, RiftAPI::Vec3{ (tp.x - me.x) * inv * 3.0f, (tp.y - me.y) * inv * 3.0f, 0.f });
        }
        else {
            api->setDesiredVelocity(self, RiftAPI::Vec3{ 0,0,0 });
            publish(EVT_MONSTER_ATTACK_INT, MonsterAttackIntentEvt{ self, target }, RFB::Stage::Gameplay);
        }
    }
    else {
        if (d > 2.0f) {
            const float inv = (d > 1e-3f) ? (1.f / d) : 0.f;
            api->setDesiredVelocity(self, RiftAPI::Vec3{ (tp.x - me.x) * inv * 3.0f, (tp.y - me.y) * inv * 3.0f, 0.f });
        }
        else {
            api->setDesiredVelocity(self, RiftAPI::Vec3{ 0,0,0 });
            publish(EVT_MONSTER_ATTACK_INT, MonsterAttackIntentEvt{ self, target }, RFB::Stage::Gameplay);
        }
    }
    api->faceYaw(self, std::atan2(-(tp.x - me.x), (tp.y - me.y)));

    float bestThr = -1.f; RF::EntityID best = target;
    std::vector<RiftAPI::Nearby> hits;
    api->querySphere(me, T.aoiRadius, 0, hits);
    for (auto& nb : hits) {
        auto it = threat.find(to_u32(nb.id));    // find by uint32_t
        if (it == threat.end()) continue;
        const auto pt = api->getTransform(to_eid(nb.id));
        RiftAPI::Vec3 p{ pt.px,pt.py,pt.pz };
        if (it->second.threat > bestThr && hasLOS(me, p)) { bestThr = it->second.threat; best = to_eid(nb.id); }
    }
    target = best;

    for (auto itT = threat.begin(); itT != threat.end(); ) {
        itT->second.threat = std::max(0.f, itT->second.threat - T.threatDecayPerS * dt);
        if (itT->second.threat <= 0.01f) itT = threat.erase(itT); else ++itT;
    }
}

void MonsterAI::tickReturning(float now, float) {
    if (!api) { setState(MonsterState::Idle, now); return; }
    const auto meT = api->getTransform(self);
    RiftAPI::Vec3 me{ meT.px,meT.py,meT.pz };
    const float d = lenXY(me, home);
    if (d > 0.5f) {
        const float inv = (d > 1e-3f) ? (1.f / d) : 0.f;
        api->setDesiredVelocity(self, RiftAPI::Vec3{ (home.x - me.x) * inv * 3.2f, (home.y - me.y) * inv * 3.2f, 0.f });
        setState(MonsterState::Evading, now);
        return;
    }
    if ((now - lastStateChangeS) >= T.resetDelayS) {
        fullResetAtHome(now);
        setState(MonsterState::Idle, now);
    }
}

void MonsterAI::tickEvading(float now, float) {
    if (!api) { setState(MonsterState::Idle, now); return; }
    const auto meT = api->getTransform(self);
    RiftAPI::Vec3 me{ meT.px,meT.py,meT.pz };
    const float d = lenXY(me, home);
    if (d <= 0.5f) {
        api->setDesiredVelocity(self, RiftAPI::Vec3{ 0,0,0 });
        fullResetAtHome(now);
        setState(MonsterState::Idle, now);
    }
    else {
        const float inv = (d > 1e-3f) ? (1.f / d) : 0.f;
        api->setDesiredVelocity(self, RiftAPI::Vec3{ (home.x - me.x) * inv * 3.2f, (home.y - me.y) * inv * 3.2f, 0.f });
    }
}

void MonsterAI::softResetThreat() {
    target = RF::EntityID{};
    for (auto& kv : threat) kv.second.threat *= 0.25f;
}
void MonsterAI::fullResetAtHome(float now) {
    threat.clear(); target = RF::EntityID{}; lastResetS = now;
}
