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
