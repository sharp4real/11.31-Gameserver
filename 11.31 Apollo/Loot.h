#pragma once
#include <cstdlib>
#include <vector>

#include "Globals.h"
#include "Util.h"

// Chests, ammo boxes and other ABuildingContainer actors all share the same
// server interaction. The game's native search path expects a full server
// session, so we open them ourselves and roll the container's loot table.
namespace Loot
{
	static bool IsAmmoContainer(ABuildingContainer* Container)
	{
		return Container->Class->GetName().find("Ammo") != std::string::npos;
	}

	// The playlist stores its loot tables as soft references. They are usually
	// still unloaded when the first chest is opened, which makes the native
	// picker return nothing. Resolve them before rolling.
	static void EnsurePlaylistLootTables()
	{
		auto GameState = GetGameState();

		if (!GameState || !GameState->CurrentPlaylistInfo.BasePlaylist)
			return;

		auto Playlist = GameState->CurrentPlaylistInfo.BasePlaylist;

		auto LoadTable = [](TSoftObjectPtr<UDataTable>& SoftTable)
		{
			if (SoftTable.Get())
				return;

			auto Path = SoftTable.GetObjectPath().AssetPathName.GetRawString();

			if (!Path.empty())
				StaticLoadObject<UDataTable>(Path);
		};

		LoadTable(Playlist->LootTierData);
		LoadTable(Playlist->LootPackages);
	}

	static FVector RandomLootLocation(FVector Center)
	{
		Center.X += (rand() % 100) - 50;
		Center.Y += (rand() % 100) - 50;
		Center.Z += 40.f;

		return Center;
	}

	// Last resort when the native picker gives us nothing: pick a real item
	// definition that is already loaded. Reading the game's object array is
	// safe even when the loot tables are missing or laid out differently.
	static UFortItemDefinition* PickFallbackItem(bool bAmmoOnly, int32& OutCount)
	{
		static std::vector<UFortWeaponRangedItemDefinition*> WeaponDefs;
		static std::vector<UFortAmmoItemDefinition*> AmmoDefs;
		static bool bScannedObjects = false;

		if (!bScannedObjects)
		{
			bScannedObjects = true;

			if (auto Objects = UObject::GObjects)
			{
				for (int i = 0; i < Objects->Num(); ++i)
				{
					auto Object = Objects->GetByIndex(i);

					if (!Object || Object->IsDefaultObject())
						continue;

					if (Object->IsA(UFortAmmoItemDefinition::StaticClass()))
					{
						AmmoDefs.push_back((UFortAmmoItemDefinition*)Object);
					}
					else if (Object->IsA(UFortWeaponRangedItemDefinition::StaticClass()) && Object->GetName().rfind("WID_", 0) == 0)
					{
						WeaponDefs.push_back((UFortWeaponRangedItemDefinition*)Object);
					}
				}
			}
		}

		if (bAmmoOnly && !AmmoDefs.empty())
		{
			OutCount = 12;

			return AmmoDefs[rand() % AmmoDefs.size()];
		}

		if (!WeaponDefs.empty())
		{
			OutCount = 1;

			return WeaponDefs[rand() % WeaponDefs.size()];
		}

		if (!AmmoDefs.empty())
		{
			OutCount = 12;

			return AmmoDefs[rand() % AmmoDefs.size()];
		}

		return nullptr;
	}

	static bool SpawnFallbackItem(ABuildingContainer* Container, AFortPlayerPawn* Pawn, bool bAmmo)
	{
		int32 Count = 0;
		auto Item = PickFallbackItem(bAmmo, Count);

		if (!Item)
			return false;

		auto Location = RandomLootLocation(Container->K2_GetActorLocation());

		SpawnPickup(Item, Location, Count, 0, EFortPickupSourceTypeFlag::Container, bAmmo ? EFortPickupSpawnSource::AmmoBox : EFortPickupSpawnSource::Chest, Pawn);

		LOG("Spawned fallback loot " + Item->GetName() + " from " + Container->GetName());

		return true;
	}

	static void SpawnContainerLoot(ABuildingContainer* Container, AFortPlayerPawn* Pawn)
	{
		auto bAmmo = IsAmmoContainer(Container);
		auto TierGroup = Container->SearchLootTierGroup;

		// Some containers ship without a tier group, so fall back to the
		// standard Athena treasure/ammo groups.
		if (TierGroup.ComparisonIndex == 0)
		{
			auto DefaultTierGroup = bAmmo ? L"Loot_AthenaAmmoLarge" : L"Loot_AthenaTreasure";

			TierGroup = GetDefaultObject<UKismetStringLibrary>()->Conv_StringToName(DefaultTierGroup);
		}

		TArray<FFortItemEntry> LootDrops;

		auto GameState = GetGameState();
		auto WorldLevel = GameState ? GameState->WorldLevel : 1;

		if (WorldLevel <= 0)
			WorldLevel = 1;

		EnsurePlaylistLootTables();

		GetDefaultObject<UFortKismetLibrary>()->PickLootDrops(UWorld::GetWorld(), &LootDrops, TierGroup, WorldLevel, Container->GetLootTier());

		auto SpawnSource = bAmmo ? EFortPickupSpawnSource::AmmoBox : EFortPickupSpawnSource::Chest;
		auto Center = Container->K2_GetActorLocation();

		int Spawned = 0;

		for (int i = 0; i < LootDrops.Num(); ++i)
		{
			auto& Drop = LootDrops[i];

			if (!Drop.ItemDefinition)
				continue;

			SpawnPickup(Drop.ItemDefinition, RandomLootLocation(Center), Drop.Count, Drop.LoadedAmmo, EFortPickupSourceTypeFlag::Container, SpawnSource, Pawn);

			Spawned++;
		}

		if (Spawned == 0 && SpawnFallbackItem(Container, Pawn, bAmmo))
			Spawned++;

		LOG("Opened " + Container->GetName() + " and spawned " + std::to_string(Spawned) + " loot drops");

		LootDrops.Free();
	}

	// Returns true when the interaction was a container we handled, so the
	// caller skips the native (non functional) search path.
	static bool OpenContainer(UFortControllerComponent_Interaction* InteractionComponent, UFortControllerComponent_Interaction_ServerAttemptInteract_Params* Params)
	{
		auto Container = Cast<ABuildingContainer>(Params->ReceivingActor);

		if (!Container)
			return false;

		if (Container->bAlreadySearched)
			return true;

		auto PlayerController = Cast<AFortPlayerControllerAthena>(InteractionComponent->GetOwner());
		auto Pawn = PlayerController ? (AFortPlayerPawn*)PlayerController->Pawn : nullptr;

		SpawnContainerLoot(Container, Pawn);

		Container->bAlreadySearched = true;
		Container->OnRep_bAlreadySearched();

		Container->SearchBounceData.SearchAnimationCount++;
		Container->BounceContainer();
		Container->ForceNetUpdate();

		return true;
	}
}
