#include "mq/Plugin.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>
#include <unordered_set>
#include <cstdlib>
#include <windows.h>

PreSetup("MQ2Pets");
PLUGIN_VERSION(1.1);

namespace
{
	constexpr float PetSearchRadius = 150.0f;

	struct PetRecord
	{
		uint32_t id = 0;
		std::string name;
		std::string spawnClass;
		std::string casterClass;
		int level = 0;
		int pctHP = 0;
		int pctMana = 0;
		float distance = 0.0f;
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
		uint32_t masterId = 0;
	};

	char s_tloString[MAX_STRING] = {};

	std::vector<PetRecord> s_pets;
	std::unordered_map<uint32_t, PetRecord> s_petHistory;
	std::unordered_map<std::string, std::string> s_savedClasses;
	std::string s_loadedCharacter;
	uint64_t s_lastRefresh = 0;
	float s_radius = PetSearchRadius;
	uint64_t s_refreshMs = 250;

	uint64_t NowMs()
	{
		return static_cast<uint64_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now().time_since_epoch()).count());
	}

	// Evaluate MacroQuest data expressions as strings.
	std::string EvalString(const std::string& expression)
	{
		char buffer[MAX_STRING] = {};
		const std::string macro = "${" + expression + "}";
		strncpy_s(buffer, macro.c_str(), _TRUNCATE);
		ParseMacroData(buffer, sizeof(buffer));
		if (!strcmp(buffer, "NULL") || !strcmp(buffer, macro.c_str()))
			return {};
		return buffer;
	}

	int EvalInt(const std::string& expression, int fallback = 0)
	{
		try { return std::stoi(EvalString(expression)); }
		catch (...) { return fallback; }
	}

	float EvalFloat(const std::string& expression, float fallback = 0.0f)
	{
		try { return std::stof(EvalString(expression)); }
		catch (...) { return fallback; }
	}

	void LoadSettings()
	{
		s_radius = static_cast<float>(GetPrivateProfileIntA(
			"Settings", "SearchRadius", 150, INIFileName));
		s_refreshMs = static_cast<uint64_t>(GetPrivateProfileIntA(
			"Settings", "RefreshIntervalMs", 250, INIFileName));
		if (s_radius < 1) s_radius = 150;
		if (s_refreshMs < 50) s_refreshMs = 50;
	}

	// The INI section is the current character's name, and each key is a pet CleanName.
	std::string CurrentCharacter()
	{
		return EvalString("Me.CleanName");
	}

	void LoadPetAssignments()
	{
		const std::string character = CurrentCharacter();
		if (character.empty())
		{
			WriteChatf("[MQ2Pets] Cannot load assignments: no character in game.");
			return;
		}

		s_loadedCharacter = character;
		s_savedClasses.clear();

		std::vector<char> section(65536, '\0');
		const DWORD bytes = GetPrivateProfileSectionA(character.c_str(), section.data(),
			static_cast<DWORD>(section.size()), INIFileName);
		if (bytes >= section.size() - 2)
			WriteChatf("[MQ2Pets] Warning: character INI section was truncated.");

		for (const char* entry = section.data(); *entry; entry += std::strlen(entry) + 1)
		{
			const char* equals = std::strchr(entry, '=');
			if (!equals || equals == entry) continue;
			s_savedClasses[std::string(entry, equals)] = equals + 1;
		}

		// Replace active assignments, including clearing entries absent from the INI.
		for (auto& pet : s_pets)
		{
			auto it = s_savedClasses.find(pet.name);
			pet.casterClass = it == s_savedClasses.end() ? "" : it->second;
			s_petHistory[pet.id] = pet;
		}
		WriteChatf("[MQ2Pets] Loaded %d assignments for %s.",
			static_cast<int>(s_savedClasses.size()), character.c_str());
	}

	void RefreshPets(bool force = false)
	{
		const uint64_t now = NowMs();
		if (!force && now - s_lastRefresh < s_refreshMs) return;
		s_lastRefresh = now;

		if (GetGameState() != GAMESTATE_INGAME || !pLocalPlayer)
		{
			s_pets.clear(); s_petHistory.clear();
			s_savedClasses.clear(); s_loadedCharacter.clear();
			return;
		}

		const std::string character = CurrentCharacter();
		if (!character.empty() && character != s_loadedCharacter)
		{
			s_petHistory.clear();
			LoadPetAssignments();
		}

		const uint32_t myId = static_cast<uint32_t>(EvalInt("Me.ID"));
		const uint32_t primaryId = static_cast<uint32_t>(EvalInt("Me.Pet.ID"));
		std::vector<PetRecord> refreshed;
		std::unordered_set<uint32_t> seen;

		auto addPet = [&](const std::string& base)
			{
				PetRecord pet;
				pet.id = static_cast<uint32_t>(EvalInt(base + ".ID"));
				if (!pet.id || seen.count(pet.id)) return;
				pet.masterId = static_cast<uint32_t>(EvalInt(base + ".Master.ID"));
				// Primary pet may not be found by radius; ownership is still verified.
				if (pet.masterId != myId || !myId) return;
				const int hp = EvalInt(base + ".PctHPs", -1);
				if (hp <= 0) return;
				pet.name = EvalString(base + ".CleanName");
				pet.spawnClass = EvalString(base + ".Class");
				pet.level = EvalInt(base + ".Level");
				pet.pctHP = hp;
				pet.pctMana = EvalInt(base + ".PctMana");
				pet.distance = EvalFloat(base + ".Distance");
				pet.x = EvalFloat(base + ".X");
				pet.y = EvalFloat(base + ".Y");
				pet.z = EvalFloat(base + ".Z");
				auto old = s_petHistory.find(pet.id);
				if (old != s_petHistory.end())
					pet.casterClass = old->second.casterClass;
				auto saved = s_savedClasses.find(pet.name);
				if (saved != s_savedClasses.end())
					pet.casterClass = saved->second;
				seen.insert(pet.id);
				refreshed.push_back(std::move(pet));
			};

		// The built-in Pet TLO resolves the primary pet without a radius restriction.
		if (primaryId) addPet("Pet");
		const std::string query = "pet radius " + std::to_string(static_cast<int>(s_radius));
		const int count = (std::min)(EvalInt("SpawnCount[" + query + "]"), 512);
		for (int i = 1; i <= count; ++i)
			addPet("NearestSpawn[" + std::to_string(i) + ", " + query + "]");

		s_pets.swap(refreshed);
		s_petHistory.clear();
		for (const auto& pet : s_pets) s_petHistory[pet.id] = pet;
	}


	// Read-only observations. A cached absence is never proof that a pet is
	// unbuffed. Known positive timers survive untargeting.
	constexpr uint64_t UnknownHoldMs = 60000;
	struct BuffObservation { uint64_t seen = 0, expires = 0, timerExpires = 0; bool timed = false; };
	struct PetBuffRecord
	{
		int owner = 0;
		std::string name;
		uint64_t sampled = 0, completeAt = 0;
		bool sampledTargeted = false;
		std::unordered_map<int, BuffObservation> buffs;
	};
	std::unordered_map<int, PetBuffRecord> s_buffRecords;
	struct BuffKey { int pet, spell; };
	std::vector<BuffKey> s_buffKeys;
	MQ2Type* s_buffType = nullptr;
	MQ2Type* s_petBuffType = nullptr;

	bool TrueValue(const std::string& s) { return !_stricmp(s.c_str(), "TRUE") || s == "1"; }
	std::string SpawnExpr(int id) { return "Spawn[id " + std::to_string(id) + "]"; }
	int ExactId(const char* index)
	{
		if (!index || !*index) return 0;
		for (const char* p = index; *p; ++p) if (*p < '0' || *p > '9') return 0;
		try { return std::stoi(index); } catch (...) { return 0; }
	}
	int SpellId(const char* index)
	{
		int id = ExactId(index);
		if (id > 0) return id;
		return index && *index ? EvalInt("Spell[" + std::string(index) + "].ID") : 0;
	}
	PetBuffRecord* ReadPetBuffs(int id)
	{
		if (id <= 0 || GetGameState() != GAMESTATE_INGAME || !pLocalPlayer) return nullptr;
		const auto base = SpawnExpr(id);
		const int owner = EvalInt(base + ".Master.ID");
		const auto name = EvalString(base + ".CleanName");
		if (owner <= 0 || name.empty() || EvalInt(base + ".ID") != id || EvalInt(base + ".PctHPs") <= 0)
		{
			s_buffRecords.erase(id);
			return nullptr;
		}
		auto& rec = s_buffRecords[id];
		if (rec.owner != owner || rec.name != name) { rec = {}; rec.owner = owner; rec.name = name; }
		const auto now = NowMs();
		const bool targeted = EvalInt("Target.ID") == id && TrueValue(EvalString("Target.BuffsPopulated"));
		if (rec.sampled && now - rec.sampled < 1000 && (!targeted || rec.sampledTargeted)) return &rec;
		rec.sampled = now;
		rec.sampledTargeted = targeted;
		for (auto it = rec.buffs.begin(); it != rec.buffs.end();)
			if (it->second.expires <= now) it = rec.buffs.erase(it); else ++it;
		auto observe = [&](int spell, float seconds, float age)
		{
			if (spell <= 0 || !std::isfinite(age) || age < 0 || age >= 3) return;
			const uint64_t seen = now - static_cast<uint64_t>(age * 1000);
			const bool timed = std::isfinite(seconds) && seconds > 0 && seconds <= 604800;
			const uint64_t expires = seen + UnknownHoldMs;
			const uint64_t timerExpires = timed ? now + static_cast<uint64_t>(seconds * 1000) : 0;
			auto old = rec.buffs.find(spell);
			// An unavailable timer must not replace an unexpired known timer.
			if (!timed && old != rec.buffs.end() && old->second.timed && old->second.expires > now)
			{
				old->second.seen = seen;
				old->second.expires = expires;
				return;
			}
			rec.buffs[spell] = { seen, expires, timerExpires, timed };
		};
		std::unordered_set<int> found;
		if (EvalInt("Me.Pet.ID") == id)
		{
			for (int slot = 1; slot <= 60; ++slot)
			{
				auto n = EvalString("Pet.Buff[" + std::to_string(slot) + "]");
				if (n.empty() || n == "NONE") continue;
				int spell = EvalInt("Spell[" + n + "].ID");
				float seconds = EvalFloat("Pet.BuffDuration[" + std::to_string(slot) + "]", -1) / 1000.0f;
				observe(spell, seconds, 0);
				if (spell > 0) found.insert(spell);
			}
		}
		const int count = EvalInt(base + ".CachedBuffCount", -1);
		bool complete = targeted && count >= 0 && count <= 120;
		for (int i = 1; i <= count && i <= 120; ++i)
		{
			const auto buff = base + ".CachedBuff[*" + std::to_string(i) + "]";
			const int spell = EvalInt(buff + ".SpellID");
			auto n = EvalString(buff + ".Name");
			if (spell <= 0 || n.empty()) { complete = false; continue; }
			const float age = targeted ? 0 : EvalFloat(buff + ".Staleness.TotalSeconds", -1);
			float seconds = EvalFloat(base + ".BuffDuration[" + n + "].TotalSeconds", -1);
			if (seconds <= 0) seconds = EvalFloat(buff + ".Duration.TotalSeconds", -1);
			observe(spell, seconds, age);
			found.insert(spell);
		}
		if (targeted && !complete) rec.completeAt = 0;
		if (complete)
		{
			rec.completeAt = now;
			for (auto it = rec.buffs.begin(); it != rec.buffs.end();)
				if (!found.count(it->first)) it = rec.buffs.erase(it); else ++it;
		}
		return &rec;
	}
	bool IsComplete(const PetBuffRecord& rec, uint64_t now)
	{ return rec.completeAt && now - rec.completeAt < 3000; }
	int SecondsLeft(const BuffObservation& b, uint64_t now)
	{ return b.timerExpires > now ? static_cast<int>((b.timerExpires - now + 999) / 1000) : 0; }
	bool IntResult(MQTypeVar& dest, int value)
	{ dest.Set(value); dest.Type = mq::datatypes::pIntType; return true; }
	bool StringResult(MQTypeVar& dest, const std::string& value)
	{
		if (value.size() >= sizeof(s_tloString)) return false;
		strcpy_s(s_tloString, value.c_str()); dest.Ptr = s_tloString;
		dest.Type = mq::datatypes::pStringType; return true;
	}
	bool BuffResult(int pet, const char* index, MQTypeVar& dest)
	{
		const int spell = SpellId(index);
		if (spell <= 0 || !ReadPetBuffs(pet)) return false;
		auto it = std::find_if(s_buffKeys.begin(), s_buffKeys.end(),
			[&](const BuffKey& k) { return k.pet == pet && k.spell == spell; });
		int key = static_cast<int>(it - s_buffKeys.begin());
		if (it == s_buffKeys.end()) s_buffKeys.push_back({pet, spell});
		dest.Set(key + 1); dest.Type = s_buffType; return true;
	}
	class BuffType : public MQ2Type
	{
	public:
		enum Members { Known, Active, Duration, Staleness, SpellID };
		BuffType() : MQ2Type("MQ2PetsBuff")
		{ TypeMember(Known); TypeMember(Active); TypeMember(Duration); TypeMember(Staleness); TypeMember(SpellID); }
		bool GetMember(MQVarPtr var, const char* member, char*, MQTypeVar& dest) override
		{
			int key = var.Int - 1;
			if (key < 0 || static_cast<size_t>(key) >= s_buffKeys.size()) return false;
			auto k = s_buffKeys[key];
			auto rec = ReadPetBuffs(k.pet);
			auto m = FindMember(member);
			if (!m || !rec) return false;
			auto now = NowMs();
			auto it = rec->buffs.find(k.spell);
			const bool active = it != rec->buffs.end() && it->second.expires > now;
			const bool known = active || IsComplete(*rec, now);
			switch (m->ID)
			{
			case Known: return IntResult(dest, known ? 1 : 0);
			case Active: return known && IntResult(dest, active ? 1 : 0);
			case Duration: return known && IntResult(dest, active ? (it->second.timed ? SecondsLeft(it->second, now) : -1) : 0);
			case Staleness: return known && IntResult(dest, static_cast<int>((now - (active ? it->second.seen : rec->completeAt)) / 1000));
			case SpellID: return IntResult(dest, k.spell);
			default: return false;
			}
		}
	};
	class PetBuffType : public MQ2Type
	{
	public:
		enum Members { ID, Owner, Buff, BuffCount, Complete, Snapshot };
		PetBuffType() : MQ2Type("MQ2PetsBuffs")
		{ TypeMember(ID); TypeMember(Owner); TypeMember(Buff); TypeMember(BuffCount); TypeMember(Complete); TypeMember(Snapshot); }
		bool GetMember(MQVarPtr var, const char* member, char* index, MQTypeVar& dest) override
		{
			int id = var.Int;
			auto rec = ReadPetBuffs(id);
			auto m = FindMember(member);
			if (!rec || !m) return false;
			auto now = NowMs();
			switch (m->ID)
			{
			case ID: return IntResult(dest, id);
			case Owner: return StringResult(dest, EvalString(SpawnExpr(id) + ".Master.CleanName"));
			case Buff: return BuffResult(id, index, dest);
			case Complete: return IntResult(dest, IsComplete(*rec, now) ? 1 : 0);
			case BuffCount:
			{
				int count = 0;
				for (const auto& v : rec->buffs) if (v.second.expires > now) ++count;
				return IntResult(dest, count);
			}
			case Snapshot:
			{
				// id:duration:age; duration=-1 means positive presence only.
				std::string snapshot;
				for (const auto& v : rec->buffs)
				{
					if (v.second.expires <= now) continue;
					if (!snapshot.empty()) snapshot += ",";
					snapshot += std::to_string(v.first) + ":" +
						std::to_string(v.second.timed ? SecondsLeft(v.second, now) : -1) + ":" +
						std::to_string((now - v.second.seen) / 1000);
				}
				return StringResult(dest, snapshot.empty() ? "-" : snapshot);
			}
			default: return false;
			}
		}
	};
	bool PetBuffsData(const char* index, MQTypeVar& dest)
	{
		const int id = ExactId(index);
		if (!ReadPetBuffs(id)) return false;
		dest.Set(id); dest.Type = s_petBuffType; return true;
	}
	void ClearBuffs() { s_buffRecords.clear(); s_buffKeys.clear(); }

	class PetType : public MQ2Type
	{
	public:
		enum Members
		{
			ID, Name, Class, CasterClass, Level, PctHP, PctMana, MasterID,
			Distance, X, Y, Z, Master, Buff, BuffCount, Owner
		};

		PetType() : MQ2Type("MQ2PetsPet")
		{
			TypeMember(ID); TypeMember(Name); TypeMember(Class);
			TypeMember(CasterClass);
			TypeMember(Level); TypeMember(PctHP); TypeMember(PctMana);
			TypeMember(Distance); TypeMember(X); TypeMember(Y); TypeMember(Z);
			TypeMember(MasterID);
			TypeMember(Master); TypeMember(Buff); TypeMember(BuffCount); TypeMember(Owner);
		}

		bool GetMember(MQVarPtr var, const char* member, char* index, MQTypeVar& dest) override
		{
			// The TLO carries a spawn ID, not a pointer into s_pets.
			const uint32_t petId = static_cast<uint32_t>(var.Int);
			auto it = std::find_if(s_pets.begin(), s_pets.end(),
				[petId](const PetRecord& record) { return record.id == petId; });
			if (it == s_pets.end())
				return false;
			const PetRecord* pet = &*it;

			MQTypeMember* found = FindMember(member);
			if (!found)
				return false;

			switch (static_cast<Members>(found->ID))
			{
			case ID: dest.Set(pet->id); dest.Type = mq::datatypes::pIntType; return true;
			case Name:
			case Class:
			case CasterClass:
			{
				const std::string* value = nullptr;
				switch (static_cast<Members>(found->ID))
				{
				case Name: value = &pet->name; break;
				case Class: value = &pet->spawnClass; break;
				case CasterClass: value = &pet->casterClass; break;
				default: return false;
				}

				strcpy_s(s_tloString, value->c_str());
				dest.Ptr = s_tloString;
				dest.Type = mq::datatypes::pStringType;
				return true;
			}
			case Level: dest.Set(pet->level); dest.Type = mq::datatypes::pIntType; return true;
			case PctHP: dest.Set(pet->pctHP); dest.Type = mq::datatypes::pIntType; return true;
			case PctMana: dest.Set(pet->pctMana); dest.Type = mq::datatypes::pIntType; return true;
			case Distance: dest.Set(pet->distance); dest.Type = mq::datatypes::pFloatType; return true;
			case X: dest.Set(pet->x); dest.Type = mq::datatypes::pFloatType; return true;
			case Y: dest.Set(pet->y); dest.Type = mq::datatypes::pFloatType; return true;
			case Z: dest.Set(pet->z); dest.Type = mq::datatypes::pFloatType; return true;
			case MasterID: dest.Set(pet->masterId); dest.Type = mq::datatypes::pIntType; return true;
			case Buff: return BuffResult(static_cast<int>(petId), index, dest);
			case BuffCount:
			{
				auto rec = ReadPetBuffs(static_cast<int>(petId));
				if (!rec) return false;
				int count = 0;
				for (const auto& v : rec->buffs) if (v.second.expires > NowMs()) ++count;
				return IntResult(dest, count);
			}
			case Owner: return StringResult(dest, EvalString(SpawnExpr(static_cast<int>(petId)) + ".Master.CleanName"));
			case Master:
			{
				auto* master = GetSpawnByID(pet->masterId);
				if (!master) return false;
				dest.Set(master);
				dest.Type = mq::datatypes::pSpawnType;
				return true;
			}
			default: return false;
			}
		}
	};

	class PetsType : public MQ2Type
	{
	public:
		enum Members { Count };
		PetsType() : MQ2Type("MQ2Pets")
		{
			TypeMember(Count);
		}

		bool GetMember(MQVarPtr, const char* member, char* index, MQTypeVar& dest) override
		{
			MQTypeMember* found = FindMember(member);
			if (!found)
				return false;

			if (static_cast<Members>(found->ID) == Count)
			{
				dest.Set(static_cast<int>(s_pets.size()));
				dest.Type = mq::datatypes::pIntType;
				return true;
			}

			return false;
		}



	};

	PetType* s_petType = nullptr;
	PetsType* s_petsType = nullptr;

	bool PetsData(const char* index, MQTypeVar& dest)
	{
		RefreshPets();

		if (index && *index)
		{
			const PetRecord* match = nullptr;
			char* end = nullptr;
			const unsigned long parsed = std::strtoul(index, &end, 10);
			const bool numeric = (end != index && *end == '\0');

			// Prefer an exact spawn ID over positional indexing.
			if (numeric && parsed > 0 && parsed <= UINT32_MAX)
			{
				const auto it = std::find_if(s_pets.begin(), s_pets.end(),
					[parsed](const PetRecord& pet) { return pet.id == parsed; });
				if (it != s_pets.end())
					match = &*it;
			}

			// Names use the same case-insensitive CleanName matching as /pets assign.
			if (!match && !numeric)
			{
				for (const auto& pet : s_pets)
				{
					if (_stricmp(pet.name.c_str(), index) == 0)
					{
						if (match) return false; // Duplicate names are ambiguous.
						match = &pet;
					}
				}
			}

			// If no pet name matched, look up the assigned caster class.
			// A class shared by multiple pets is ambiguous, so return NULL.
			if (!match && !numeric)
			{
				for (const auto& pet : s_pets)
				{
					if (!pet.casterClass.empty() &&
						_stricmp(pet.casterClass.c_str(), index) == 0)
					{
						if (match) return false;
						match = &pet;
					}
				}
			}

			// Preserve existing 1-based positional indexing.
			if (!match && numeric && parsed >= 1 && parsed <= s_pets.size())
				match = &s_pets[parsed - 1];

			if (!match)
				return false;

			dest.Set(static_cast<int>(match->id));
			dest.Type = s_petType;
			return true;
		}

		dest.Type = s_petsType;
		return true;
	}

	void CommandPets(PSPAWNINFO, PCHAR line)
	{
		char command[MAX_STRING] = {};
		GetArg(command, line, 1);
		if (!_stricmp(command, "list"))
		{
			RefreshPets(true);
			WriteChatf("[MQ2Pets] %d owned pets:", static_cast<int>(s_pets.size()));
			for (const auto& pet : s_pets)
				WriteChatf("  %u  %s  class=%s  caster=%s",
					pet.id, pet.name.c_str(), pet.spawnClass.c_str(),
					pet.casterClass.c_str());
		}
		else if (!_stricmp(command, "reload"))
		{
			LoadSettings();
			LoadPetAssignments();
			WriteChatf("[MQ2Pets] Settings reloaded.");
		}
		else if (!_stricmp(command, "load"))
		{
			RefreshPets(true);
			LoadPetAssignments();
		}
		else if (!_stricmp(command, "clear"))
		{
			s_petHistory.clear();
			for (auto& pet : s_pets) { pet.casterClass.clear(); }
			// Clear only active metadata. /pets load restores saved assignments.
			WriteChatf("[MQ2Pets] Pet metadata cleared.");
		}
		else if (!_stricmp(command, "assign"))
		{
			char petName[MAX_STRING] = {}, casterClass[MAX_STRING] = {};
			GetArg(petName, line, 2);
			GetArg(casterClass, line, 3);
			if (!petName[0] || !casterClass[0])
			{
				WriteChatf("[MQ2Pets] Usage: /pets assign \"pet name\" \"caster class\"");
				return;
			}

			RefreshPets(true);
			PetRecord* match = nullptr;
			int matches = 0;
			for (auto& pet : s_pets)
			{
				if (_stricmp(pet.name.c_str(), petName) == 0)
				{
					match = &pet;
					++matches;
				}
			}
			if (matches == 0)
			{
				WriteChatf("[MQ2Pets] No tracked pet named '%s'.", petName);
				return;
			}
			if (matches > 1)
			{
				WriteChatf("[MQ2Pets] %d pets named '%s'. Assignment is ambiguous.", matches, petName);
				return;
			}

			match->casterClass = casterClass;
			s_petHistory[match->id] = *match;
			const std::string character = CurrentCharacter();
			if (character.empty() || !WritePrivateProfileStringA(
				character.c_str(), match->name.c_str(), casterClass, INIFileName))
			{
				WriteChatf("[MQ2Pets] Assignment active, but failed to save to %s (Windows error %lu).", INIFileName, GetLastError());
			}
			else
			{
				s_loadedCharacter = character;
				s_savedClasses[match->name] = casterClass;
			}
			WriteChatf("[MQ2Pets] Assigned %s (ID %u) to %s.",
				match->name.c_str(), match->id, casterClass);
		}
		else
		{
			WriteChatf("[MQ2Pets] /pets list | load | reload | clear");
			WriteChatf("[MQ2Pets] /pets assign \"pet name\" \"caster class\"");
		}
	}

}

PLUGIN_API void InitializePlugin()
{
	LoadSettings();
	s_buffType = new BuffType();
	s_petBuffType = new PetBuffType();
	AddTopLevelObject("PetBuffs", PetBuffsData);
	s_petType = new PetType();
	s_petsType = new PetsType();
	AddTopLevelObject("Pets", PetsData);
	AddCommand("/pets", CommandPets);
	WriteChatf("[MQ2Pets] Loaded. Use /pets list or /pets assign.");
}

PLUGIN_API void ShutdownPlugin()
{
	RemoveCommand("/pets");
	RemoveTopLevelObject("Pets");
	RemoveTopLevelObject("PetBuffs");
	delete s_petBuffType; s_petBuffType = nullptr;
	delete s_buffType; s_buffType = nullptr;
	ClearBuffs();
	delete s_petsType;
	delete s_petType;
	s_petsType = nullptr;
	s_petType = nullptr;
	s_pets.clear();
	s_petHistory.clear();
	s_savedClasses.clear();
	s_loadedCharacter.clear();
}

PLUGIN_API void OnPulse()
{
	if (GetGameState() == GAMESTATE_INGAME)
		RefreshPets();
}


PLUGIN_API void OnZoned() { ClearBuffs(); }
PLUGIN_API void SetGameState(DWORD state) { if (state != GAMESTATE_INGAME) ClearBuffs(); }
