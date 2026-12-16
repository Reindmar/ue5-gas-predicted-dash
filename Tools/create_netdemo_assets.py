"""Creates the project's own assets under /Game/NetDemo: input, gameplay effects, abilities, character, game mode, map.

Run from the project folder with the editor closed (see Tools/CreateAssets.bat):
    UnrealEditor-Cmd.exe OnlineThirdPerson.uproject -run=pythonscript -script=Tools/create_netdemo_assets.py -EnablePlugins=PythonScriptPlugin

Safe to run again: an asset that already exists is opened and every value listed in the tables below is written into it,
so this file is the readable description of what the binary assets contain. Values changed in the editor are overwritten
by the next run unless they are copied into the tables first. Assets that are no longer in the tables are reported, not deleted.
"""
import math

import unreal

ROOT = "/Game/NetDemo"
ATTRIBUTE_SET = "/Script/OnlineThirdPerson.NetDemoAttributeSet"

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)


# ----------------------------------------------------------------------------------------------------------------------
# Helpers
# ----------------------------------------------------------------------------------------------------------------------

def log(message):
    unreal.log("NetDemoAssets: " + message)


def struct_from_text(struct_type, text):
    """Builds a struct from its text form. Needed where struct members are EditDefaultsOnly and reject direct assignment."""
    value = struct_type()
    value.import_text(text)
    return value


def tag(name):
    return struct_from_text(unreal.GameplayTag, '(TagName="%s")' % name)


def tags_text(names):
    return "(GameplayTags=(%s))" % ",".join('(TagName="%s")' % name for name in names)


def tags(names):
    return struct_from_text(unreal.GameplayTagContainer, tags_text(names))


def key(name):
    return struct_from_text(unreal.Key, name)


written_assets = set()


def load_or_create(name, folder, asset_class, factory):
    path = "%s/%s" % (folder, name)
    written_assets.add(path)
    if assets.does_asset_exist(path):
        return assets.load_asset(path)
    return asset_tools.create_asset(name, folder, asset_class, factory)


def load_or_create_blueprint(name, folder, parent_class):
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", parent_class)
    blueprint = load_or_create(name, folder, None, factory)
    # An asset from an earlier run may have been made from another class.
    if unreal.BlueprintEditorLibrary.get_blueprint_parent_class(blueprint) != parent_class.static_class():
        unreal.BlueprintEditorLibrary.reparent_blueprint(blueprint, parent_class)
    return blueprint


def load_or_create_data_asset(name, folder, asset_class):
    factory = unreal.DataAssetFactory()
    factory.set_editor_property("data_asset_class", asset_class)
    return load_or_create(name, folder, asset_class, factory)


def defaults_of(blueprint):
    return unreal.get_default_object(blueprint.generated_class())


def finish_blueprint(blueprint):
    if not unreal.BlueprintEditorLibrary.compile_blueprint(blueprint):
        raise RuntimeError("Blueprint did not compile: %s" % blueprint.get_path_name())
    assets.save_loaded_asset(blueprint, False)


# ----------------------------------------------------------------------------------------------------------------------
# Input: actions, key mapping, action-to-tag table
# ----------------------------------------------------------------------------------------------------------------------

INPUT_FOLDER = ROOT + "/Input"

# name -> value type
INPUT_ACTIONS = {
    "IA_Move": unreal.InputActionValueType.AXIS2D,
    "IA_Look": unreal.InputActionValueType.AXIS2D,
    "IA_Jump": unreal.InputActionValueType.BOOLEAN,
    "IA_Ability_Dash": unreal.InputActionValueType.BOOLEAN,
    "IA_Ability_Sprint": unreal.InputActionValueType.BOOLEAN,
    "IA_Ability_Attack": unreal.InputActionValueType.BOOLEAN,
    "IA_Ability_SlowShot": unreal.InputActionValueType.BOOLEAN,
    "IA_Ability_StunStrike": unreal.InputActionValueType.BOOLEAN,
    "IA_Ability_Regeneration": unreal.InputActionValueType.BOOLEAN,
}

# (action, key, modifiers). IA_Move is (X = right, Y = forward): W and S are swizzled onto Y, S and A are negated.
KEY_MAPPINGS = [
    ("IA_Move", "W", ["swizzle"]),
    ("IA_Move", "S", ["swizzle", "negate"]),
    ("IA_Move", "D", []),
    ("IA_Move", "A", ["negate"]),
    ("IA_Look", "Mouse2D", ["negate_y"]),
    ("IA_Jump", "SpaceBar", []),
    ("IA_Ability_Sprint", "LeftShift", []),
    ("IA_Ability_Dash", "Q", []),
    ("IA_Ability_Attack", "LeftMouseButton", []),
    ("IA_Ability_SlowShot", "RightMouseButton", []),
    ("IA_Ability_StunStrike", "E", []),
    ("IA_Ability_Regeneration", "R", []),
]

# input action -> tag an ability is granted with (see ABILITY_SET)
ABILITY_INPUT_TAGS = {
    "IA_Ability_Dash": "InputTag.Ability.Dash",
    "IA_Ability_Sprint": "InputTag.Ability.Sprint",
    "IA_Ability_Attack": "InputTag.Ability.Attack",
    "IA_Ability_SlowShot": "InputTag.Ability.SlowShot",
    "IA_Ability_StunStrike": "InputTag.Ability.StunStrike",
    "IA_Ability_Regeneration": "InputTag.Ability.Regeneration",
}


# The keys of the demonstration itself, in a mapping context of their own: (action, key, property of the HUD's filming controls).
FILMING_KEYS = [
    ("IA_Filming_ToggleMode", "M", "toggle_mode_action"),
    ("IA_Filming_GoodNetwork", "One", "good_network_action"),
    ("IA_Filming_RandomLoss", "Two", "random_loss_action"),
    ("IA_Filming_LossBursts", "Three", "loss_bursts_action"),
    ("IA_Filming_DropConnection", "B", "drop_connection_action"),
]


def make_modifier(kind, outer):
    if kind == "swizzle":
        return unreal.new_object(unreal.InputModifierSwizzleAxis, outer)
    modifier = unreal.new_object(unreal.InputModifierNegate, outer)
    if kind == "negate_y":
        modifier.set_editor_property("x", False)
        modifier.set_editor_property("z", False)
    return modifier


def create_input_action(name, value_type):
    action = load_or_create(name, INPUT_FOLDER, unreal.InputAction, unreal.InputAction_Factory())
    action.set_editor_property("value_type", value_type)
    assets.save_loaded_asset(action, False)
    return action


def create_mapping_context(name, actions, key_mappings):
    mapping_context = load_or_create(name, INPUT_FOLDER, unreal.InputMappingContext, unreal.InputMappingContext_Factory())
    mappings = []
    for action_name, key_name, modifier_kinds in key_mappings:
        mapping = unreal.EnhancedActionKeyMapping()
        mapping.set_editor_property("action", actions[action_name])
        mapping.set_editor_property("key", key(key_name))
        mapping.set_editor_property("modifiers", [make_modifier(kind, mapping_context) for kind in modifier_kinds])
        mappings.append(mapping)
    mapping_data = mapping_context.get_editor_property("default_key_mappings")
    mapping_data.set_editor_property("mappings", mappings)
    mapping_context.set_editor_property("default_key_mappings", mapping_data)
    assets.save_loaded_asset(mapping_context, False)
    return mapping_context


def create_input():
    actions = {name: create_input_action(name, value_type) for name, value_type in INPUT_ACTIONS.items()}
    mapping_context = create_mapping_context("IMC_NetDemo", actions, KEY_MAPPINGS)

    input_config = load_or_create_data_asset("DA_InputConfig", INPUT_FOLDER, unreal.NetDemoInputConfig)
    entries = []
    for action_name, tag_name in ABILITY_INPUT_TAGS.items():
        entry = unreal.NetDemoInputAction()
        entry.set_editor_property("input_action", actions[action_name])
        entry.set_editor_property("input_tag", tag(tag_name))
        entries.append(entry)
    input_config.set_editor_property("ability_input_actions", entries)
    assets.save_loaded_asset(input_config, False)

    log("input: %d actions, %d key mappings" % (len(actions), len(KEY_MAPPINGS)))
    return actions, mapping_context, input_config


# ----------------------------------------------------------------------------------------------------------------------
# Gameplay effects
# ----------------------------------------------------------------------------------------------------------------------

EFFECT_FOLDER = ROOT + "/Effects"

# duration: "instant", "infinite", seconds or a "Data." tag.  period: seconds between executions of the modifiers (0 = not periodic).
# A number written as a "Data." tag is not fixed here: the ability that applies the effect gives it (SetByCaller), so one
# effect serves every ability that damages, stuns, slows or cools down.
# modifiers: (attribute, operation, value).  grants: tags the target owns while the effect is active.
# ongoing_require / ongoing_ignore: the effect is switched off while the target lacks / has these tags.
# cancels: active abilities with these tags are cancelled when the effect is applied.  single: re-applying refreshes
# the one active copy instead of adding another.
EFFECTS = {
    # Attributes start at zero in code. A maximum goes before the value it limits: the value is clamped to it.
    "GE_Character_InitialAttributes": dict(
        duration="instant",
        modifiers=[("MaxHealth", "Override", 100.0), ("Health", "Override", 100.0),
                   ("MaxStamina", "Override", 100.0), ("Stamina", "Override", 100.0),
                   ("MoveSpeed", "Override", 500.0)]),
    "GE_Stamina_Regeneration": dict(
        duration="infinite", period=0.1,
        modifiers=[("Stamina", "AddBase", 1.5)],
        ongoing_ignore=["State.Sprinting"]),
    "GE_Stamina_SprintDrain": dict(
        duration="infinite", period=0.1,
        modifiers=[("Stamina", "AddBase", -2.5)],
        ongoing_require=["State.Sprinting"]),
    "GE_Stamina_Exhausted": dict(duration=2.0, grants=["State.Exhausted"], single=True),

    "GE_Dash_Cost": dict(duration="instant", modifiers=[("Stamina", "AddBase", -25.0)]),

    # The ability adds its own cooldown tag to each application, so this effect grants none.
    "GE_Cooldown": dict(duration="Data.Duration"),

    # Damage goes through the Damage attribute, which the attribute set turns into a Health change.
    "GE_Damage": dict(duration="instant", modifiers=[("Damage", "AddBase", "Data.Damage")]),
    "GE_Slow": dict(
        duration="Data.Duration", modifiers=[("MoveSpeed", "MultiplyAdditive", "Data.Magnitude")], grants=["State.Slowed"], single=True),

    # State.Stunned and State.Dead stop movement and block abilities; whatever action is running is cancelled as well.
    "GE_Stun": dict(duration="Data.Duration", grants=["State.Stunned"], cancels=["Ability.Action"], single=True),
    "GE_Death": dict(duration="infinite", grants=["State.Dead"], cancels=["Ability.Action"]),

    # Healing goes through the Healing attribute the same way damage goes through Damage: 5 ticks of 8.
    "GE_Regeneration_Heal": dict(
        duration=5.0, period=1.0, modifiers=[("Healing", "AddBase", 8.0)], grants=["State.Regenerating"], single=True),
}


def attribute_text(name):
    return ('(AttributeName="%s",Attribute=%s:%s,AttributeOwner="/Script/CoreUObject.Class\'%s\'")'
            % (name, ATTRIBUTE_SET, name, ATTRIBUTE_SET))


def magnitude_text(value):
    """A fixed number, or a tag under which the applying ability gives the number."""
    if isinstance(value, str):
        return '(MagnitudeCalculationType=SetByCaller,SetByCallerMagnitude=(DataTag=(TagName="%s")))' % value
    return "(MagnitudeCalculationType=ScalableFloat,ScalableFloatMagnitude=(Value=%f))" % value


def magnitude(value):
    return struct_from_text(unreal.GameplayEffectModifierMagnitude, magnitude_text(value))


def scalable(value):
    result = unreal.ScalableFloat()
    result.set_editor_property("value", value)
    return result


def add_effect_component(effect_defaults, class_name, properties):
    """Gameplay effect components are not exposed to Python by name, so the class is loaded by path."""
    component_class = unreal.load_class(None, "/Script/GameplayAbilities." + class_name)
    component = unreal.new_object(component_class, effect_defaults)
    for property_name, value in properties.items():
        component.set_editor_property(property_name, value)
    components = list(effect_defaults.get_editor_property("ge_components"))
    components.append(component)
    effect_defaults.set_editor_property("ge_components", components)


def inherited_tags(names):
    return struct_from_text(unreal.InheritedTagContainer, "(Added=%s)" % tags_text(names))


def create_effect(name, duration, period=0.0, modifiers=(), grants=(), ongoing_require=(), ongoing_ignore=(), cancels=(), single=False):
    blueprint = load_or_create_blueprint(name, EFFECT_FOLDER, unreal.GameplayEffect)
    defaults = defaults_of(blueprint)

    policies = {"instant": unreal.GameplayEffectDurationType.INSTANT, "infinite": unreal.GameplayEffectDurationType.INFINITE}
    defaults.set_editor_property("duration_policy", policies.get(duration, unreal.GameplayEffectDurationType.HAS_DURATION))
    defaults.set_editor_property("duration_magnitude", magnitude(0.0 if duration in policies else duration))

    defaults.set_editor_property("period", scalable(period))
    defaults.set_editor_property("execute_periodic_effect_on_application", False)

    defaults.set_editor_property("modifiers", [
        struct_from_text(unreal.GameplayModifierInfo,
                         "(Attribute=%s,ModifierOp=%s,ModifierMagnitude=%s)" % (attribute_text(attribute), operation, magnitude_text(value)))
        for attribute, operation, value in modifiers])

    defaults.set_editor_property("stacking_type", unreal.GameplayEffectStackingType.AGGREGATE_BY_TARGET if single
                                 else unreal.GameplayEffectStackingType.NONE)
    defaults.set_editor_property("stack_limit_count", 1 if single else 0)

    defaults.set_editor_property("ge_components", [])
    if grants:
        add_effect_component(defaults, "TargetTagsGameplayEffectComponent",
                             {"InheritableGrantedTagsContainer": inherited_tags(grants)})
    if ongoing_require or ongoing_ignore:
        requirements = struct_from_text(unreal.GameplayTagRequirements,
                                        "(RequireTags=%s,IgnoreTags=%s)" % (tags_text(ongoing_require), tags_text(ongoing_ignore)))
        add_effect_component(defaults, "TargetTagRequirementsGameplayEffectComponent", {"OngoingTagRequirements": requirements})
    if cancels:
        add_effect_component(defaults, "CancelAbilityTagsGameplayEffectComponent",
                             {"InheritableCancelAbilitiesWithTagsContainer": inherited_tags(cancels)})

    finish_blueprint(blueprint)
    return blueprint.generated_class()


def create_effects():
    effect_classes = {name: create_effect(name, **definition) for name, definition in EFFECTS.items()}
    log("effects: %d" % len(effect_classes))
    return effect_classes


# ----------------------------------------------------------------------------------------------------------------------
# Montages: made from animations of the Third Person template content, which is not part of this repository
# ----------------------------------------------------------------------------------------------------------------------

MONTAGE_FOLDER = ROOT + "/Characters"

# montage -> source animation
MONTAGES = {
    "AM_Attack": "/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_01",
    "AM_SlowShot": "/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_03",
    "AM_StunStrike": "/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_ChargedAttack",
}


def create_montages():
    montages = {}
    for name, animation_path in MONTAGES.items():
        animation = unreal.load_asset(animation_path)
        factory = unreal.AnimMontageFactory()
        factory.set_editor_property("source_animation", animation)
        factory.set_editor_property("target_skeleton", animation.get_editor_property("skeleton"))
        montages[name] = load_or_create(name, MONTAGE_FOLDER, unreal.AnimMontage, factory)
        assets.save_loaded_asset(montages[name], False)
        log("montage %s: %.2f s" % (name, montages[name].get_play_length()))
    return montages


# ----------------------------------------------------------------------------------------------------------------------
# Abilities and the set that grants them
# ----------------------------------------------------------------------------------------------------------------------

ABILITY_FOLDER = ROOT + "/Abilities"
GAME_FOLDER = ROOT + "/Game"

# Every player-activated ability is refused while its owner has one of these tags.
ACTION_BLOCKERS = ["State.Dead", "State.Stunned"]

# parent: the C++ class.  tags: what the ability is, for effects that cancel abilities by tag.
# blocked_by: owner tags that refuse activation.  cost: the effect applied when the ability commits.
# cooldown: (tag the owner has meanwhile, seconds), applied with the shared GE_Cooldown.
# trigger: the gameplay event that starts the ability on the server instead of input.
# properties: the class's own settings; effects and montages are given by asset name, an effect to apply as
# (asset name, its numbers by tag).
ABILITIES = {
    "GA_Dash": dict(
        parent=unreal.NetDemoAbility_Dash, tags=["Ability.Action.Dash"], blocked_by=ACTION_BLOCKERS,
        cost="GE_Dash_Cost", cooldown=("Cooldown.Dash", 2.0),
        properties=dict(distance=1500.0, duration=1.0, speed_limit_on_finish=500.0)),
    # Nothing blocks the sprint ability: it only holds the request, and the movement component grants or refuses it
    # (SPRINT_BLOCKERS below). Pressing the key while exhausted therefore works like holding it through exhaustion.
    "GA_Sprint": dict(parent=unreal.NetDemoAbility_Sprint, tags=["Ability.Action.Sprint"]),
    "GA_Exhaustion": dict(
        parent=unreal.NetDemoAbility_SelfEffects, tags=["Ability.Passive.Exhaustion"], trigger="Event.Stamina.Depleted",
        properties=dict(effects_to_apply=[("GE_Stamina_Exhausted", {})])),

    "GA_Attack": dict(
        parent=unreal.NetDemoAbility_TraceAttack, tags=["Ability.Action.Attack"], blocked_by=ACTION_BLOCKERS,
        cooldown=("Cooldown.Attack", 0.8),
        properties=dict(range=250.0, trace_radius=40.0, server_range_tolerance=200.0,
                        target_effects=[("GE_Damage", {"Data.Damage": 20.0})], action_duration=0.6, montage="AM_Attack")),
    "GA_Death": dict(
        parent=unreal.NetDemoAbility_Death, tags=["Ability.Passive.Death"], trigger="Event.Health.Depleted",
        properties=dict(death_effect="GE_Death", respawn_delay=3.0)),

    # The same attack class with other numbers and effects: a long thin line that slows, a short thick one that stuns.
    "GA_SlowShot": dict(
        parent=unreal.NetDemoAbility_TraceAttack, tags=["Ability.Action.SlowShot"], blocked_by=ACTION_BLOCKERS,
        cooldown=("Cooldown.SlowShot", 4.0),
        properties=dict(range=1500.0, trace_radius=20.0, server_range_tolerance=300.0,
                        target_effects=[("GE_Damage", {"Data.Damage": 10.0}),
                                        ("GE_Slow", {"Data.Duration": 3.0, "Data.Magnitude": 0.5})],
                        action_duration=0.5, montage="AM_SlowShot")),
    "GA_StunStrike": dict(
        parent=unreal.NetDemoAbility_TraceAttack, tags=["Ability.Action.StunStrike"], blocked_by=ACTION_BLOCKERS,
        cooldown=("Cooldown.StunStrike", 8.0),
        properties=dict(range=250.0, trace_radius=40.0, server_range_tolerance=200.0,
                        target_effects=[("GE_Stun", {"Data.Duration": 1.5})], action_duration=0.8, montage="AM_StunStrike")),
    "GA_Regeneration": dict(
        parent=unreal.NetDemoAbility_SelfEffects, tags=["Ability.Action.Regeneration"], blocked_by=ACTION_BLOCKERS,
        cooldown=("Cooldown.Regeneration", 10.0),
        properties=dict(effects_to_apply=[("GE_Regeneration_Heal", {})])),
}

# ability asset -> input tag ("" = started by a gameplay event, not by input)
ABILITY_SET = {
    "GA_Dash": "InputTag.Ability.Dash",
    "GA_Sprint": "InputTag.Ability.Sprint",
    "GA_Exhaustion": "",
    "GA_Attack": "InputTag.Ability.Attack",
    "GA_Death": "",
    "GA_SlowShot": "InputTag.Ability.SlowShot",
    "GA_StunStrike": "InputTag.Ability.StunStrike",
    "GA_Regeneration": "InputTag.Ability.Regeneration",
}

# effects every character starts with
START_EFFECTS = ["GE_Character_InitialAttributes", "GE_Stamina_Regeneration", "GE_Stamina_SprintDrain"]


def create_abilities(effect_classes, montages):
    named_assets = dict(effect_classes, **montages)

    def resolve(value):
        """Replaces asset names with the assets, and (effect name, numbers by tag) with an effect to apply."""
        if isinstance(value, tuple):
            effect_name, numbers = value
            return struct_from_text(unreal.NetDemoEffectToApply, '(Effect="%s",Magnitudes=(%s))' % (
                effect_classes[effect_name].get_path_name(),
                ",".join('((TagName="%s"), %f)' % (tag_name, number) for tag_name, number in numbers.items())))
        if isinstance(value, str) and value in named_assets:
            return named_assets[value]
        if isinstance(value, list):
            return [resolve(item) for item in value]
        return value

    ability_classes = {}
    for name, definition in ABILITIES.items():
        blueprint = load_or_create_blueprint(name, ABILITY_FOLDER, definition["parent"])
        defaults = defaults_of(blueprint)

        defaults.set_editor_property("ability_tags", tags(definition.get("tags", [])))
        defaults.set_editor_property("activation_blocked_tags", tags(definition.get("blocked_by", [])))
        defaults.set_editor_property("cost_gameplay_effect_class", resolve(definition.get("cost")))
        cooldown_tag, cooldown_seconds = definition.get("cooldown", (None, 0.0))
        defaults.set_editor_property("cooldown_gameplay_effect_class", effect_classes["GE_Cooldown"] if cooldown_tag else None)
        defaults.set_editor_property("cooldown_tags", tags([cooldown_tag] if cooldown_tag else []))
        defaults.set_editor_property("cooldown_duration", cooldown_seconds)

        trigger = definition.get("trigger")
        defaults.set_editor_property("ability_triggers", [] if not trigger else [
            struct_from_text(unreal.AbilityTriggerData, '(TriggerTag=(TagName="%s"),TriggerSource=GameplayEvent)' % trigger)])
        # Gameplay events are raised on the server, so an ability they start runs there only and ignores any client
        # that asks for it. Everything else keeps the policies of its C++ class.
        class_defaults = unreal.get_default_object(definition["parent"])
        defaults.set_editor_property("net_execution_policy", unreal.GameplayAbilityNetExecutionPolicy.SERVER_ONLY if trigger
                                     else class_defaults.get_editor_property("net_execution_policy"))
        defaults.set_editor_property("net_security_policy", unreal.GameplayAbilityNetSecurityPolicy.SERVER_ONLY if trigger
                                     else class_defaults.get_editor_property("net_security_policy"))

        for property_name, value in definition.get("properties", {}).items():
            defaults.set_editor_property(property_name, resolve(value))

        finish_blueprint(blueprint)
        ability_classes[name] = blueprint.generated_class()
    log("abilities: %d" % len(ability_classes))
    return ability_classes


def create_ability_set(ability_classes, effect_classes):
    ability_set = load_or_create_data_asset("DA_AbilitySet_Default", GAME_FOLDER, unreal.NetDemoAbilitySet)
    entries = []
    for ability_name, input_tag_name in ABILITY_SET.items():
        entry = unreal.NetDemoAbilitySet_Ability()
        entry.set_editor_property("ability", ability_classes[ability_name])
        if input_tag_name:
            entry.set_editor_property("input_tag", tag(input_tag_name))
        entries.append(entry)
    ability_set.set_editor_property("granted_abilities", entries)
    ability_set.set_editor_property("granted_effects", [effect_classes[name] for name in START_EFFECTS])
    assets.save_loaded_asset(ability_set, False)
    return ability_set


# ----------------------------------------------------------------------------------------------------------------------
# Character and game mode
# ----------------------------------------------------------------------------------------------------------------------

# Mesh and animation come from the Third Person template content, which is not part of this repository.
CHARACTER_MESH = "/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple"
CHARACTER_ANIM_BLUEPRINT = "/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed"

# Movement settings of the character: tags that stop it, tags that refuse sprinting, sprint speed as a multiple of MoveSpeed,
# and how many seconds of a late dash's way the server makes up for at once.
MOVEMENT_BLOCKERS = ["State.Dead", "State.Stunned"]
SPRINT_BLOCKERS = ["State.Exhausted"]
SPRINT_SPEED_MULTIPLIER = 1.6
MAX_ABILITY_CATCH_UP_TIME = 1.0


def create_character(actions, mapping_context, input_config, ability_set):
    blueprint = load_or_create_blueprint("BP_NetDemoCharacter", ROOT + "/Characters", unreal.NetDemoCharacter)
    defaults = defaults_of(blueprint)

    mesh = defaults.get_editor_property("mesh")
    mesh.set_editor_property("skeletal_mesh_asset", unreal.load_asset(CHARACTER_MESH))
    mesh.set_editor_property("anim_class", unreal.load_asset(CHARACTER_ANIM_BLUEPRINT).generated_class())
    mesh.set_editor_property("relative_location", unreal.Vector(0.0, 0.0, -89.0))
    mesh.set_editor_property("relative_rotation", unreal.Rotator(pitch=0.0, yaw=-90.0, roll=0.0))

    movement = defaults.get_editor_property("character_movement")
    movement.set_editor_property("movement_blocked_tags", tags(MOVEMENT_BLOCKERS))
    movement.set_editor_property("sprint_blocked_tags", tags(SPRINT_BLOCKERS))
    movement.set_editor_property("sprint_speed_multiplier", SPRINT_SPEED_MULTIPLIER)
    movement.set_editor_property("max_ability_catch_up_time", MAX_ABILITY_CATCH_UP_TIME)

    defaults.set_editor_property("input_mapping", mapping_context)
    defaults.set_editor_property("move_action", actions["IA_Move"])
    defaults.set_editor_property("look_action", actions["IA_Look"])
    defaults.set_editor_property("jump_action", actions["IA_Jump"])
    defaults.set_editor_property("ability_input_config", input_config)
    defaults.set_editor_property("ability_set", ability_set)

    finish_blueprint(blueprint)
    return blueprint.generated_class()


def create_hud():
    actions = {name: create_input_action(name, unreal.InputActionValueType.BOOLEAN) for name, _, _ in FILMING_KEYS}
    mapping_context = create_mapping_context("IMC_Filming", actions, [(name, key_name, []) for name, key_name, _ in FILMING_KEYS])

    blueprint = load_or_create_blueprint("BP_NetDemoHUD", GAME_FOLDER, unreal.NetDemoHUD)
    controls = defaults_of(blueprint).get_editor_property("filming_controls")
    controls.set_editor_property("input_mapping", mapping_context)
    for action_name, _, property_name in FILMING_KEYS:
        controls.set_editor_property(property_name, actions[action_name])
    finish_blueprint(blueprint)
    return blueprint.generated_class()


def create_game_mode(character_class, hud_class):
    blueprint = load_or_create_blueprint("BP_NetDemoGameMode", GAME_FOLDER, unreal.GameModeBase)
    defaults = defaults_of(blueprint)
    defaults.set_editor_property("default_pawn_class", character_class)
    defaults.set_editor_property("hud_class", hud_class)
    finish_blueprint(blueprint)
    return blueprint.generated_class()


# ----------------------------------------------------------------------------------------------------------------------
# Map: a flat arena with a few blocks, built from engine shapes only
# ----------------------------------------------------------------------------------------------------------------------

MAP_PATH = ROOT + "/Maps/L_NetDemo"
CUBE = "/Engine/BasicShapes/Cube"
FLOOR_MATERIAL = "/Engine/EngineMaterials/WorldGridMaterial"
PLAYER_START_COUNT = 8
PLAYER_START_RADIUS = 500.0

# (location, scale) of 100 cm cubes
BLOCKS = [
    ((1200.0, 0.0, 100.0), (2.0, 6.0, 2.0)),
    ((-1200.0, 0.0, 100.0), (2.0, 6.0, 2.0)),
    ((0.0, 1400.0, 50.0), (8.0, 2.0, 1.0)),
    ((0.0, -1400.0, 150.0), (3.0, 3.0, 3.0)),
]


def create_map():
    level_editor = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)

    written_assets.add(MAP_PATH)
    if assets.does_asset_exist(MAP_PATH):
        level_editor.load_level(MAP_PATH)
        for actor in actors.get_all_level_actors():
            if not isinstance(actor, (unreal.WorldSettings, unreal.Brush)):
                actors.destroy_actor(actor)
    elif not level_editor.new_level(MAP_PATH):
        raise RuntimeError("Could not create the map %s" % MAP_PATH)

    def spawn(actor_class, location, pitch=0.0, yaw=0.0, label=None):
        actor = actors.spawn_actor_from_class(actor_class, unreal.Vector(*location), unreal.Rotator(pitch=pitch, yaw=yaw, roll=0.0))
        if label:
            actor.set_actor_label(label)
        return actor

    def spawn_cube(location, scale, label, material=None):
        actor = spawn(unreal.StaticMeshActor, location, label=label)
        component = actor.static_mesh_component
        component.set_static_mesh(unreal.load_asset(CUBE))
        if material:
            component.set_material(0, unreal.load_asset(material))
        actor.set_actor_scale3d(unreal.Vector(*scale))
        return actor

    spawn_cube((0.0, 0.0, -50.0), (80.0, 80.0, 1.0), "Floor", FLOOR_MATERIAL)
    for index, (location, scale) in enumerate(BLOCKS):
        spawn_cube(location, scale, "Block_%d" % index)

    # Starts stand on a circle and face its centre, so freshly joined players see each other.
    for index in range(PLAYER_START_COUNT):
        angle = 2.0 * math.pi * index / PLAYER_START_COUNT
        location = (PLAYER_START_RADIUS * math.cos(angle), PLAYER_START_RADIUS * math.sin(angle), 100.0)
        yaw = math.degrees(angle) + 180.0
        spawn(unreal.PlayerStart, location, yaw=yaw, label="PlayerStart_%d" % index)

    sun = spawn(unreal.DirectionalLight, (0.0, 0.0, 1000.0), pitch=-50.0, yaw=35.0, label="Sun")
    sun.light_component.set_mobility(unreal.ComponentMobility.MOVABLE)
    sun.light_component.set_editor_property("atmosphere_sun_light", True)

    sky_light = spawn(unreal.SkyLight, (0.0, 0.0, 1000.0), label="SkyLight")
    sky_light.light_component.set_mobility(unreal.ComponentMobility.MOVABLE)
    sky_light.light_component.set_editor_property("real_time_capture", True)

    spawn(unreal.SkyAtmosphere, (0.0, 0.0, 0.0), label="SkyAtmosphere")
    spawn(unreal.ExponentialHeightFog, (0.0, 0.0, 0.0), label="Fog")

    level_editor.save_current_level()
    log("map: %s" % MAP_PATH)


# ----------------------------------------------------------------------------------------------------------------------

def report_leftovers():
    """Names the assets an earlier version of the tables created and this one no longer does."""
    for object_path in assets.list_assets(ROOT, recursive=True, include_folder=False):
        if object_path.split(".")[0] not in written_assets:
            unreal.log_warning("NetDemoAssets: not in the tables any more, delete it in the editor: " + object_path)


def main():
    actions, mapping_context, input_config = create_input()
    effect_classes = create_effects()
    ability_classes = create_abilities(effect_classes, create_montages())
    ability_set = create_ability_set(ability_classes, effect_classes)
    character_class = create_character(actions, mapping_context, input_config, ability_set)
    create_game_mode(character_class, create_hud())
    create_map()
    report_leftovers()
    log("done")


main()
