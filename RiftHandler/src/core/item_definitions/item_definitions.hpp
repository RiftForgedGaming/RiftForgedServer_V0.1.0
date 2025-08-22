#pragma once
#include <cstdint>
#include "../common_types/common_types.hpp"

namespace RiftHandler::Shared::Items {

    using Shared::DamageType;
    using Shared::StatusEffectCategory;

#pragma pack(push, 1)

    // ------------------------
    // Core Item Enumerations
    // ------------------------

    enum class ItemType : uint16_t {
        NONE = 0,
        CURRENCY_SHIMMER,

        WEAPON_SWORD, WEAPON_AXE, WEAPON_MAUL, WEAPON_BOW, WEAPON_GUN_1H, WEAPON_GUN_2H, WEAPON_WAND, WEAPON_STAFF,

        ARMOR_HEAD_LIGHT, ARMOR_HEAD_MEDIUM, ARMOR_HEAD_HEAVY,
        ARMOR_CHEST_LIGHT, ARMOR_CHEST_MEDIUM, ARMOR_CHEST_HEAVY,
        ARMOR_HANDS_LIGHT, ARMOR_HANDS_MEDIUM, ARMOR_HANDS_HEAVY,
        ARMOR_FEET_LIGHT, ARMOR_FEET_MEDIUM, ARMOR_FEET_HEAVY,
        ARMOR_BELT_LIGHT, ARMOR_BELT_MEDIUM, ARMOR_BELT_HEAVY,
        ARMOR_SHIELD_LIGHT, ARMOR_SHIELD_HEAVY,

        ACCESSORY_AMULET, ACCESSORY_RING,

        CONSUMABLE_POTION, CONSUMABLE_ELIXIR, CONSUMABLE_FOOD, CONSUMABLE_RIFT_TONIC, CONSUMABLE_SCROLL,

        MATERIAL_ELEMENTAL_AIR_SOLIDIFIED, MATERIAL_ELEMENTAL_WATER_SOLIDIFIED, MATERIAL_ELEMENTAL_FIRE_SOLIDIFIED, MATERIAL_ELEMENTAL_EARTH_SOLIDIFIED,
        MATERIAL_METAL_BAR,
        MATERIAL_WOOD, MATERIAL_LEATHER, MATERIAL_CLOTH,

        MATERIAL_DUST_GILDING_EARLY_GAME, MATERIAL_DUST_GILDING_MID_GAME, MATERIAL_DUST_GILDING_LATE_GAME, MATERIAL_DUST_GILDING_END_GAME,

        MATERIAL_ESSENCE_CLASS_CRAFTING_GENERAL_EARLY_GAME, MATERIAL_ESSENCE_CLASS_CRAFTING_GENERAL_MID_GAME,
        MATERIAL_ESSENCE_CLASS_CRAFTING_GENERAL_LATE_GAME, MATERIAL_ESSENCE_CLASS_CRAFTING_GENERAL_END_GAME,

        MATERIAL_COMPONENT_GEM, MATERIAL_COMPONENT_SPECIAL,

        ITEM_GILD_KIT_ELEMENTAL,
        ITEM_STAR_MAP_POINT_UPGRADE,
        TOKEN_CLASS_UNLOCK, TOKEN_FACTION_REPUTATION,
        ITEM_QUEST, ITEM_KEY, ITEM_RECIPE, ITEM_JUNK
    };

    enum class ItemRarity : uint8_t {
        NORMAL = 0, SHARP, MAGIC, RARE, LEGENDARY, EPIC, MYTHIC, META
    };

    enum class EquipmentSlot : uint8_t {
        NONE_SLOT = 0,
        HEAD, CHEST, HANDS, FEET, BELT,
        MAIN_HAND, OFF_HAND
    };

    enum class ItemMaterialTier : uint8_t {
        NONE_TIER = 0,
        TIER_0_BASE, TIER_1, TIER_2, TIER_3, TIER_4,
        TIER_LEGENDARY_BASE, TIER_EPIC_BASE, TIER_MYTHIC_BASE,
        TIER_ARTIFACT, TIER_TRANSCENDENT, TIER_META_BASE
    };

    enum class ConsumableEffectType : uint8_t {
        NONE_EFFECT = 0, RESTORE_HEALTH, RESTORE_WILL, APPLY_STATUS_EFFECT
    };

    enum class GildTargetType : uint8_t {
        WEAPON_TARGET = 0,
        ARMOR_TARGET
    };

    // ------------------------
    // Type-Specific Properties
    // ------------------------

    struct WeaponStaticProps {
        float base_physical_damage_min;
        float base_physical_damage_max;
        float attack_speed;
        float range_meters;
        float critical_hit_chance_base_percent;
        float critical_hit_damage_base_multiplier;
        bool  is_gildable;
    };

    struct ArmorStaticProps {
        float base_defense;
        float will_regeneration_penalty_percent;
        float movement_speed_reduction_percent;
        float block_damage_reduction_percent;
        float block_stamina_cost;
    };

    struct ConsumableStaticProps {
        ConsumableEffectType effect_type;
        float restore_amount_flat;
        float restore_amount_percent_max;
        StatusEffectCategory status_effect_to_apply;
        uint32_t effect_duration_ms;
        float usage_cooldown_sec;
    };

    struct GildKitStaticProps {
        DamageType element_type;
        GildTargetType target_type;
        uint8_t gild_tier;
    };

    struct StarMapPointUpgradeStaticProps {
        uint32_t points_granted;
    };

    struct ClassUnlockTokenStaticProps {
        char unlocks_target_id[36]; // UUID-style
    };

    // ------------------------
    // Union Type (Manually Tagged)
    // ------------------------

    enum class ItemPropertyType : uint8_t {
        NONE = 0,
        WEAPON,
        ARMOR,
        CONSUMABLE,
        GILDKIT,
        STARMAP,
        CLASS_UNLOCK
    };

    struct ItemPropertiesUnion {
        ItemPropertyType type;

        union {
            WeaponStaticProps weapon;
            ArmorStaticProps armor;
            ConsumableStaticProps consumable;
            GildKitStaticProps gildkit;
            StarMapPointUpgradeStaticProps starmap;
            ClassUnlockTokenStaticProps class_unlock;
        };
    };

    // ------------------------
    // Master Item Definition
    // ------------------------

    struct ItemStaticDataDefinition {
        uint32_t definition_id;
        ItemType item_type;
        char     dev_name_tag[48];
        char     display_name_sid[48];
        char     description_sid[96];
        ItemRarity rarity;
        uint32_t max_stack_size;
        bool     is_unique;
        bool     is_quest_item;
        bool     can_be_sold_to_vendor;
        uint32_t vendor_sell_price_shimmer;
        uint32_t vendor_buy_price_shimmer;
        bool     is_tradable;
        char     icon_resource_id[48];
        char     model_resource_id[48];

        EquipmentSlot equip_slot;
        uint32_t required_level;

        ItemMaterialTier material_tier;
        uint32_t base_durability;

        ItemPropertiesUnion properties;
    };

#pragma pack(pop)

} // namespace RiftHandler::Shared::Items
