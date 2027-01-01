# MQ2Pets

MQ2Pets is a MacroQuest plugin for EverQuest that tracks multiple pets owned by the current character. It exposes pet stats, position, and manually assigned caster classes to macros and Lua through the `Pets` top-level object (TLO).

## Quick start

Build the plugin against the MacroQuest checkout that matches your client build, or use a compatible `MQ2Pets.dll`. Place the DLL in your MacroQuest plugins directory, then run these commands in game:

```text
/plugin MQ2Pets
/pets list
/echo Tracked pets: ${Pets.Count}
```

The plugin tracks living pets owned by your character. It checks the primary pet regardless of distance and scans for additional pets within the configured search radius.

## Commands

| Command | Action |
| --- | --- |
| `/pets list` | Refresh and list tracked pets with their spawn IDs, clean names, spawn classes, and assigned caster classes. |
| `/pets assign "pet name" "caster class"` | Assign a class label to a uniquely named tracked pet and save it for the current character. Use the name shown by `/pets list`. |
| `/pets load` | Reload the current character's saved assignments. |
| `/pets reload` | Reload settings and the current character's saved assignments. |
| `/pets clear` | Clear active caster class metadata. Saved assignments remain in the INI and can reappear on the next refresh. |

## Pets TLO

| Expression | Result |
| --- | --- |
| `${Pets.Count}` | Number of currently tracked pets. |
| `${Pets[1].Name}` | Clean name at position 1, unless a tracked pet's spawn ID is 1. |
| `${Pets[12345].PctHP}` | Health percentage for tracked spawn ID 12345. |
| `${Pets[Fluffy].ID}` | Spawn ID of the pet with the clean name Fluffy. |
| `${Pets[Necromancer].Name}` | Clean name of the pet assigned to Necromancer, if no tracked pet has that clean name. |

Numeric lookups prefer a matching spawn ID, then fall back to a 1-based list position. Positions can change as pets appear or disappear. Text lookups are case-insensitive and try the pet's clean name before its assigned caster class. Missing or ambiguous matches return `NULL` in macros.

| Member | Value |
| --- | --- |
| `ID` | Pet spawn ID. |
| `Name` | Pet clean name. |
| `Class` | Class reported by the pet spawn. |
| `CasterClass` | Manually assigned class label. |
| `Level` | Pet level. |
| `PctHP`, `PctMana` | Health and mana percentages. |
| `Distance` | Distance from the current character. |
| `X`, `Y`, `Z` | Pet coordinates. |
| `MasterID` | Owner spawn ID. |
| `Master` | Owner spawn object. |

### Lua example

```lua
local mq = require('mq')

print('Tracked pets: ' .. mq.TLO.Pets.Count())

local pet = mq.TLO.Pets('Necromancer')
local name = pet.Name()
if name then
    print(string.format('%s has %d%% HP', name, pet.PctHP()))
end
```

## Configuration

Edit `MQ2Pets.ini` and run `/pets reload` to apply changes.

```ini
[Settings]
SearchRadius=150
RefreshIntervalMs=250

[YourCharacterName]
Fluffy=Necromancer
```

`SearchRadius` controls the scan for additional pets and defaults to 150 game units. `RefreshIntervalMs` defaults to 250 ms and has a minimum of 50 ms. Assignments are saved by character name and pet clean name. Use `/pets assign` to save an assignment from in game.

## Pet buff TLO (v1.1 development)

`Pets[selector].Buff[spell ID or exact name]` works for owned pets.
`PetBuffs[spawn ID]` also accepts other group members' living pets by exact spawn ID, without changing targets.

| Expression | Result |
| --- | --- |
| `${PetBuffs[12345].Owner}` | Pet owner's clean name. |
| `${PetBuffs[12345].Buff[6735].Known}` | 1 for observed presence or recently verified absence, otherwise 0. |
| `${PetBuffs[12345].Buff[6735].Active}` | 1 for observed present, 0 for verified missing, NULL for unknown. |
| `${PetBuffs[12345].Buff[6735].Duration}` | Reported remaining seconds, -1 if the timer is unknown; not authoritative on custom servers. |
| `${PetBuffs[12345].Buff[6735].Staleness}` | Seconds since observation, not since cast. |
| `${PetBuffs[12345].BuffCount}` | Number of currently retained positive observations (not necessarily a complete buff list). |
| `${PetBuffs[12345].Complete}` | 1 for a recently populated full target snapshot, otherwise 0. |
| `${PetBuffs[12345].Snapshot}` | Positive entries as comma-separated spellID:duration:age, or "-" for no observations. |

Positive presence is retained for up to 60 seconds after observation regardless of the custom server's reported duration, or until a verified complete target snapshot contradicts it. The primary pet is read directly; secondary/remote pets depend on whatever buff information the client has received. No TLO changes targets. Triune 3.5-dev.94 can share locally owned pet observations via BoxNet. Build this source against the matching MacroQuest SDK before use; the pre-existing DLL is not updated by this source change.
