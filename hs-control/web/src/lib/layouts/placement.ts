import type { Field, Layout } from './types';

const select = (label: string, options: Record<string, string>, hint?: string): Field =>
	({ label, hint, widget: { kind: 'select', options } });
const toggle = (label: string, hint?: string): Field => ({ label, hint, widget: { kind: 'toggle' } });
const field = (label: string, hint: string): Field => ({ label, hint });
const flags = 'min_expansion max_expansion content_flags content_flags_disabled';

function layout(groups: Record<string, string>, fields: Record<string, Field> = {}): Layout {
	const sections = Object.entries(groups).map(([title, columns]) => ({ title, columns: columns.split(' ') }));
	for (const section of sections) {
		for (const column of section.columns) {
			fields[column] ??= { label: ({
				pos_x: 'X', pos_y: 'Y', pos_z: 'Z', xpos: 'X', ypos: 'Y', zpos: 'Z',
				min_x: 'Minimum X', max_x: 'Maximum X', min_y: 'Minimum Y', max_y: 'Maximum Y',
				zoneid: 'Zone number', npcID: 'NPC type ID', itemid: 'Item ID', keyitem: 'Key item ID',
				cond_id: 'Condition ID', maxzdiff: 'Maximum Z difference',
			} as Record<string, string>)[column] ?? column.replace(/_/g, ' ').replace(/^./, c => c.toUpperCase()) };
		}
	}
	return { sections, fields };
}

// zone/doors.cpp, zone/zone.cpp, zone/object.cpp: these tables load version -1 as well as the current version.
const allVersions = field('Version', '−1 applies to all versions.');
const keepCoordinate = '999999 keeps the player’s coordinate (zone/zoning.cpp).';

export const placementLayouts: Record<string, Layout> = {
	doors: layout({
		'Door': 'doorid zone version name opentype size incline invert_state doorisopen door_param buffer',
		'Position': 'pos_x pos_y pos_z heading',
		'Access': 'guild lockpick keyitem nokeyring is_ldon_door dz_switch_id',
		'Trigger and timer': 'triggerdoor triggertype disable_timer close_timer_ms',
		'Destination': 'dest_zone dest_instance dest_x dest_y dest_z dest_heading',
		'Availability': 'client_version_mask ' + flags,
	}, {
		version: allVersions,
		doorid: field('Door number', '0–255, unique within the zone version, including shared doors (zone/doors.h).'),
		triggerdoor: field('Triggered door number', 'Refers to doorid, not the database ID. 0 means none.'),
		// zone/doors.cpp: server-handled open types; other client animation types retain their stored values.
		opentype: select('Open type', {
			// zone/doors.h stores an unsigned byte; zone/doors.cpp handles these types specially.
			...Object.fromEntries(Array.from({ length: 256 }, (_, i) => [i, 'Client open type ' + i])),
			40: 'Corathus evolve XP transfer', 57: 'Zone teleport', 58: 'Repeatable zone teleport',
			59: 'NPCs cannot open', 159: 'Housing neighborhood window', 160: 'Housing plot purchase',
		}),
		triggertype: select('Trigger type', { 0: 'Normal', 1: 'Trigger linked door', 255: 'Only triggered by another object' }),
		disable_timer: toggle('Disable close timer'), nokeyring: toggle('Do not add key to keyring'),
		invert_state: toggle('Invert open state'), is_ldon_door: toggle('LDoN door'),
		close_timer_ms: field('Close timer', 'Milliseconds before an opened door closes.'),
	}),
	traps: layout({
		'Trap': 'zone version x y z radius maxzdiff chance skill level',
		'Effect': 'effect effectvalue effectvalue2 message',
		'Respawn': 'respawn_time respawn_var triggered_number group despawn_when_triggered undetectable',
		'Availability': flags,
	}, {
		// zone/trap.h and zone/trap.cpp
		effect: select('Effect', { 0: 'Debuff', 1: 'Alarm', 2: 'Mystic spawn', 3: 'Bandit spawn', 4: 'Damage' }),
		effectvalue: field('Effect value', 'Spell ID, alarm message radius, NPC type ID or minimum damage, depending on effect.'),
		effectvalue2: field('Second effect value', 'Alarm radius, number of NPCs or maximum damage, depending on effect.'),
		version: field('Version', 'Traps require an exact version match.'),
		despawn_when_triggered: toggle('Despawn when triggered'), undetectable: toggle('Undetectable'),
		respawn_time: field('Respawn time', 'Seconds before the trap respawns.'), respawn_var: field('Respawn variance', 'Random extra seconds before respawn (zone/trap.cpp).'),
	}),
	zone_points: layout({
		'Source': 'zone version number x y z heading buffer is_virtual height width',
		'Destination': 'target_zone_id target_instance zoneinst target_x target_y target_z target_heading',
		'Availability': 'client_version_mask ' + flags,
	}, {
		version: allVersions, x: field('Source X', '±999999 matches any X (zone/zone.cpp).'), y: field('Source Y', '±999999 matches any Y (zone/zone.cpp).'), is_virtual: toggle('Virtual zone line'),
		target_x: field('Destination X', keepCoordinate), target_y: field('Destination Y', keepCoordinate),
		target_z: field('Destination Z', keepCoordinate), target_heading: field('Destination heading', '999 keeps the player’s heading (zone/zoning.cpp).'), target_zone_id: field('Destination zone', 'Zone number, not the zone row ID.'), target_instance: field('Destination instance', '0 is the base zone (zone/zoning.cpp).'),
	}),
	ground_spawns: layout({
		'Item': 'zoneid version name item comment max_allowed respawn_timer',
		'Area': 'min_x max_x min_y max_y max_z heading fix_z',
		'Availability': flags,
	}, { version: allVersions, fix_z: toggle('Snap to floor'), max_z: field('Z', 'Spawn height before floor correction.'),
		respawn_timer: field('Respawn timer', 'Seconds (zone/object.cpp).') }),
	object: layout({
		'Object': 'zoneid version objectname display_name type itemid charges icon',
		'Position': 'xpos ypos zpos heading size size_percentage solid_type incline tilt_x tilt_y',
		'Availability': flags,
	}, {
		version: allVersions,
		// zone/object.h ObjectTypes; zone/object.cpp uses Temporary for dropped items.
		type: select('Object type', { 0:'Static locked',1:'Temporary',10:'Tool box',11:'Research',12:'Mortar',13:'Self dusting',14:'Baking 1',15:'Baking 2',16:'Tailoring',17:'Forge',18:'Fletching',19:'Brew barrel',20:'Jewelcrafting',21:'Pottery wheel',22:'Pottery kiln',24:'Wizard research',25:'Magician research',26:'Necromancer research',27:'Enchanter research',28:'Invalid 1',29:'Invalid 2',30:'Experimental',31:'High elf forge',32:'Dark elf forge',33:'Ogre forge',34:'Dwarf forge',35:'Gnome forge',36:'Barbarian forge',38:'Iksar forge',39:'Human forge',40:'Human forge 2',41:'Halfling tailoring',42:'Erudite tailoring',43:'Wood elf tailoring',44:'Wood elf fletching',45:'Iksar pottery wheel',47:'Troll forge',48:'Wood elf forge',49:'Halfling forge',50:'Erudite forge',53:'Augmentation pool',255:'Static unlocked' }),
		// zone/zone.cpp maps static object solidity 0 and 1 to door open types 31 and 9.
		solid_type: select('Solidity type', { 0: 'Static door type 31', 1: 'Static door type 9' }, 'Other stored values are used directly as the static door open type.'),
	}),
	pets: layout({ 'Pet definition': 'type petpower npcID temp monsterflag', 'Control and naming': 'petcontrol petnaming equipmentset' }, {
		// zone/pets.cpp and common/emu_constants.h PetType
		petpower: field('Pet power', '−1 uses the current pet focus power.'),
		petcontrol: select('Pet control', { 0:'Familiar',1:'Animation',2:'Normal',3:'Charmed',4:'Follow',5:'Target lock',255:'None' }),
		petnaming: select('Naming', { 0:'Owner’s pet',1:'Owner’s familiar',2:'Owner’s warder',3:'Random pet name',4:'NPC name',5:'Owner’s ward' }),
		temp: toggle('Temporary pet'), monsterflag: toggle('Monster appearance'), equipmentset: field('Equipment set', 'Negative values mean no equipment set.'),
	}),
	pets_equipmentset: layout({ 'Equipment set': 'setname nested_set' }, {
		nested_set: field('Included set', 'Negative means no included set. Up to five sets are loaded, with this set overriding inherited slots (zone/pets.cpp).'),
	}),
	pets_equipmentset_entries: layout({ 'Equipment': 'set_id slot item_id' }, {
		// common/patches/rof2_limits.h InventorySlots, used by zone/pets.cpp GetBasePetItems.
		slot: select('Equipment slot', Object.fromEntries([
			'Charm', 'Ear 1', 'Head', 'Face', 'Ear 2', 'Neck', 'Shoulders', 'Arms', 'Back',
			'Wrist 1', 'Wrist 2', 'Range', 'Hands', 'Primary', 'Secondary', 'Finger 1', 'Finger 2',
			'Chest', 'Legs', 'Feet', 'Waist', 'Power source', 'Ammo',
		].map((name, i) => [i, name]))),
	}),
	spawn_conditions: layout({ 'Condition': 'zone name value onchange' }, {
		// zone/spawn2.h OnChange and zone/spawn2.cpp.
		onchange: select('On change', { 0:'Nothing',1:'Depop',2:'Repop',3:'Repop if ready',...Object.fromEntries(Array.from({ length: 246 }, (_, i) => [i + 10, 'Signal ' + i])) }, 'Values above 10 send signal ID equal to value minus 10.'),
	}),
	spawn_events: layout({ 'Event': 'zone cond_id name enabled action argument strict period', 'Next game time': 'next_year next_month next_day next_hour next_minute' }, {
		// zone/spawn2.h Action and zone/spawn2.cpp.
		action: select('Action', { 0:'Set',1:'Add',2:'Subtract',3:'Multiply',4:'Divide' }),
		enabled: toggle('Enabled'), strict: toggle('Strict timing', 'Skip an event whose scheduled game hour has passed.'), period: field('Period', 'Game minutes between events.'), argument: field('Argument', 'Number used by the action. A divide argument must be nonzero.'),
	}),
	npc_scale_global_base: layout({
		'Target': 'type level zone_id_list instance_version_list',
		'Combat': 'ac hp accuracy avoidance attack slow_mitigation min_dmg max_dmg attack_delay heroic_strikethrough spell_scale heal_scale special_abilities',
		'Attributes': 'strength stamina dexterity agility intelligence wisdom charisma',
		'Resists': 'magic_resist cold_resist fire_resist poison_resist disease_resist corruption_resist physical_resist',
		'Regeneration': 'hp_regen_rate hp_regen_per_second',
	}, {
		// zone/npc_scale_manager.cpp GetNPCScalingType and LoadScalingData
		type: select('NPC type', { 0:'Trash',1:'Named',2:'Raid' }),
		zone_id_list: field('Zone numbers', 'Separate multiple numbers with |.'),
		instance_version_list: field('Instance versions', 'Separate multiple versions with |.'),
	}),
	dynamic_zone_templates: layout({
		'Template': 'name zone_id zone_version min_players max_players duration_seconds dz_switch_id',
		'Compass': 'compass_zone_id compass_x compass_y compass_z',
		'Return': 'return_zone_id return_x return_y return_z return_h',
		'Zone in': 'override_zone_in zone_in_x zone_in_y zone_in_z zone_in_h',
	}, { override_zone_in: toggle('Override zone-in coordinates', 'Use the specified XYZ and heading (common/dynamic_zone_base.cpp).'), duration_seconds: field('Duration', 'Instance duration in seconds (common/dynamic_zone_base.cpp).') }),
};

export const placementPublishNote = 'Publishing reloads doors, zone lines, traps, ground spawns and objects immediately in their own zones. All doors, objects and ground spawns in those zones respawn.';
