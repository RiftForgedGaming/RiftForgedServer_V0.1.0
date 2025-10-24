// RS_CreateMonster.cpp
// Minimal bridge so RiftAPI (or anything else) can spawn monsters
// without including private RiftState internals.

#include "include/RiftState/RiftState.hpp"

extern "C" RF::EntityID RS_CreateMonster(RF::RiftState& st,
    RF::EntityFlags archetype,
    const RF::Transform& xf,
    int level)
{
    RF::MonsterCreateParams mp{};
    mp.archetype_id = archetype;
    mp.initial_transform = xf;
    mp.level = level;
    return st.create_monster(mp);
}
