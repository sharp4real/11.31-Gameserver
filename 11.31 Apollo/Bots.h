#pragma once
#include <cstdlib>

#include "Globals.h"
#include "Util.h"

// Fortnite's built in AI players are called Phoebe.
// Spawning BP_PlayerPawn_Athena_Phoebe is enough for the engine to attach
// BP_PhoebePlayerController, which runs the normal bot behavior tree.
namespace Bots
{
	static constexpr int BotsPerMatch = 10;

	static UClass* GetPhoebePawnClass()
	{
		static UClass* PawnClass = StaticLoadObject<UClass>("/Game/Athena/AI/Phoebe/BP_PlayerPawn_Athena_Phoebe.BP_PlayerPawn_Athena_Phoebe_C");

		if (!PawnClass)
			LOG("Failed to load BP_PlayerPawn_Athena_Phoebe");

		return PawnClass;
	}

	static UClass* GetPhoebeControllerClass()
	{
		static UClass* ControllerClass = StaticLoadObject<UClass>("/Game/Athena/AI/Phoebe/BP_PhoebePlayerController.BP_PhoebePlayerController_C");

		return ControllerClass;
	}

	static void EnsureBotManager()
	{
		auto GameMode = GetGameMode();

		if (!GameMode || GameMode->ServerBotManager)
			return;

		auto BotManager = (UFortServerBotManagerAthena*)GetDefaultObject<UGameplayStatics>()->SpawnObject(UFortServerBotManagerAthena::StaticClass(), GameMode);

		if (!BotManager)
		{
			LOG("Failed to create the server bot manager");
			return;
		}

		BotManager->CachedGameState = GetGameState();
		BotManager->CachedGameMode = GameMode;

		// Phoebe normally only fights the other teams. This makes her fight
		// human players even when no bot mutator is running.
		BotManager->bBotHostileToHumanPlayersOnly = true;

		GameMode->ServerBotManager = BotManager;

		LOG("Created the server bot manager");
	}

	static AFortAthenaMutator_Bots* GetBotMutator()
	{
		auto GameMode = GetGameMode();

		if (!GameMode || !GameMode->ServerBotManager)
			return nullptr;

		auto BotMutator = GameMode->ServerBotManager->CachedBotMutator;

		// The playlist normally supplies the bot mutator. If it is missing we
		// can still spawn the Phoebe pawn directly.
		if (!BotMutator)
		{
			BotMutator = Cast<AFortAthenaMutator_Bots>(GameMode->GetMutatorByClass(GameMode, AFortAthenaMutator_Bots::StaticClass()));
			GameMode->ServerBotManager->CachedBotMutator = BotMutator;
		}

		return BotMutator;
	}

	static void RegisterBot(AFortAthenaAIBotController* BotController, uint8 TeamIndex)
	{
		if (!BotController)
			return;

		auto PlayerState = Cast<AFortPlayerStateAthena>(BotController->PlayerState);

		if (!PlayerState)
		{
			LOG("Phoebe bot has no player state");
		}
		else
		{
			PlayerState->bIsABot = true;
			PlayerState->TeamIndex = TeamIndex;
			PlayerState->OnRep_TeamIndex(0);
			PlayerState->SquadId = TeamIndex;
			PlayerState->OnRep_SquadId();

			auto GameState = GetGameState();

			if (GameState)
			{
				bool bInPlayerArray = false;

				for (int i = 0; i < GameState->PlayerArray.Num(); ++i)
				{
					if (GameState->PlayerArray[i] == PlayerState)
					{
						bInPlayerArray = true;
						break;
					}
				}

				if (!bInPlayerArray)
					GameState->PlayerArray.Add(PlayerState);
			}
		}

		BotController->bIsAnAthenaGameParticipant = true;
		BotController->PlayerBotPawn = (AFortPlayerPawnAthena*)BotController->Pawn;

		auto GameMode = GetGameMode();

		if (!GameMode)
			return;

		BotController->CachedBotManager = GameMode->ServerBotManager;
		BotController->CachedGameMode = GameMode;

		if (GameMode->ServerBotManager)
			BotController->CachedBotMutator = GameMode->ServerBotManager->CachedBotMutator;

		bool bInAliveBots = false;

		for (int i = 0; i < GameMode->AliveBots.Num(); ++i)
		{
			if (GameMode->AliveBots[i] == BotController)
			{
				bInAliveBots = true;
				break;
			}
		}

		if (!bInAliveBots)
			GameMode->AliveBots.Add(BotController);
	}

	static void OnPossessedPawnDied(AFortAthenaAIBotController* BotController, AActor* DamagedActor)
	{
		auto Pawn = Cast<AFortPawn>(DamagedActor);

		// The callback is driven by the pawn's damage delegate, so make sure
		// this is actually a killing blow before unregistering the bot.
		if (!Pawn || (!Pawn->bIsDying && Pawn->GetHealth() > 0.f))
			return;

		auto GameMode = GetGameMode();

		if (!GameMode || !BotController)
			return;

		for (int i = 0; i < GameMode->AliveBots.Num(); ++i)
		{
			if (GameMode->AliveBots[i] == BotController)
			{
				GameMode->AliveBots.Remove(i);

				LOG("Phoebe bot died");

				return;
			}
		}
	}

	static void EnsureControllerPlayerStateClass(UClass* ControllerClass)
	{
		if (!ControllerClass)
			return;

		// PlayerStateClass is read while the controller spawns, so it has to
		// be set on the class default object before we create the controller.
		if (auto ControllerCDO = (AAIController*)ControllerClass->DefaultObject)
			ControllerCDO->PlayerStateClass = AFortPlayerStateAthena::StaticClass();
	}

	static bool SpawnBot(FVector Location, FRotator Rotation, uint8 TeamIndex, AActor* SpawnLocator)
	{
		auto PawnClass = GetPhoebePawnClass();

		if (!PawnClass)
			return false;

		AFortPlayerPawnAthena* Pawn = nullptr;

		// Preferred path: let Fortnite's own bot mutator create the pawn,
		// controller and player state exactly like a real match does.
		if (auto BotMutator = GetBotMutator())
			Pawn = BotMutator->SpawnBot(PawnClass, SpawnLocator, Location, Rotation, true);

		// Fallback: spawn the Phoebe pawn ourselves, the engine will attach
		// BP_PhoebePlayerController to it.
		if (!Pawn)
			Pawn = SpawnActor<AFortPlayerPawnAthena>(Location, Rotation, PawnClass);

		if (!Pawn)
		{
			LOG("Failed to spawn a Phoebe bot");
			return false;
		}

		Pawn->SetMaxHealth(100.f);
		Pawn->SetHealth(100.f);

		// The Phoebe pawn ships with BP_PhoebePlayerController as its AI
		// controller, so spawning it is normally enough. If the pawn did not
		// get possessed, possess it ourselves so the bot actually runs.
		if (!Pawn->Controller)
		{
			if (auto ControllerClass = GetPhoebeControllerClass())
			{
				EnsureControllerPlayerStateClass(ControllerClass);

				if (auto Controller = SpawnActor<AAIController>(Location, Rotation, ControllerClass))
					Controller->Possess(Pawn);
			}
		}

		if (auto BotController = Cast<AFortAthenaAIBotController>(Pawn->Controller))
		{
			BotController->SwitchTeam(TeamIndex);
			RegisterBot(BotController, TeamIndex);
		}

		LOG("Spawned a Phoebe bot");

		return true;
	}

	static void SpawnInitialBots(FVector Center, uint8 HumanTeam, AActor* SpawnLocator)
	{
		if (!UWorld::GetWorld())
			return;

		EnsureBotManager();

		// Put the bots on the opposite team from the human player.
		uint8 BotTeam = HumanTeam == 0 ? 1 : 0;

		TArray<AActor*> PlayerStarts;
		GetDefaultObject<UGameplayStatics>()->GetAllActorsOfClass(UWorld::GetWorld(), AFortPlayerStartWarmup::StaticClass(), &PlayerStarts);

		int Spawned = 0;

		for (int i = 0; i < BotsPerMatch; ++i)
		{
			FVector Location = Center;

			// Spread the bots over the map's player starts when we have them.
			if (PlayerStarts.Num() > 0)
			{
				if (auto Start = (AFortPlayerStartWarmup*)PlayerStarts[rand() % PlayerStarts.Num()])
					Location = Start->K2_GetActorLocation();

				Location.X += (rand() % 400) - 200;
				Location.Y += (rand() % 400) - 200;
			}
			else
			{
				Location.X += (rand() % 1600) - 800;
				Location.Y += (rand() % 1600) - 800;
			}

			Location.Z += 100.f;

			FRotator Rotation{};
			Rotation.Yaw = (float)(rand() % 360);

			if (SpawnBot(Location, Rotation, BotTeam, SpawnLocator))
				Spawned++;
		}

		PlayerStarts.Free();

		LOG("Spawned " + std::to_string(Spawned) + "/" + std::to_string(BotsPerMatch) + " Phoebe bots");
	}
}
