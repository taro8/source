#include "sgp.h"
#include <algorithm>
#include "ai.h"
#include "Isometric Utils.h"
#include "Overhead.h"
#include "math.h"
#include "Event Pump.h"
#include "Soldier Control.h"
#include "Overhead Types.h"
#include "opplist.h"
#include "Animation Control.h"
#include "Font Control.h"
#include "Interface.h"
#include "screenids.h"
#include "worldman.h"
#include "PATHAI.H"
#include "Points.h"
#include "Weapons.h"
#include "Items.h"
#include "Handle Items.h"
#include "AIInternals.h"
#include "Animation Data.h"
#include "LOS.h"
#include "Rotting Corpses.h"
#include "Structure Internals.h"
#include "message.h"
#include "TeamTurns.h"
#include "NPC.h"
#include "Dialogue Control.h"
#include "Soldier Profile.h"
#include "strategicmap.h"
#include "Tactical Save.h"
#include "Soldier Create.h"
#include "Explosion Control.h"
#include "Interactive Tiles.h"
#include "interface Dialogue.h"
#include "Vehicles.h"
#include "renderworld.h"
#include "AIList.h"
#include "Soldier macros.h"
#include "Bullets.h"
#include "physics.h"
#include "GameSettings.h"
#include "Debug Control.h"
#include "Interface Panels.h"
#include "Sound Control.h"
#include "Civ Quotes.h"
#include "Quests.h"
#include "Campaign Types.h"
#include "Queen Command.h"
#include "Points.h"
#include "Soldier Functions.h" // added by SANDRO
#include "Text.h"	// sevenfm
#include "english.h" // sevenfm: for ESC key

#include "connect.h"
// needed to use the modularized tactical AI:
#include "Plan.h"
#include "PlanFactoryLibrary.h"
#include "AbstractPlanFactory.h"

#ifdef JA2UB
#include "Ja25_Tactical.h"
#include "Ja25 Strategic Ai.h"
#endif

extern void PauseAITemporarily( void );
extern void UpdateEnemyUIBar( void );
extern void DisplayHiddenTurnbased( SOLDIERTYPE * pActingSoldier );
extern void AdjustNoAPToFinishMove( SOLDIERTYPE *pSoldier, BOOLEAN fSet );

void TurnBasedHandleNPCAI(SOLDIERTYPE *pSoldier);
void HandleAITacticalTraversal( SOLDIERTYPE * pSoldier );

extern void UpdateFastForwardMode(SOLDIERTYPE* pSoldier, INT8 bAction);

extern UINT8 gubElementsOnExplosionQueue;

extern BOOLEAN gfWaitingForTriggerTimer;

UINT8 gubAICounter;

//
// Commented out/ to fix:
// lots of other stuff, I think
//

//extern UINT8 gubDeadLockDelay;

//#define DEADLOCK_DELAY							10000 //Madd - let's see what this does -- orig: 15000
//#define DEADLOCK_DELAY							( gGameExternalOptions.gubDeadLockDelay * 1000 )

// Very representing if this computer is the host, therefore controlling the ai
extern	BYTE			gfAmIHost;

//#define TESTAI

INT8 GameOption[MAXGAMEOPTIONS] = {0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0};

#define AI_LIMIT_PER_UPDATE		1

BOOLEAN gfTurnBasedAI;

INT8 gbDiff[MAX_DIFF_PARMS][5] =
{
	//       AI DIFFICULTY SETTING
	// WIMPY  EASY  NORMAL  TOUGH  ELITE
	{  -20,  -10,     0,    10,     20  },     // DIFF_ENEMY_EQUIP_MOD
	{  -10,   -5,     0,     5,     10  },     // DIFF_ENEMY_TO_HIT_MOD
	{   -2,   -1,     0,     1,      2  },     // DIFF_ENEMY_INTERRUPT_MOD
	{   50,   65,    80,    90,     95  },     // DIFF_RADIO_RED_ALERT
	{    4,    6,     8,    10,     13  }      // DIFF_MAX_COVER_RANGE
};

// sevenfm
extern time_t gtTimeSinceMercAIStart;

void EndAIGuysTurn( SOLDIERTYPE *pSoldier );

void DebugAI( STR szOutput )
{
#ifdef DEBUGDECISIONS
	// Send regular debug msg AND AI debug message
	FILE *		DebugFile;

	DebugMsg( TOPIC_JA2, DBG_LEVEL_3, szOutput );
	if ((DebugFile = fopen( "aidebug.txt", "a+t" )) != NULL)
	{
		fputs( szOutput, DebugFile );
		fputs( "\n", DebugFile );
		fclose( DebugFile );
	}
#endif
}

STR szAction[] = {
	"AI_ACTION_NONE",

	"AI_ACTION_RANDOM_PATROL",
	"AI_ACTION_SEEK_FRIEND",
	"AI_ACTION_SEEK_OPPONENT",
	"AI_ACTION_TAKE_COVER",
	"AI_ACTION_GET_CLOSER",

	"AI_ACTION_POINT_PATROL",
	"AI_ACTION_LEAVE_WATER_GAS",
	"AI_ACTION_SEEK_NOISE",
	"AI_ACTION_ESCORTED_MOVE",
	"AI_ACTION_RUN_AWAY",

	"AI_ACTION_KNIFE_MOVE",
	"AI_ACTION_APPROACH_MERC",
	"AI_ACTION_TRACK",
	"AI_ACTION_EAT",
	"AI_ACTION_PICKUP_ITEM",

	"AI_ACTION_SCHEDULE_MOVE",
	"AI_ACTION_WALK",
	"AI_ACTION_RUN",
	"AI_ACTION_WITHDRAW",
	"AI_ACTION_FLANK_LEFT",
	"AI_ACTION_FLANK_RIGHT",
	"AI_ACTION_MOVE_TO_CLIMB",

	"AI_ACTION_CHANGE_FACING",

	"AI_ACTION_CHANGE_STANCE",

	"AI_ACTION_YELLOW_ALERT",
	"AI_ACTION_RED_ALERT",
	"AI_ACTION_CREATURE_CALL",
	"AI_ACTION_PULL_TRIGGER",

	"AI_ACTION_USE_DETONATOR",
	"AI_ACTION_FIRE_GUN",
	"AI_ACTION_TOSS_PROJECTILE",
	"AI_ACTION_KNIFE_STAB",
	"AI_ACTION_THROW_KNIFE",

	"AI_ACTION_GIVE_AID",
	"AI_ACTION_WAIT",
	"AI_ACTION_PENDING_ACTION",
	"AI_ACTION_DROP_ITEM",
	"AI_ACTION_COWER",

	"AI_ACTION_STOP_COWERING",
	"AI_ACTION_OPEN_OR_CLOSE_DOOR",
	"AI_ACTION_UNLOCK_DOOR",
	"AI_ACTION_LOCK_DOOR",
	"AI_ACTION_LOWER_GUN",

	"AI_ACTION_ABSOLUTELY_NONE",
	"AI_ACTION_CLIMB_ROOF",
	"AI_ACTION_END_TURN",
	"AI_ACTION_END_COWER_AND_MOVE",
	"AI_ACTION_TRAVERSE_DOWN",
	"AI_ACTION_OFFER_SURRENDER",
	"AI_ACTION_RAISE_GUN",
	"AI_ACTION_STEAL_MOVE",

	"AI_ACTION_RELOAD_GUN",

	"AI_ACTION_JUMP_WINDOW",
	"AI_ACTION_FREE_PRISONER",
	"AI_ACTION_USE_SKILL",
	"AI_ACTION_DOCTOR",
	"AI_ACTION_DOCTOR_SELF",
	"AI_ACTION_SELFDETONATE",
	"AI_ACTION_STOP_MEDIC"
};

// sevenfm
UINT32 guiAIStartCounter = 0, guiAILastCounter = 0;
//UINT8 gubAISelectedSoldier = NOBODY;
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <queue>
#include <memory>
#include <type_traits>
#include "FileMan.h"
#include <functional>
#include <utility>
#include <tuple>
#include <string>
#include <unordered_map>
#include <vector>
#include "worlddef.h"

namespace
{
    constexpr int TraceAllSoldiers = -2;
    unsigned traceTeamTurn = 0;
    unsigned enemyMovementTurn = 0;

    // Taro: remember where a red-alert soldier first failed to act on a lead.
    struct StalledSeek
    {
        INT32 grid = NOWHERE;
        INT8 level = -1;
        INT16 sectorX = 0;
        INT16 sectorY = 0;
        INT8 sectorZ = -1;
        bool turnBased = false;
        unsigned turn = 0;
        UINT32 time = 0;
    };
    StalledSeek stalledSeeks[TOTAL_SOLDIERS];

    bool SameStalledSeekPosition(const StalledSeek& stall, const SOLDIERTYPE* soldier)
    {
        return stall.grid == soldier->sGridNo && stall.level == soldier->pathing.bLevel &&
            stall.sectorX == gWorldSectorX && stall.sectorY == gWorldSectorY && stall.sectorZ == gbWorldSectorZ;
    }

    // Taro: stop a red-alert seek from immediately undoing an exposed cover retreat.
    struct RecentCoverExit
    {
        INT32 grid = NOWHERE;
        unsigned turn = 0;
        int sectorX = 0;
        int sectorY = 0;
        int sectorZ = -1;
        INT32 threat = NOWHERE;
    };

    RecentCoverExit recentCoverExits[TOTAL_SOLDIERS];
    // Taro: keep the firing target after the action slot has been reused or the ally ends the turn.
    RecentCoverExit recentGunfire[TOTAL_SOLDIERS];
    // Taro: a buddy belongs to only one pair, and can provide one bound per round.
    struct BuddyTeam
    {
        int partner = -1;
        int sectorX = 0;
        int sectorY = 0;
        int sectorZ = -1;
        unsigned lastBound = static_cast<unsigned>(-1);
    };
    BuddyTeam buddyTeams[TOTAL_SOLDIERS];
    RecentCoverExit recentReacquire[TOTAL_SOLDIERS];
    // Taro: bound the estimate to three full running turns (96 AP / 8 AP per tile).
    constexpr int pursuitRunTilesPerTurn = 12;
    constexpr unsigned pursuitMaxTurns = 3;
    constexpr unsigned pursuitCoverageTarget = 95;
    constexpr int pursuitMaxDistance = pursuitRunTilesPerTurn * pursuitMaxTurns;
    constexpr int pursuitMaxMovementCost = pursuitMaxDistance * 2;
    constexpr unsigned pursuitMaxElapsedMs = pursuitMaxDistance * 1000 / 3;
    constexpr unsigned pursuitMaxTiles = (2 * pursuitMaxDistance + 1) * (2 * pursuitMaxDistance + 1);

    // Taro: one reachability map per pursuit lead, shared by its searchers.
    struct PursuitArea
    {
        unsigned expandedTurns = 0;
        bool searched = false;
        std::vector<std::pair<int, INT32>> possible;
    };

    // Taro: keep a recent loss through the turn-based to real-time transition.
    // Taro: dying or departed units cannot sustain an identified pursuit.
    bool IsActivePursuitTarget(INT32 id)
    {
        if (id < 0)
            return true;
        const auto* target = id < TOTAL_SOLDIERS ? MercPtrs[id] : nullptr;
        return target && target->bActive && target->bInSector && target->stats.bLife >= OKLIFE;
    }

    struct PursuitLoss
    {
        RecentCoverExit location;
        INT8 level = -1;
        UINT32 sampledAt = 0;
        unsigned elapsedRealTime = 0;
        int loggedBucket = -1;
        UINT32 estimatedAt = 0;
        bool realTime = false;
        bool searching = false;
        bool approached = false;
        INT32 lastObserverGrid = NOWHERE;
        UINT8 lastDirection = 0;
        INT32 proposedStop = NOWHERE;
        INT32 lookAt = NOWHERE;
        INT32 activeApproach = NOWHERE;
        INT32 retryGrid = NOWHERE;
        UINT32 retryAt = 0;
        unsigned retries = 0;
        std::vector<INT32> approachTargets;
        std::shared_ptr<PursuitArea> area;
        unsigned watchRecordedAtTurn = pursuitMaxTurns;
        std::unordered_map<INT32, bool> watched;
        std::unordered_map<INT32, bool> inspected;

        bool Searched() const { return area && area->searched; }
    };
    PursuitLoss pursuitLosses[TOTAL_SOLDIERS];

    // Taro: sweep shares inspected tiles and reserves search goals across the sector.
    struct SweepSearcher
    {
        INT32 observedGrid = NOWHERE;
        INT8 level = -1;
        UINT8 direction = 0;
        UINT8 stance = 0;
        INT32 goal = NOWHERE;
        int buddy = -1;
        int zone = -1;
        unsigned failedZoneSearches = 0;
        std::unordered_map<int, UINT32> deferredZones;
        INT32 lastMoveOrigin = NOWHERE;
        INT32 lastMoveStop = NOWHERE;
        INT32 investigation = NOWHERE;
        INT32 blockedInvestigation = NOWHERE;
        UINT32 blockedInvestigationAt = 0;
        unsigned lastWatchTurn = static_cast<unsigned>(-1);
        std::unordered_map<INT32, UINT32> blocked;
    };

    struct SectorSweep
    {
        int sectorX = 0;
        int sectorY = 0;
        int sectorZ = -1;
        std::vector<UINT8> inspected[2];
        std::vector<INT32> tiles[2];
        unsigned remaining[2] = {};
        std::unordered_map<INT32, UINT32> investigated[2];
        SweepSearcher searchers[TOTAL_SOLDIERS];
    };
    SectorSweep sectorSweep;

    // Taro: retain provenance for the engine's anonymous noise slots.
    struct SweepNoiseReport
    {
        INT32 grid = NOWHERE;
        INT8 level = -1;
        BOOLEAN excluded = FALSE;
    };
    SweepNoiseReport privateSweepNoise[TOTAL_SOLDIERS];
    SweepNoiseReport publicSweepNoise[MAXTEAMS];

    bool SweepInCurrentSector()
    {
        return sectorSweep.sectorX == gWorldSectorX && sectorSweep.sectorY == gWorldSectorY &&
            sectorSweep.sectorZ == gbWorldSectorZ;
    }
    // Taro: keep the preceding tile of an interrupted advance for the next combat decision.
    RecentCoverExit interruptedAdvanceSteps[TOTAL_SOLDIERS];
    // Taro: remember where to face after falling back from an interrupted advance.
    struct ContactPreparation
    {
        RecentCoverExit position;
        bool triedFacing = false;
        bool triedReady = false;
    };
    ContactPreparation contactPreparations[TOTAL_SOLDIERS];
    RecentCoverExit recentCautiousDetours[TOTAL_SOLDIERS];
    // Taro: retain the destination and previous stop of a multi-turn flank.
    struct FlankObjective
    {
        RecentCoverExit destination;
        INT32 origin = NOWHERE;
        INT32 stop = NOWHERE;
        INT8 action = AI_ACTION_NONE;
        unsigned unconnectedLegs = 0;
    };
    FlankObjective flankObjectives[TOTAL_SOLDIERS];
    // Taro: preserve firing intent and remember failed positions for this contact.
    RecentCoverExit plannedFiringMoves[TOTAL_SOLDIERS];
    RecentCoverExit failedFiringMoves[TOTAL_SOLDIERS];
    struct CoverMove
    {
        RecentCoverExit arrival;
        INT32 origin = NOWHERE;
    };
    CoverMove lastCoverMoves[TOTAL_SOLDIERS];

    bool IsRecentCoverRecord(const RecentCoverExit& record)
    {
        return record.sectorX == gWorldSectorX && record.sectorY == gWorldSectorY &&
            record.sectorZ == gbWorldSectorZ && enemyMovementTurn - record.turn <= 1;
    }

    // Taro: evaluate repeated attacks at the position where they happened.
    struct IncomingPressure
    {
        RecentCoverExit position;
        INT8 level = -1;
        int volleys = 0;
        int damage = 0;
    };
    IncomingPressure incomingPressure[TOTAL_SOLDIERS];

    bool PressureApplies(const IncomingPressure& pressure, const SOLDIERTYPE* soldier)
    {
        const auto& position = pressure.position;
        return position.grid == soldier->sGridNo && pressure.level == soldier->pathing.bLevel &&
            position.sectorX == gWorldSectorX && position.sectorY == gWorldSectorY &&
            position.sectorZ == gbWorldSectorZ && enemyMovementTurn - position.turn <= 1;
    }

    bool RecentlyLeftExposedTile(const SOLDIERTYPE* soldier, INT32 grid)
    {
        if (soldier->bTeam != ENEMY_TEAM || soldier->aiData.bAlertStatus != STATUS_RED ||
            soldier->ubID.i >= TOTAL_SOLDIERS)
            return false;
        const auto& exit = recentCoverExits[soldier->ubID.i];
        return exit.grid == grid && exit.sectorX == gWorldSectorX && exit.sectorY == gWorldSectorY &&
            exit.sectorZ == gbWorldSectorZ && enemyMovementTurn - exit.turn < 4;
    }
    unsigned traceDecisionSequence = 0;
    unsigned traceDecisionBySoldier[TOTAL_SOLDIERS] = {};

    // Taro: give routes a buffer beyond the configured normal visibility range.
    int PredictedRouteSightRange()
	{
		const int bonusPercent = 25; // <--- Change this single value (e.g., 10, 25, 50)
		const int maxBonus = 10;     // <--- Optional cap

		const int baseRange = MaxNormalDistanceVisible();
		if (baseRange <= 0)
			return baseRange;

		const int bonus = (baseRange * bonusPercent + 99) / 100;
		return baseRange + (std::min)(bonus, maxBonus);
	}

    struct RouteTraceThreat
    {
        INT32 grid = NOWHERE;
        INT8 level = -1;
        bool advanceToContact = false;
        bool protectedSeek = false;
        bool buddySupported = false;
    };
    RouteTraceThreat routeTraceThreats[TOTAL_SOLDIERS];

    // Taro: keep direct-approach assignments across turns and while the owners are firing.
    struct AdvanceOwner
    {
        int id;
        int holds = 0;
        bool shiftedLane = false;
    };

    struct AdvanceAssignment
    {
        INT32 grid;
        INT8 level;
        int contact;
        std::vector<AdvanceOwner> owners;
        int failedOwner = -1;
    };

    std::vector<AdvanceAssignment> advanceAssignments;
    int advanceSectorX = 0;
    int advanceSectorY = 0;
    int advanceSectorZ = -1;

    bool CanJoinAdvanceGroup(SOLDIERTYPE* soldier)
    {
        return soldier && soldier->bActive && soldier->bInSector && soldier->bTeam == ENEMY_TEAM &&
            IS_MERC_BODY_TYPE(soldier) && soldier->stats.bLife >= OKLIFE && !soldier->bCollapsed &&
            !soldier->IsZombie() && soldier->pathing.bLevel == 0 &&
            soldier->aiData.bAlertStatus >= STATUS_RED && soldier->aiData.bAIMorale != MORALE_HOPELESS &&
            soldier->aiData.bOrders != STATIONARY && soldier->aiData.bOrders != ONGUARD &&
            soldier->aiData.bOrders != SNIPER &&
            !soldier->ubQuoteActionID && TileIsOutOfBounds(soldier->sAbsoluteFinalDestination) &&
            !soldier->MercInWater() &&
            soldier->inv[HANDPOS].exists() &&
            Item[soldier->inv[HANDPOS].usItem].usItemClass == IC_GUN &&
            FindAIUsableObjClass(soldier, IC_GUN) == HANDPOS;
    }

    void RecordAdvanceLegResult(SOLDIERTYPE* soldier, bool dispatched)
    {
        for (auto& assignment : advanceAssignments)
        {
            const int id = soldier->ubID.i;
            const auto owner = std::find_if(assignment.owners.begin(), assignment.owners.end(),
                [id](const AdvanceOwner& entry) { return entry.id == id; });
            if (owner == assignment.owners.end())
                continue;

            if (dispatched)
                owner->holds = 0;
            else if (++owner->holds >= 2)
            {
                assignment.failedOwner = id;
                assignment.owners.erase(owner);
                TraceAIDecision(soldier, "ADVANCE_ASSIGN", "status=released reason=repeated_hold threat=%d", assignment.grid);
            }
            return;
        }
    }
    thread_local const SOLDIERTYPE* exposurePathSoldier = nullptr;

    // Taro: snapshot every known hostile position for this decision. Only contact
    // records supply positions. The live roster supplies identity and allegiance.
    struct RouteContact
    {
        INT32 grid;
        INT8 level;
        int id;
        int knowledge;
        SOLDIERTYPE* shooter;
    };

    struct RouteProjectileExposure
    {
        int worstCTGT = 0;
        int sampledContacts = 0;
    };

    struct RouteVisibilityContext
    {
        const SOLDIERTYPE* owner = nullptr;
        int range = 0;
        std::vector<RouteContact> contacts;
        std::unordered_map<unsigned long long, int> visibleCounts;
        std::unordered_map<unsigned long long, RouteProjectileExposure> projectileExposure;

        // Taro: sample projectile penetration from known grids, independently of sight.
        RouteProjectileExposure ProjectileExposure(INT32 grid, INT8 level, int stance)
        {
            const auto key = (static_cast<unsigned long long>(grid) << 16) |
                (static_cast<unsigned long long>(static_cast<UINT8>(level)) << 8) |
                static_cast<UINT8>(stance);
            const auto cached = projectileExposure.find(key);
            if (cached != projectileExposure.end())
                return cached->second;

            const FLOAT torso = stance == ANIM_PRONE ? PRONE_TORSO_TARGET_POS :
                (stance == ANIM_CROUCH ? CROUCHED_TORSO_TARGET_POS : STANDING_TORSO_TARGET_POS);
            const FLOAT z = torso + level * PROFILE_Z_SIZE * HEIGHT_UNITS_PER_INDEX +
                CONVERT_PIXELS_TO_HEIGHTUNITS(gpWorldLevelData[grid].sHeight);
            INT16 x, y;
            ConvertGridNoToCenterCellXY(grid, &x, &y);
            RouteProjectileExposure result;
            for (const RouteContact& contact : contacts)
            {
                if (!contact.shooter || range <= 0 || PythSpacesAway(contact.grid, grid) > range)
                    continue;

                ++result.sampledContacts;
                if (contact.grid == grid && contact.level == level)
                {
                    result.worstCTGT = 100;
                    break;
                }

                // Taro: as in the stock cover search, temporarily project the shooter onto the AI's known location.
                auto& shooter = *contact.shooter;
                const INT32 realGrid = shooter.sGridNo;
                const FLOAT realX = shooter.dXPos;
                const FLOAT realY = shooter.dYPos;
                const INT8 realLevel = shooter.pathing.bLevel;
                const SoldierID realTarget = shooter.ubCTGTTargetID;
                const UINT16 realWeapon = shooter.usAttackingWeapon;
                INT16 sourceX, sourceY;
                ConvertGridNoToCenterCellXY(contact.grid, &sourceX, &sourceY);
                shooter.sGridNo = contact.grid;
                shooter.dXPos = static_cast<FLOAT>(sourceX);
                shooter.dYPos = static_cast<FLOAT>(sourceY);
                shooter.pathing.bLevel = contact.level;
                shooter.ubCTGTTargetID = owner->ubID;
                // Taro: use the engine's generic projectile for both seen and suspected contacts.
                shooter.usAttackingWeapon = 0;
                const int chance = ChanceToGetThrough(&shooter, static_cast<FLOAT>(x), static_cast<FLOAT>(y), z);
                shooter.usAttackingWeapon = realWeapon;
                shooter.ubCTGTTargetID = realTarget;
                shooter.pathing.bLevel = realLevel;
                shooter.dYPos = realY;
                shooter.dXPos = realX;
                shooter.sGridNo = realGrid;
                result.worstCTGT = max(result.worstCTGT, chance);
                if (result.worstCTGT >= 100)
                    break;
            }
            projectileExposure.emplace(key, result);
            return result;
        }

        int CountVisible(INT32 grid, INT8 level, int stance, bool buffered = true)
        {
            // Taro: distinguish normal-range sight from the additional planning buffer.
            const auto key = (static_cast<unsigned long long>(grid) << 17) |
                (static_cast<unsigned long long>(static_cast<UINT8>(level)) << 9) |
                (static_cast<unsigned long long>(buffered) << 8) | static_cast<UINT8>(stance);
            const int sightRange = buffered ? range : MaxNormalDistanceVisible();
            const auto cached = visibleCounts.find(key);
            if (cached != visibleCounts.end())
                return cached->second;

            const FLOAT height = stance == ANIM_PRONE ? PRONE_LOS_POS :
                (stance == ANIM_CROUCH ? CROUCHED_LOS_POS : STANDING_LOS_POS);
            const int x = grid % WORLD_COLS;
            const int y = grid / WORLD_COLS;
            int count = 0;
            for (const RouteContact& contact : contacts)
            {
                if (grid == contact.grid && level == contact.level)
                {
                    ++count;
                    continue;
                }
                if (sightRange <= 0 || std::abs(x - contact.grid % WORLD_COLS) > sightRange ||
                    std::abs(y - contact.grid / WORLD_COLS) > sightRange)
                    continue;
                if (LocationToLocationLineOfSightTest(contact.grid, contact.level, grid, level,
                    TRUE, sightRange, STANDING_LOS_POS, height) != 0)
                    ++count;
            }
            visibleCounts.emplace(key, count);
            return count;
        }
    };

    thread_local RouteVisibilityContext routeVisibility;

    RouteVisibilityContext& GetRouteVisibility(SOLDIERTYPE* soldier)
    {
        if (routeVisibility.owner == soldier)
            return routeVisibility;

        routeVisibility.owner = soldier;
        routeVisibility.range = PredictedRouteSightRange();
        routeVisibility.contacts.clear();
        routeVisibility.visibleCounts.clear();
        routeVisibility.projectileExposure.clear();

        const RouteTraceThreat& disturbance = routeTraceThreats[soldier->ubID.i];
        bool disturbanceAlreadyCovered = false;
        for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
        {
            SOLDIERTYPE* opponent = MercSlots[slot];
            if (!opponent || opponent->bSide == soldier->bSide || CONSIDERED_NEUTRAL(soldier, opponent))
                continue;

            const INT8 knowledge = Knowledge(soldier, opponent->ubID);
            if (knowledge == NOT_HEARD_OR_SEEN)
                continue;

            const INT32 grid = KnownLocation(soldier, opponent->ubID);
            const INT8 level = KnownLevel(soldier, opponent->ubID);
            if (TileIsOutOfBounds(grid) || level < 0 || level > 1)
                continue;

            routeVisibility.contacts.push_back({grid, level, static_cast<int>(opponent->ubID.i), knowledge, opponent});
            if (grid == disturbance.grid && level == disturbance.level)
                disturbanceAlreadyCovered = true;
        }

        if (!disturbanceAlreadyCovered && !TileIsOutOfBounds(disturbance.grid) &&
            disturbance.level >= 0 && disturbance.level <= 1)
            routeVisibility.contacts.push_back({disturbance.grid, disturbance.level, -1, NOT_HEARD_OR_SEEN, nullptr});

        return routeVisibility;
    }

    int ReadAITraceSoldier()
    {
        const char* value = std::getenv("JA2_AI_TRACE_SOLDIER");
        if (value && std::strcmp(value, "ALL") == 0)
            return TraceAllSoldiers;
        if (!value || *value < '0' || *value > '9')
            return -1;

        char* end = nullptr;
        const long id = std::strtol(value, &end, 10);
        return *end == '\0' && id >= 0 && id <= (std::numeric_limits<UINT16>::max)()
            ? static_cast<int>(id) : -1;
    }

    int AITraceSoldier()
    {
        static const int soldier = ReadAITraceSoldier();
        return soldier;
    }

    long long AITraceSessionTime()
    {
        static const auto started = static_cast<long long>(time(0));
        return started;
    }

    std::FILE* OpenAITrace()
    {
        static bool wroteSessionHeader = false;
        // Taro: start a fresh trace when this launch writes its session header.
        std::FILE* file = std::fopen("AI_ActionTrace.txt", wroteSessionHeader ? "a" : "w");
        if (file && !wroteSessionHeader)
        {
            if (AITraceSoldier() == TraceAllSoldiers)
                std::fprintf(file, "\n--- JA2 AI SESSION START time=%lld soldier=ALL ---\n", AITraceSessionTime());
            else
                std::fprintf(file, "\n--- JA2 AI SESSION START time=%lld soldier=%d ---\n",
                    AITraceSessionTime(), AITraceSoldier());
            wroteSessionHeader = true;
        }
        return file;
    }

    std::FILE* OpenAITraceForSoldier(unsigned soldierId)
    {
        const int traceSoldier = AITraceSoldier();
        if (traceSoldier == TraceAllSoldiers)
            return OpenAITrace();

        if (traceSoldier >= 0 && soldierId == static_cast<unsigned>(traceSoldier))
            return OpenAITrace();

        return nullptr;
    }

    void EndAITraceRecord(std::FILE* file)
    {
        std::fputc('\n', file);
        std::fclose(file);
    }

    unsigned AITraceDecisionId(unsigned soldierId)
    {
        return soldierId < TOTAL_SOLDIERS ? traceDecisionBySoldier[soldierId] : 0;
    }

    // Taro: use available AP to bound the search for a less exposed first leg.
    // The search reads engine edges and AP costs without plotting into the live path buffer.
    // Taro: a flank should break sight quickly rather than cross a long visible lane.
    constexpr int maxFlankExposureStreak = 3;
    // Taro: allow one step to leave heavy exposure, then keep the cover approach protected.
    constexpr int maxCoverApproachCTGT = 40;
    // Taro: a short flank is a local separation move within the advance role.
    constexpr int shortFlankRadius = 20;
    constexpr int shortFlankAllyRange = 10;
    constexpr int shortFlankSeparation = 3;

    int AdvanceLaneOffset(INT32 origin, INT32 target, INT32 tile)
    {
        const int dx = target % WORLD_COLS - origin % WORLD_COLS;
        const int dy = target / WORLD_COLS - origin / WORLD_COLS;
        const int tileX = tile % WORLD_COLS - origin % WORLD_COLS;
        const int tileY = tile / WORLD_COLS - origin / WORLD_COLS;
        const int scale = max(std::abs(dx), std::abs(dy));
        return scale ? std::abs(dx * tileY - dy * tileX) / scale : 0;
    }

    INT32 FindAdvanceLaneAlly(const SOLDIERTYPE* soldier, INT32 threat)
    {
        INT32 closest = NOWHERE;
        int bestDistance = shortFlankAllyRange + 1;
        const int ownDistance = PythSpacesAway(soldier->sGridNo, threat);
        for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
        {
            const SOLDIERTYPE* ally = MercSlots[slot];
            if (!ally || ally == soldier || ally->bTeam != soldier->bTeam || !ally->bInSector ||
                ally->stats.bLife < OKLIFE || ally->pathing.bLevel != soldier->pathing.bLevel ||
                TileIsOutOfBounds(ally->sGridNo) || PythSpacesAway(ally->sGridNo, threat) >= ownDistance ||
                AdvanceLaneOffset(soldier->sGridNo, threat, ally->sGridNo) >= shortFlankSeparation)
                continue;

            const int distance = PythSpacesAway(soldier->sGridNo, ally->sGridNo);
            if (distance < bestDistance)
            {
                closest = ally->sGridNo;
                bestDistance = distance;
            }
        }
        return closest;
    }

    struct SafeLeg
    {
        std::vector<INT32> tiles;
        int movementAP = 0;
        int stanceAP = 0;
        int endStance = ANIM_STAND;
        int exposedSteps = 0;
        int longestExposure = 0;
        int endingExposure = 0;
        int exposureCost = 0;
        int stopVisibleContacts = 0;
        RouteProjectileExposure stopProjectile;
        bool concealed = false;
        bool contactView = false;
        int attackReserveAP = 0;
        UINT16 movementMode = WALKING;
        int crowdingCost = 0;
    };

    // Taro: near any known contact, consider whether a lower movement stance breaks sight.
    bool WithinPossibleContactView(const RouteVisibilityContext& visibility, INT32 grid)
    {
        return std::any_of(visibility.contacts.begin(), visibility.contacts.end(),
            [&](const RouteContact& contact) { return PythSpacesAway(grid, contact.grid) <= visibility.range; });
    }

    int RouteProjectileCost(RouteVisibilityContext& visibility, const SafeLeg& leg)
    {
        int cost = 0;
        const auto stance = gAnimControl[leg.movementMode].ubEndHeight;
        // The last element is the origin, where no movement is spent.
        for (auto tile = leg.tiles.begin(); tile != leg.tiles.end() - 1; ++tile)
        {
            const auto shot = visibility.ProjectileExposure(*tile, 0, stance);
            cost += shot.sampledContacts ? shot.worstCTGT : 0;
        }
        return cost;
    }

    bool CrouchWalkReducesExposure(RouteVisibilityContext& visibility, const SafeLeg& crouched,
        const SafeLeg& standing)
    {
        if (crouched.tiles.empty())
            return false;
        if (standing.tiles.empty())
            return true;
        const auto crouchedSight = std::make_pair(crouched.exposedSteps, crouched.longestExposure);
        const auto standingSight = std::make_pair(standing.exposedSteps, standing.longestExposure);
        const int standingProjectile = RouteProjectileCost(visibility, standing);
        const int crouchedProjectile = RouteProjectileCost(visibility, crouched);
        return crouchedSight <= standingSight && crouchedProjectile <= standingProjectile &&
            (crouchedSight < standingSight || crouchedProjectile < standingProjectile);
    }

    SafeLeg FindSafeGroundLeg(SOLDIERTYPE* soldier, INT32 start, INT32 goal, RouteVisibilityContext& visibility,
        int availableAP, UINT16 startingAnimation, bool preferProgress, int incomingExposure,
        const RouteTraceThreat* advanceThreat = nullptr, int attackReserveAP = 0,
        bool respectRoaming = false, bool flank = false, bool coverApproach = false, INT32 laneAlly = NOWHERE,
        int exposedExitSteps = 1, bool concealedClimb = false, bool seekDetour = false,
        INT32 excludedStop = NOWHERE, bool allowFlankDetour = false, INT32 retreatThreat = NOWHERE)
    {

        struct Node
        {
            int score = (std::numeric_limits<int>::max)();
            INT32 parent = NOWHERE;
            int ap = 0;
            int exposed = 0;
            int exposureCost = 0;
            int streak = 0;
            int longest = 0;
            bool closed = false;
        };

        if (TileIsOutOfBounds(start) || TileIsOutOfBounds(goal) || availableAP <= 0)
            return {};


        const UINT16 mode = soldier->usUIMovementMode;
        const auto movementStance = gAnimControl[mode].ubHeight;
        const bool escapeFlank = flank && visibility.CountVisible(start, 0, movementStance, false) > 0;
        const bool breakContact = !TileIsOutOfBounds(retreatThreat);
        const int startThreatDistance = breakContact ? PythSpacesAway(start, retreatThreat) : 0;



        const int crouchAP = GetAPsCrouch(soldier, TRUE);
        const int proneAP = GetAPsProne(soldier, TRUE);
        const int stanceAP[] = {
            0,
            movementStance == ANIM_STAND ? crouchAP : 0,
            (movementStance == ANIM_STAND ? crouchAP : 0) +
                (movementStance == ANIM_PRONE ? 0 : proneAP)
        };
        const int stances[] = {movementStance, ANIM_CROUCH, ANIM_PRONE};
        const int initialDistance = PythSpacesAway(start, goal);
        const bool shortFlank = advanceThreat && !TileIsOutOfBounds(laneAlly);
        INT32 roamingOrigin = start;
        const int roamingRange = respectRoaming ? RoamingRange(soldier, &roamingOrigin) : 0;
        const bool limitRoaming = respectRoaming && !TileIsOutOfBounds(roamingOrigin) &&
            SpacesAway(roamingOrigin, goal) > roamingRange;
        const int gunRange = advanceThreat ? AIGunRange(soldier) : 0;
        // Taro: prefer separate approach and firing lanes, including on maps without rooms.
        std::vector<INT32> nearbyAllies;
        if (advanceThreat || seekDetour)
        {
            for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
            {
                const SOLDIERTYPE* ally = MercSlots[slot];
                if (ally && ally != soldier && ally->bTeam == soldier->bTeam && ally->bActive &&
                    ally->bInSector && ally->stats.bLife >= OKLIFE && ally->pathing.bLevel == 0 &&
                    !TileIsOutOfBounds(ally->sGridNo) && PythSpacesAway(start, ally->sGridNo) <= 25)
                    nearbyAllies.push_back(ally->sGridNo);
            }
        }
        const auto startExposure = coverApproach ? visibility.ProjectileExposure(start, 0, movementStance) :
            RouteProjectileExposure{};
        const auto* previousDetour = seekDetour && soldier->ubID.i < TOTAL_SOLDIERS
            ? &recentCautiousDetours[soldier->ubID.i] : nullptr;
        const INT32 avoidDetourReturn = previousDetour && previousDetour->sectorX == gWorldSectorX &&
            previousDetour->sectorY == gWorldSectorY && previousDetour->sectorZ == gbWorldSectorZ &&
            enemyMovementTurn - previousDetour->turn < 3 ? previousDetour->grid : NOWHERE;
        const bool checkForTrap = respectRoaming && !ArmySeesOpponents();
        int forwardStops = 0;
        int visibleStops = 0;
        int exposureLimited = 0;
        int reserveRejected = 0;

        std::unordered_map<INT32, Node> nodes;
        using QueueEntry = std::pair<int, INT32>;
        std::priority_queue<QueueEntry, std::vector<QueueEntry>, std::greater<QueueEntry>> pending;
        nodes[start].score = 0;
        // Taro: an exposed turn boundary carries the active streak into the next leg.
        nodes[start].streak = incomingExposure;
        pending.emplace(0, start);
        SafeLeg best;
        INT32 bestGrid = NOWHERE;
        std::tuple<int, int, int, int, int, int, int> bestRank;

        while (!pending.empty())
        {
            const QueueEntry entry = pending.top();
            pending.pop();
            const INT32 grid = entry.second;
            Node& current = nodes.at(grid);
            if (current.closed || entry.first != current.score)
                continue;

            current.closed = true;
            const int distance = PythSpacesAway(grid, goal);
            const bool laneProgress = shortFlank && distance <= initialDistance &&
                AdvanceLaneOffset(laneAlly, goal, grid) >= shortFlankSeparation;
            // Taro: allow a sideways or backward staging leg when testing a wider route.
            const int threatDistance = breakContact ? PythSpacesAway(grid, retreatThreat) : 0;
            const bool improvesPosition = breakContact ? threatDistance > startThreatDistance :
                shortFlank ? laneProgress :
                (distance < initialDistance || escapeFlank || (allowFlankDetour && distance <= initialDistance + 8));
            const bool detourCandidate = seekDetour && grid != avoidDetourReturn && distance <= initialDistance + 2;
            if (grid != start && grid != excludedStop && (seekDetour ? detourCandidate : (coverApproach ? grid == goal : improvesPosition)) &&
                (!checkForTrap || GetNearestRottingCorpseAIWarning(grid) == 0))
            {
                ++forwardStops;
                int crowding = 0;
                for (const INT32 ally : nearbyAllies)
                {
                    const int separation = PythSpacesAway(grid, ally);
                    if (separation < 6)
                    {
                        crowding += (6 - separation) * 10;
                        if (AdvanceLaneOffset(ally, goal, grid) < shortFlankSeparation)
                            crowding += 12;
                    }
                }

                for (int stanceIndex = 0; stanceIndex < 3; ++stanceIndex)
                {
                    if ((stanceIndex == 1 && movementStance != ANIM_STAND) ||
                        (stanceIndex == 2 && movementStance == ANIM_PRONE))
                        continue;
                    const int totalAP = current.ap + stanceAP[stanceIndex];
                    if (totalAP > availableAP)
                        continue;

                    const int stopVisibleContacts = visibility.CountVisible(grid, 0, stances[stanceIndex]);
                    const bool concealed = stopVisibleContacts == 0;
                    const int endingExposure = concealed ? 0 : max(1, current.streak);
                    const int longestExposure = max(current.longest, endingExposure);

                    const auto projectile = preferProgress ? RouteProjectileExposure{} :
                        visibility.ProjectileExposure(grid, 0, stances[stanceIndex]);
                    // Taro: prefer blocked projectile lanes, then concealment, then exposed stops.
                    // Favor short exposure on the way to a protected stop.
                    const bool covered = projectile.sampledContacts > 0 && projectile.worstCTGT == 0;
                    const int protection = covered ? 0 : (concealed ? 1 : 2);
                    const int ctgt = projectile.sampledContacts > 0 ? projectile.worstCTGT : 100;
                    const int normalSight = flank && !concealed
                        ? visibility.CountVisible(grid, 0, stances[stanceIndex], false) : 0;
                    if ((flank && normalSight > 0 && ctgt > maxCoverApproachCTGT) ||
                        (breakContact && (normalSight > 0 || ctgt > maxCoverApproachCTGT)))
                    {
                        ++visibleStops;
                        continue;
                    }
                    // Taro: a detour must either make progress under cover or get us to
                    // materially better cover when a few steps away from contact are needed.
                    if (seekDetour && (!projectile.sampledContacts || ctgt > maxCoverApproachCTGT ||
                        (distance >= initialDistance && (!startExposure.sampledContacts ||
                            startExposure.worstCTGT - ctgt < 20))))
                        continue;
                    // Taro: advance looks for a firing opportunity, with cover and
                    // spacing used to compare positions that can perform the same job.
                    const FLOAT viewHeight = stances[stanceIndex] == ANIM_PRONE ? PRONE_LOS_POS :
                        (stances[stanceIndex] == ANIM_CROUCH ? CROUCHED_LOS_POS : STANDING_LOS_POS);
                    const bool contactView = advanceThreat && LocationToLocationLineOfSightTest(
                        grid, 0, advanceThreat->grid, advanceThreat->level, TRUE,
                        MaxNormalDistanceVisible(), viewHeight, STANDING_LOS_POS) != 0;
                    // Taro: spend the full movement budget on staging legs. Only a
                    // predicted sightline within gun range needs shot and crouch AP.
                    const bool firingOpportunity = contactView && gunRange > 0 &&
                        PythSpacesAway(grid, advanceThreat->grid) <= gunRange;
                    // Taro: cover with a view is useful even without a shot this turn.
                    const bool canFire = firingOpportunity && attackReserveAP > 0 &&
                        totalAP + attackReserveAP <= availableAP;
                    const bool protectedContact = contactView && projectile.sampledContacts &&
                        ctgt <= maxCoverApproachCTGT;
                    const bool supportedBound = advanceThreat && advanceThreat->buddySupported;
                    if (advanceThreat && !canFire && ctgt > maxCoverApproachCTGT &&
                        (!concealed || current.exposed > 0 || supportedBound))
                    {
                        if (firingOpportunity)
                            ++reserveRejected;
                        continue;
                    }
                    const int reserve = canFire ? attackReserveAP : 0;

                    const auto rank = breakContact
                        ? std::make_tuple(0, current.exposureCost + 2 * ctgt - 12 * (threatDistance - startThreatDistance),
                            stopVisibleContacts, current.score, distance, totalAP, ctgt)
                        : advanceThreat
                        ? std::make_tuple(supportedBound ? 0 : canFire ? 0 : protectedContact ? 1 : 2,
                            distance * 12 + crowding + ctgt / 2 + current.exposureCost -
                                (supportedBound && canFire ? 12 : 0),
                            stopVisibleContacts, current.score, distance, totalAP, ctgt)
                        : seekDetour
                        ? std::make_tuple(0, distance * 12 + crowding + ctgt / 2, current.score,
                            longestExposure, distance, totalAP, ctgt)
                        : flank && !preferProgress
                        // Taro: trade AP-equivalent progress against exposure within the flank limit.
                        ? std::make_tuple(0, distance * 8 + current.exposureCost + normalSight * 12 + stopVisibleContacts * 2,
                            longestExposure, protection, distance, totalAP, ctgt)
                        : preferProgress
                        ? std::make_tuple(distance, totalAP, stopVisibleContacts, current.exposureCost,
                            longestExposure, current.exposed, 0)
                        : std::make_tuple(protection, concealed ? 0 : stopVisibleContacts,
                            protection < 2 ? current.exposureCost : ctgt, distance, ctgt, longestExposure, totalAP);
                    if (bestGrid != NOWHERE && bestRank <= rank)
                        continue;

                    bestGrid = grid;
                    bestRank = rank;
                    best.movementAP = current.ap;
                    best.movementMode = mode;
                    best.crowdingCost = crowding;
                    best.stanceAP = stanceAP[stanceIndex];
                    best.endStance = stances[stanceIndex];
                    best.exposedSteps = current.exposed;
                    best.longestExposure = longestExposure;
                    best.endingExposure = endingExposure;
                    best.exposureCost = current.exposureCost;
                    best.stopVisibleContacts = stopVisibleContacts;
                    best.stopProjectile = projectile;
                    best.contactView = contactView;
                    best.attackReserveAP = reserve;
                    best.concealed = concealed;
                }
            }

            if (coverApproach && !seekDetour && bestGrid == goal)
                break;

            for (UINT8 direction = 0; direction < NUM_WORLD_DIRECTIONS; ++direction)
            {
                const INT32 next = NewGridNo(grid, DirectionInc(direction));
                if (next == grid || TileIsOutOfBounds(next) ||
                    (shortFlank && PythSpacesAway(start, next) > shortFlankRadius) ||
                    ((!coverApproach || seekDetour) && !flank &&
                        RecentlyLeftExposedTile(soldier, next)) ||
                    (seekDetour && next == avoidDetourReturn))
                    continue;
                const auto edge = gubWorldMovementCosts[next][direction][0];
                if (edge < TRAVELCOST_DIRTROAD || edge > TRAVELCOST_DEBRIS ||
                    !NewOKDestination(soldier, next, TRUE, 0) ||
                    (limitRoaming && SpacesAway(roamingOrigin, next) > roamingRange))
                    continue;

                const int stepAP = ActionPointCost(soldier, next, direction, mode,
                    grid == start ? startingAnimation : mode);
                if (stepAP <= 0 || current.ap + stepAP > availableAP)
                    continue;

                // Taro: insert only tiles reachable within this turn's movement AP.
                Node& candidate = nodes[next];
                if (candidate.closed)
                    continue;

                if (coverApproach)
                {
                    const auto lane = visibility.ProjectileExposure(next, 0, movementStance);
                    // Taro: the emergency exit allows one extra exposed step only at the start.
                    const bool leavingStart = grid == start || (exposedExitSteps > 1 && current.parent == start);
                    const bool canLeaveExposure = leavingStart && startExposure.sampledContacts &&
                        startExposure.worstCTGT > maxCoverApproachCTGT && lane.sampledContacts &&
                        lane.worstCTGT <= startExposure.worstCTGT;
                    const bool exposed = lane.sampledContacts
                        ? lane.worstCTGT > maxCoverApproachCTGT
                        : visibility.CountVisible(next, 0, movementStance) > 0;
                    if (exposed && !canLeaveExposure)
                        continue;
                }

                const int visibleContacts = visibility.CountVisible(next, 0, movementStance);
                const bool visible = visibleContacts > 0;
                if (concealedClimb && visible)
                    continue;
                // Taro: charge exposure in the route score. An affordable firing
                // position can justify crossing more than two visible tiles.
                const int normalVisible = flank && visible ? visibility.CountVisible(next, 0, movementStance, false) : visibleContacts;
                const auto flankExposure = flank && normalVisible > 0
                    ? visibility.ProjectileExposure(next, 0, movementStance) : RouteProjectileExposure{};
                const bool protectedFlankStep = flankExposure.sampledContacts &&
                    flankExposure.worstCTGT <= maxCoverApproachCTGT;
                const int streak = normalVisible > 0 && !protectedFlankStep ? current.streak + 1 : 0;
                if ((flank || shortFlank) && streak > maxFlankExposureStreak)
                {
                    ++exposureLimited;
                    continue;
                }
                const int exposureCost = flank
                    ? AIPathExposureCost(max(1, streak), normalVisible) + 2 * max(0, visibleContacts - normalVisible)
                    : AIPathExposureCost(streak, visibleContacts);
                // Taro: for the direct approach, score the projectile lane along the route.
                const auto projectile = advanceThreat ? visibility.ProjectileExposure(next, 0, movementStance) :
                    RouteProjectileExposure{};
                const int routePenalty = advanceThreat
                    ? (projectile.sampledContacts ? projectile.worstCTGT / 10 : 10) + exposureCost / 4
                    : (preferProgress ? 0 : exposureCost);
                const int score = current.score + stepAP + routePenalty;
                if (score >= candidate.score)
                    continue;

                candidate = {score, grid, current.ap + stepAP, current.exposed + static_cast<int>(visible),
                    current.exposureCost + exposureCost, streak, max(current.longest, streak), false};
                pending.emplace(score, next);
            }
        }

        // Taro: separate a blocked/short search from stops rejected by the shot reserve.
        if (bestGrid == NOWHERE && flank && start == soldier->sGridNo)
            TraceAIDecision(soldier, "FLANK_SEARCH",
                "goal=%d progressStops=%d visibleStancesRejected=%d exposureEdgesRejected=%d excludedStop=%d",
                goal, forwardStops, visibleStops, exposureLimited, excludedStop);
        if (bestGrid == NOWHERE && (advanceThreat || respectRoaming))
            TraceAIDecision(soldier, "SAFE_SEARCH", "goal=%d budget=%d reachable=%u forwardStops=%d reserveRejected=%d roamingLimited=%d",
                goal, availableAP, static_cast<unsigned>(nodes.size()), forwardStops, reserveRejected,
                static_cast<int>(limitRoaming));
        for (INT32 grid = bestGrid; grid != NOWHERE; grid = nodes.at(grid).parent)
            best.tiles.push_back(grid);
        return best;
    }

    // Taro: chain affordable legs to the same goal without changing the live soldier.
    struct SafeRoute
    {
        std::vector<SafeLeg> legs;
        const char* status = "leg_limit";
    };

    SafeRoute CalculateSafeGroundRoute(SOLDIERTYPE* soldier, INT32 start, INT32 goal,
        RouteVisibilityContext& visibility, int firstTurnAP, int futureTurnAP, UINT16 startingAnimation,
        bool preferProgress, bool flank = false, INT32 excludedStop = NOWHERE)
    {
        constexpr unsigned maxLegs = 20;
        SafeRoute route;
        int incomingExposure = 0;
        std::vector<INT32> visited{start};
        for (unsigned index = 0; index < maxLegs && start != goal; ++index)
        {
            const int availableAP = index == 0 ? firstTurnAP : futureTurnAP;
            SafeLeg leg = FindSafeGroundLeg(soldier, start, goal, visibility, availableAP,
                startingAnimation, preferProgress, incomingExposure, nullptr, 0, false, flank,
                false, NOWHERE, 1, false, false, excludedStop);
            if (leg.tiles.empty())
            {
                route.status = "no_progress";
                return route;
            }

            excludedStop = flank ? start : NOWHERE;
            start = leg.tiles.front();
            if (flank && std::find(visited.begin(), visited.end(), start) != visited.end())
            {
                route.status = "repeated_stop";
                return route;
            }
            visited.push_back(start);
            incomingExposure = leg.endingExposure;
            startingAnimation = leg.endStance == ANIM_PRONE ? PRONE :
                (leg.endStance == ANIM_CROUCH ? CROUCHING : STANDING);
            route.legs.push_back(std::move(leg));
        }
        if (start == goal)
            route.status = "reached_goal";
        return route;
    }

    void TraceSafeGroundRoute(SOLDIERTYPE* soldier, const SafeRoute& route, const char* preference,
        INT32 goal, int firstTurnAP, int futureTurnAP)
    {
        int totalAP = 0;
        int exposedSteps = 0;
        int exposedStops = 0;
        int exposureCost = 0;
        int longestExposure = 0;
        INT32 stop = soldier->sGridNo;
        unsigned number = 0;
        int incomingExposure = 0;

        for (const SafeLeg& leg : route.legs)
        {
            const int budget = number == 0 ? firstTurnAP : futureTurnAP;
            ++number;
            const int legAP = leg.movementAP + leg.stanceAP;
            totalAP += legAP;
            exposedSteps += leg.exposedSteps;
            exposedStops += static_cast<int>(!leg.concealed);
            exposureCost += leg.exposureCost;
            longestExposure = max(longestExposure, leg.longestExposure);
            stop = leg.tiles.front();

            std::string tiles;
            for (auto tile = leg.tiles.rbegin(); tile != leg.tiles.rend(); ++tile)
            {
                if (!tiles.empty())
                    tiles += ',';
                tiles += std::to_string(*tile);
            }
            TraceAIDecision(soldier, "SAFE_ROUTE_LEG",
                "preference=%s leg=%u from=%d stop=%d budget=%d movementAP=%d stance=%d stanceAP=%d apLeft=%d concealed=%d exposedSteps=%d longestExposure=%d exposureIn=%d exposureOut=%d exposureCost=%d stopVisibleContacts=%d stopWorstCTGT=%d projectileSampled=%d tiles=%s",
                preference, number, leg.tiles.back(), stop, budget, leg.movementAP, leg.endStance,
                leg.stanceAP, budget - legAP, static_cast<int>(leg.concealed),
                leg.exposedSteps, leg.longestExposure, incomingExposure, leg.endingExposure, leg.exposureCost, leg.stopVisibleContacts,
                leg.stopProjectile.sampledContacts ? leg.stopProjectile.worstCTGT : -1,
                leg.stopProjectile.sampledContacts, tiles.c_str());
            incomingExposure = leg.endingExposure;
        }

        TraceAIDecision(soldier, "SAFE_ROUTE",
            "preference=%s status=%s goal=%d stop=%d legs=%u totalAP=%d exposedSteps=%d exposedStops=%d longestExposure=%d exposureCost=%d",
            preference, route.status, goal, stop, number, totalAP, exposedSteps, exposedStops, longestExposure, exposureCost);
    }

    // Taro: track arrival separately so a sighting or canceled move can discard the planned stop.
    struct SafeMovementStop
    {
        INT32 grid = NOWHERE;
        INT8 action = AI_ACTION_NONE;
        UINT8 stance = ANIM_STAND;
        bool endTurn = false;
        bool protectedCover = false;
        int shotAP = 0;
        bool faceThreat = false;
    };

    SafeMovementStop safeMovementStops[TOTAL_SOLDIERS];

    // Taro: a one-tile peek has a protected return tile and AP reserved for the way back.
    struct ContactPeek
    {
        INT32 exposed = NOWHERE;
        INT32 cover = NOWHERE;
        UINT8 coverStance = ANIM_STAND;
        unsigned turn = 0;
        int returnAP = 0;
        bool fired = false;
        INT32 threat = NOWHERE;
    };

    ContactPeek contactPeeks[TOTAL_SOLDIERS];

    // Taro: remember the exposed step that caused an advance to stage for the next turn.
    struct ContactPeekStage
    {
        INT32 cover = NOWHERE;
        INT32 exposed = NOWHERE;
        INT32 threat = NOWHERE;
        INT8 level = -1;
        unsigned turn = 0;
        int sectorX = 0;
        int sectorY = 0;
        int sectorZ = -1;
    };

    ContactPeekStage contactPeekStages[TOTAL_SOLDIERS];

    const char* PlanContactPeek(SOLDIERTYPE* soldier, RouteVisibilityContext& visibility,
        const RouteTraceThreat& threat, INT32 exposed, UINT8 direction, UINT16 mode, int cost, ContactPeek& peek)
    {
        const INT32 origin = soldier->sGridNo;
        const auto stance = gAnimControl[soldier->usAnimState].ubEndHeight;
        const auto projectile = visibility.ProjectileExposure(origin, 0, stance);
        if (!projectile.sampledContacts || projectile.worstCTGT > maxCoverApproachCTGT)
            return "return_tile_exposed";
        if (TileIsOutOfBounds(threat.grid) || PythSpacesAway(exposed, threat.grid) > 6)
            return "contact_out_of_peek_range";
        if (!soldier->inv[HANDPOS].exists() || Item[soldier->inv[HANDPOS].usItem].usItemClass != IC_GUN ||
            Weapon[soldier->inv[HANDPOS].usItem].NoSemiAuto || !AIGunAmmo(soldier))
            return "no_loaded_single_shot";
        if (mode == RUNNING && Water(exposed, 0))
            return "water";

        // Taro: a peek must open a sightline, even at point-blank range.
        const FLOAT peekHeight = mode == SWATTING ? CROUCHED_LOS_POS : STANDING_LOS_POS;
        if (!LocationToLocationLineOfSightTest(exposed, 0, threat.grid, threat.level, TRUE,
            MaxNormalDistanceVisible(), peekHeight, STANDING_LOS_POS))
            return "no_peek_sightline";

        const UINT8 reverse = gOppositeDirection[direction];
        const int returnAP = ActionPointCost(soldier, origin, reverse, RUNNING, STANDING) +
            GetAPsCrouch(soldier, TRUE) + GetAPsToLook(soldier);
        const int shotAP = MinAPsToAttack(soldier, threat.grid, ADDTURNCOST, 0, TRUE);
        if (cost <= 0 || shotAP <= 0 || cost + shotAP + returnAP > soldier->bActionPoints)
            return "insufficient_peek_ap";

        if (AIRecentlyFailedFiringPosition(soldier, exposed, threat.grid))
            return "recent_failed_firing_position";
        peek = {exposed, origin, stance, enemyMovementTurn, returnAP, false, threat.grid};
        return nullptr;
    }

    bool DispatchStagedContactPeek(SOLDIERTYPE* soldier, RouteVisibilityContext& visibility,
        const RouteTraceThreat& threat)
    {
        auto& stage = contactPeekStages[soldier->ubID.i];
        if (stage.cover != soldier->sGridNo || stage.threat != threat.grid || stage.level != threat.level ||
            enemyMovementTurn - stage.turn > 2 || stage.sectorX != gWorldSectorX ||
            stage.sectorY != gWorldSectorY || stage.sectorZ != gbWorldSectorZ)
            return false;

        UINT8 direction = 0;
        while (direction < NUM_WORLD_DIRECTIONS &&
            NewGridNo(stage.cover, DirectionInc(direction)) != stage.exposed)
            ++direction;

        const UINT16 previousMode = soldier->usUIMovementMode;
        const UINT16 mode = DetermineMovementMode(soldier, AI_ACTION_SEEK_OPPONENT);
        ContactPeek peek;
        const char* reason = "step_blocked";
        if (direction < NUM_WORLD_DIRECTIONS && NewOKDestination(soldier, stage.exposed, TRUE, 0))
        {
            const int moveAP = ActionPointCost(soldier, stage.exposed, direction, mode, soldier->usAnimState);
            reason = PlanContactPeek(soldier, visibility, threat, stage.exposed, direction, mode, moveAP, peek);
        }

        if (!reason)
        {
            const INT32 originalGoal = soldier->aiData.usActionData;
            auto& path = soldier->pathing;
            path.usPathingData[0] = direction;
            path.usPathDataSize = 1;
            path.usPathIndex = 0;
            path.bPathStored = FALSE;
            soldier->aiData.usActionData = peek.exposed;
            soldier->usUIMovementMode = mode;
            contactPeeks[soldier->ubID.i] = peek;
            if (soldier->EVENT_InternalGetNewSoldierPath(peek.exposed, mode, FALSE, FALSE, TRUE))
            {
                TraceAIDecision(soldier, "ADVANCE_EXPOSURE", "status=staged_peek cover=%d tile=%d returnAP=%d",
                    peek.cover, peek.exposed, peek.returnAP);
                RecordAdvanceLegResult(soldier, true);
                return true;
            }
            contactPeeks[soldier->ubID.i] = {};
            soldier->aiData.usActionData = originalGoal;
            soldier->usUIMovementMode = previousMode;
            reason = "movement_start_failed";
        }

        // Taro: replan immediately when the staged peek cannot produce a shot.
        TraceAIDecision(soldier, "ADVANCE_EXPOSURE", "status=staged_replan cover=%d tile=%d reason=%s",
            stage.cover, stage.exposed, reason);
        stage = {};
        return false;
    }

    // Taro: pair nearby soldiers who share the contact estimate. A pair persists
    // across rounds while its members remain able to support each other.
    SOLDIERTYPE* FindContactBuddy(SOLDIERTYPE* soldier, const RouteContact& contact)
    {
        constexpr int buddyRange = 12;
        const int id = soldier->ubID.i;
        auto& pair = buddyTeams[id];
        const auto sameSector = [](const BuddyTeam& entry)
        {
            return entry.sectorX == gWorldSectorX && entry.sectorY == gWorldSectorY &&
                entry.sectorZ == gbWorldSectorZ;
        };
        const auto eligible = [&](SOLDIERTYPE* buddy)
        {
            return buddy && buddy != soldier && buddy->bActive && buddy->bInSector &&
                buddy->bTeam == soldier->bTeam && buddy->bSide == soldier->bSide &&
                IS_MERC_BODY_TYPE(buddy) && !buddy->IsZombie() && !buddy->bCollapsed &&
                buddy->stats.bLife >= OKLIFE && buddy->pathing.bLevel == soldier->pathing.bLevel &&
                !TileIsOutOfBounds(buddy->sGridNo) && PythSpacesAway(soldier->sGridNo, buddy->sGridNo) <= buddyRange;
        };
        const auto sharesContact = [&](SOLDIERTYPE* buddy)
        {
            return Knowledge(buddy, contact.shooter->ubID) != NOT_HEARD_OR_SEEN &&
                KnownLocation(buddy, contact.shooter->ubID) == contact.grid &&
                KnownLevel(buddy, contact.shooter->ubID) == contact.level;
        };

        if (pair.partner >= 0)
        {
            auto& partner = buddyTeams[pair.partner];
            SOLDIERTYPE* buddy = MercPtrs[pair.partner];
            if (sameSector(pair) && partner.partner == id && eligible(buddy))
                return sharesContact(buddy) ? buddy : nullptr;
            if (partner.partner == id)
                partner = {};
            pair = {};
        }

        SOLDIERTYPE* nearest = nullptr;
        int distance = buddyRange + 1;
        for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
        {
            SOLDIERTYPE* buddy = MercSlots[slot];
            if (!eligible(buddy) || buddy->ubID.i >= TOTAL_SOLDIERS || !sharesContact(buddy))
                continue;
            const auto& existing = buddyTeams[buddy->ubID.i];
            if (existing.partner >= 0 && sameSector(existing))
            {
                const int other = existing.partner;
                SOLDIERTYPE* member = MercPtrs[other];
                if (buddyTeams[other].partner == buddy->ubID.i && member && member->bActive &&
                    member->bInSector && member->stats.bLife >= OKLIFE && !member->bCollapsed &&
                    PythSpacesAway(buddy->sGridNo, member->sGridNo) <= buddyRange)
                    continue;
            }
            const int separation = PythSpacesAway(soldier->sGridNo, buddy->sGridNo);
            if (separation < distance)
            {
                nearest = buddy;
                distance = separation;
            }
        }
        if (nearest)
        {
            const int buddyId = nearest->ubID.i;
            auto& other = buddyTeams[buddyId];
            if (other.partner >= 0 && buddyTeams[other.partner].partner == buddyId)
                buddyTeams[other.partner] = {};
            pair = {buddyId, gWorldSectorX, gWorldSectorY, gbWorldSectorZ};
            other = {id, gWorldSectorX, gWorldSectorY, gbWorldSectorZ};
            TraceAIDecision(soldier, "BUDDY_TEAM", "status=paired buddy=%d threat=%d", buddyId, contact.grid);
        }
        return nearest;
    }

    bool BuddyCanCover(SOLDIERTYPE* buddy, const RouteContact& contact)
    {
        const auto& shot = recentGunfire[buddy->ubID.i];
        if (shot.grid != contact.grid || shot.threat != buddy->sGridNo || shot.turn != enemyMovementTurn ||
            shot.sectorX != gWorldSectorX || shot.sectorY != gWorldSectorY || shot.sectorZ != gbWorldSectorZ ||
            PersonalKnowledge(buddy, contact.shooter->ubID) != SEEN_CURRENTLY ||
            contact.shooter->sGridNo != contact.grid || contact.shooter->pathing.bLevel != contact.level ||
            !AIGunAmmo(buddy) || PythSpacesAway(buddy->sGridNo, contact.grid) > AIGunRange(buddy) ||
            AISoldierToSoldierChanceToGetThrough(buddy, contact.shooter) <= 0)
            return false;

        const UINT8 stance = gAnimControl[buddy->usAnimState].ubEndHeight;
        const FLOAT height = stance == ANIM_PRONE ? PRONE_LOS_POS :
            (stance == ANIM_CROUCH ? CROUCHED_LOS_POS : STANDING_LOS_POS);
        return LocationToLocationLineOfSightTest(buddy->sGridNo, buddy->pathing.bLevel, contact.grid,
            contact.level, TRUE, MaxNormalDistanceVisible(), height, STANDING_LOS_POS) != 0;
    }

    bool DispatchSafeGroundLeg(SOLDIERTYPE* soldier)
    {
        const INT8 action = soldier->aiData.bAction;
        const bool cautiousSeek = action == AI_ACTION_SEEK_OPPONENT && soldier->aiData.bAlertStatus == STATUS_RED &&
            (soldier->aiData.fAIFlags & AI_CAUTIOUS);
        const bool blackAdvance = action == AI_ACTION_GET_CLOSER && soldier->aiData.bAlertStatus == STATUS_BLACK &&
            !(soldier->flags.uiStatusFlags & SOLDIER_BOXER);

        if (!gfTurnBasedAI || is_networked || soldier->bTeam != ENEMY_TEAM || !IS_MERC_BODY_TYPE(soldier) ||
            soldier->ubID.i >= TOTAL_SOLDIERS || soldier->pathing.bLevel != 0 ||
            soldier->ubQuoteActionID || !TileIsOutOfBounds(soldier->sAbsoluteFinalDestination) ||
            soldier->flags.fDelayedMovement || soldier->flags.fNoAPToFinishMove ||
            soldier->bCollapsed || soldier->bReverse || soldier->MercInWater() ||
            (soldier->aiData.bNextAction != AI_ACTION_NONE &&
                !(cautiousSeek && soldier->aiData.bNextAction == AI_ACTION_END_TURN) &&
                !(blackAdvance && soldier->aiData.bNextAction == AI_ACTION_FIRE_GUN)) ||
            (!blackAdvance && action != AI_ACTION_SEEK_OPPONENT && action != AI_ACTION_FLANK_LEFT && action != AI_ACTION_FLANK_RIGHT))
            return false;

        auto& visibility = GetRouteVisibility(soldier);
        if (visibility.contacts.empty())
            return false;

        const INT32 start = soldier->sGridNo;
        const INT32 selectedGoal = soldier->aiData.usActionData;
        RouteTraceThreat threat = routeTraceThreats[soldier->ubID.i];
        const bool flank = action == AI_ACTION_FLANK_LEFT || action == AI_ACTION_FLANK_RIGHT;
        auto& flankPlan = flankObjectives[soldier->ubID.i];
        const INT32 flankThreat = soldier->lastFlankSpot;
        const bool continuingFlank = flank && flankPlan.action == action &&
            flankPlan.destination.threat == flankThreat && flankPlan.destination.grid != start &&
            IsRecentCoverRecord(flankPlan.destination);
        const INT32 goal = continuingFlank ? flankPlan.destination.grid : selectedGoal;
        const INT32 excludedFlankStop = continuingFlank && flankPlan.stop == start ? flankPlan.origin : NOWHERE;
        const bool assignedAdvance = action == AI_ACTION_SEEK_OPPONENT && threat.advanceToContact;
        const bool advance = (assignedAdvance || cautiousSeek || blackAdvance) && !TileIsOutOfBounds(threat.grid) &&
            threat.level >= 0 && threat.level <= 1;
        // Taro: keep the stock cautious move when there is no valid contact estimate.
        if (cautiousSeek && !advance)
            return false;
        const INT32 advanceGoal = advance ? threat.grid : goal;
        if (assignedAdvance && DispatchStagedContactPeek(soldier, visibility, threat))
            return true;
        SOLDIERTYPE* buddy = nullptr;
        if (advance)
        {
            const auto contact = std::find_if(visibility.contacts.begin(), visibility.contacts.end(),
                [&threat](const RouteContact& entry)
                {
                    return entry.shooter && entry.grid == threat.grid && entry.level == threat.level;
                });
            if (contact != visibility.contacts.end())
                buddy = FindContactBuddy(soldier, *contact);
            if (buddy && buddyTeams[soldier->ubID.i].lastBound != enemyMovementTurn)
                threat.buddySupported = BuddyCanCover(buddy, *contact);
        }
        if (blackAdvance && !threat.buddySupported)
            return false;
        const bool protectedSeek = action == AI_ACTION_SEEK_OPPONENT && threat.protectedSeek;
        const int availableAP = soldier->bActionPoints;
        // Taro: keep enough AP for a basic attack and a crouch after contact.
        const int reserveAP = advance ? MinAPsToAttack(soldier, threat.grid, ADDTURNCOST, 0, TRUE) +
            GetAPsCrouch(soldier, TRUE) : 0;
        const UINT16 startingAnimation = soldier->usAnimState;
        const UINT16 previousMode = soldier->usUIMovementMode;
        soldier->usUIMovementMode = DetermineMovementMode(soldier, action);
        // Taro: estimate future turns from the soldier's current full-turn AP budget.
        const int futureAP = soldier->bInitialActionPoints > 0 ? soldier->bInitialActionPoints : availableAP;
        SafeRoute concealed;
        AdvanceOwner* advanceOwner = nullptr;
        INT32 laneAlly = NOWHERE;
        if (assignedAdvance)
        {
            const int id = soldier->ubID.i;
            for (auto& assignment : advanceAssignments)
            {
                const auto owner = std::find_if(assignment.owners.begin(), assignment.owners.end(),
                    [id](const AdvanceOwner& entry) { return entry.id == id; });
                if (owner != assignment.owners.end())
                {
                    advanceOwner = &*owner;
                    break;
                }
            }
        }
        if (advanceOwner && !advanceOwner->shiftedLane && !soldier->aiData.bUnderFire)
            laneAlly = FindAdvanceLaneAlly(soldier, threat.grid);

        bool shortFlank = false;
        if (advance || protectedSeek)
        {
            SafeLeg leg = FindSafeGroundLeg(soldier, start, advanceGoal, visibility,
                availableAP, startingAnimation, false, 0, advance ? &threat : nullptr, reserveAP,
                protectedSeek || (cautiousSeek && !assignedAdvance));
            // Taro: preserve an immediate firing opportunity. Otherwise, try to
            // get out of the lead soldier's lane while continuing toward contact.
            if (!TileIsOutOfBounds(laneAlly) && leg.attackReserveAP == 0)
            {
                SafeLeg lateral = FindSafeGroundLeg(soldier, start, threat.grid, visibility, availableAP,
                    startingAnimation, false, 0, &threat, reserveAP, false, false, false, laneAlly);
                if (!lateral.tiles.empty())
                {
                    shortFlank = true;
                    leg = std::move(lateral);
                }
            }
            if (!leg.tiles.empty())
                concealed.legs.push_back(std::move(leg));
        }
        else
        {
            concealed = CalculateSafeGroundRoute(soldier, start, goal, visibility,
                availableAP, futureAP, startingAnimation, false, flank, excludedFlankStop);
        }
        // Taro: before a new flank in contact, try falling back out of normal
        // sight into projectile cover while preserving the flank objective.
        bool breakaway = false;
        if (flank && !continuingFlank && soldier->aiData.bAlertStatus == STATUS_BLACK &&
            !TileIsOutOfBounds(flankThreat))
        {
            SafeLeg retreat = FindSafeGroundLeg(soldier, start, goal, visibility,
                availableAP, startingAnimation, false, 0, nullptr, 0, false, true,
                false, NOWHERE, 1, false, false, NOWHERE, false, flankThreat);
            if (!retreat.tiles.empty())
            {
                breakaway = true;
                concealed.legs.clear();
                concealed.status = "breakaway";
                concealed.legs.push_back(std::move(retreat));
                TraceAIDecision(soldier, "FLANK_EXPOSURE", "status=breakaway goal=%d stop=%d threat=%d",
                    goal, concealed.legs.front().tiles.front(), flankThreat);
            }
        }
        // Taro: try connecting to the flank waypoint, then allow a few safe
        // staging legs to get around geometry outside the current AP budget.
        constexpr unsigned maxUnconnectedFlankLegs = 3;
        const unsigned unconnectedLegs = continuingFlank ? flankPlan.unconnectedLegs : 0;
        bool alternateFlank = false;
        if (flank && concealed.legs.empty())
        {
            SafeLeg detour = FindSafeGroundLeg(soldier, start, goal, visibility,
                availableAP, startingAnimation, false, 0, nullptr, 0, false, true,
                false, NOWHERE, 1, false, false, excludedFlankStop, true);
            if (!detour.tiles.empty())
            {
                const UINT16 arrival = detour.endStance == ANIM_PRONE ? PRONE :
                    (detour.endStance == ANIM_CROUCH ? CROUCHING : STANDING);
                SafeRoute onward = CalculateSafeGroundRoute(soldier, detour.tiles.front(), goal,
                    visibility, futureAP, futureAP, arrival, false, true, start);
                if (detour.tiles.front() == goal ||
                    (!onward.legs.empty() && onward.legs.back().tiles.front() == goal))
                {
                    concealed = std::move(onward);
                    concealed.legs.insert(concealed.legs.begin(), std::move(detour));
                    TraceAIDecision(soldier, "FLANK_EXPOSURE", "status=connected_detour goal=%d stop=%d",
                        goal, concealed.legs.front().tiles.front());
                }
            }
            if (concealed.legs.empty() && unconnectedLegs < maxUnconnectedFlankLegs &&
                !TileIsOutOfBounds(flankThreat) && flankThreat != goal)
            {
                SafeLeg alternate = FindSafeGroundLeg(soldier, start, flankThreat, visibility,
                    availableAP, startingAnimation, false, 0, nullptr, 0, false, true,
                    false, NOWHERE, 1, false, false, excludedFlankStop);
                if (!alternate.tiles.empty() &&
                    PythSpacesAway(alternate.tiles.front(), flankThreat) < PythSpacesAway(start, flankThreat))
                {
                    alternateFlank = true;
                    concealed.status = "flank_staging";
                    concealed.legs.push_back(std::move(alternate));
                }
            }
            if (concealed.legs.empty() && unconnectedLegs < maxUnconnectedFlankLegs &&
                !detour.tiles.empty())
            {
                alternateFlank = true;
                concealed.status = "flank_staging";
                concealed.legs.push_back(std::move(detour));
            }
        }

        // Taro: compare running with the selected cautious mode. When detected or
        // under fire, use it to leave exposure if the landing spot and route are safe.
        const UINT16 plannedMode = soldier->usUIMovementMode;
        const auto currentStance = gAnimControl[startingAnimation].ubEndHeight;
        const bool exposedStart = visibility.CountVisible(start, 0, currentStance) > 0 || soldier->aiData.bUnderFire;
        const bool concealedStart = visibility.CountVisible(start, 0, ANIM_STAND) == 0;
        const SafeLeg* cautious = concealed.legs.empty() ? nullptr : &concealed.legs.front();
        const bool concealedStaging = !exposedStart && concealedStart && cautious &&
            !cautious->contactView && cautious->exposedSteps == 0 && cautious->concealed;
        // Taro: preserve the ready-walk selected for a deliberate standing approach.
        const bool readyWalk = plannedMode == WALKING && AIUsesStandingCombatMovement(soldier, action);
        if (!alternateFlank && !breakaway && !readyWalk && (plannedMode == WALKING || plannedMode == SWATTING) && (exposedStart || concealedStaging))
        {
            const INT32 stagingGoal = alternateFlank ? flankThreat : shortFlank ? threat.grid : advanceGoal;
            soldier->usUIMovementMode = RUNNING;
            SafeLeg running = FindSafeGroundLeg(soldier, start, stagingGoal, visibility,
                availableAP, startingAnimation, false, 0, advance ? &threat : nullptr,
                reserveAP, protectedSeek, flank, false, shortFlank ? laneAlly : NOWHERE,
                1, false, false, excludedFlankStop);
            bool useRunning = false;
            if (!running.tiles.empty())
            {
                const auto stop = running.tiles.front();
                const bool protectedStop = running.stopProjectile.sampledContacts &&
                    running.stopProjectile.worstCTGT <= maxCoverApproachCTGT;
                const bool betterProgress = !cautious ||
                    PythSpacesAway(stop, stagingGoal) < PythSpacesAway(cautious->tiles.front(), stagingGoal);
                const bool cheaperSameStop = cautious && stop == cautious->tiles.front() &&
                    running.movementAP + running.stanceAP < cautious->movementAP + cautious->stanceAP;
                const bool comparableCover = !cautious || !cautious->stopProjectile.sampledContacts ||
                    (running.stopProjectile.sampledContacts &&
                        running.stopProjectile.worstCTGT <= cautious->stopProjectile.worstCTGT);
                const bool safeEscape = exposedStart && (running.concealed || protectedStop) &&
                    running.exposedSteps <= maxFlankExposureStreak &&
                    (!cautious || running.exposedSteps <= cautious->exposedSteps);
                const bool safeStaging = concealedStaging && running.concealed && running.exposedSteps == 0;
                // Taro: keep an affordable firing position ahead of a staging move.
                useRunning = (!advance || !cautious || cautious->attackReserveAP == 0) &&
                    (betterProgress || cheaperSameStop) && comparableCover &&
                    !running.contactView && (safeEscape || safeStaging);
            }
            if (useRunning)
            {
                TraceAIDecision(soldier, "SAFE_MOVE_MODE",
                    "mode=run reason=%s goal=%d stop=%d previousMode=%u movementAP=%d exposedSteps=%d",
                    exposedStart ? "leave_exposure" : "concealed_staging", stagingGoal, running.tiles.front(),
                    static_cast<unsigned>(plannedMode), running.movementAP, running.exposedSteps);
                concealed.legs.clear();
                concealed.status = "running_first_leg";
                concealed.legs.push_back(std::move(running));
            }
            else
            {
                soldier->usUIMovementMode = plannedMode;
            }
        }

        // Taro: a crouch-walk may avoid a sighting on the way to the same useful stop.
        if (!alternateFlank && !breakaway && soldier->usUIMovementMode == RUNNING && !concealed.legs.empty() &&
            WithinPossibleContactView(visibility, start) &&
            (concealed.legs.front().exposedSteps > 0 || RouteProjectileCost(visibility, concealed.legs.front()) > 0))
        {
            const INT32 stagingGoal = alternateFlank ? flankThreat : shortFlank ? threat.grid : advanceGoal;
            const SafeLeg& standing = concealed.legs.front();
            soldier->usUIMovementMode = SWATTING;
            SafeLeg crouched = FindSafeGroundLeg(soldier, start, stagingGoal, visibility,
                availableAP, startingAnimation, false, 0, advance ? &threat : nullptr,
                reserveAP, protectedSeek, flank, false, shortFlank ? laneAlly : NOWHERE,
                1, false, false, excludedFlankStop);
            if (CrouchWalkReducesExposure(visibility, crouched, standing) &&
                PythSpacesAway(crouched.tiles.front(), stagingGoal) <= PythSpacesAway(standing.tiles.front(), stagingGoal) &&
                (!standing.contactView || crouched.contactView) && (!standing.concealed || crouched.concealed) &&
                (!standing.stopProjectile.sampledContacts || (crouched.stopProjectile.sampledContacts &&
                    crouched.stopProjectile.worstCTGT <= standing.stopProjectile.worstCTGT)))
            {
                TraceAIDecision(soldier, "SAFE_MOVE_MODE",
                    "mode=crouch_walk goal=%d stop=%d movementAP=%d visibleRunSteps=%d visibleCrouchSteps=%d",
                    stagingGoal, crouched.tiles.front(), crouched.movementAP, standing.exposedSteps, crouched.exposedSteps);
                concealed.legs.clear();
                concealed.status = "crouched_first_leg";
                concealed.legs.push_back(std::move(crouched));
            }
            else
            {
                soldier->usUIMovementMode = RUNNING;
            }
        }

        if (!advance && AITraceDecisionId(soldier->ubID.i))
        {
            TraceSafeGroundRoute(soldier, concealed, "concealment", goal, availableAP, futureAP);
            const SafeRoute progress = CalculateSafeGroundRoute(soldier, start, goal, visibility,
                availableAP, futureAP, startingAnimation, true);
            TraceSafeGroundRoute(soldier, progress, "progress", goal, availableAP, futureAP);
        }

        // Taro: hold if there is no affordable advance or staging leg.
        const auto holdMove = [&](const char* reason)
        {
            TraceAIDecision(soldier, advance ? "ADVANCE_CONTACT" : (flank ? "FLANK_EXPOSURE" : "PROTECTED_SEEK"),
                "status=hold goal=%d potentialShotReserveAP=%d reason=%s", goal, reserveAP, reason);
            if (advance)
                RecordAdvanceLegResult(soldier, false);
            // Taro: a full turn without any safe flank leg should release the flank
            // so the next decision can pick another approach.
            if (flank && availableAP >= futureAP && concealed.legs.empty())
            {
                soldier->numFlanks = MAX_FLANKS_RED;
                flankPlan = {};
                TraceAIDecision(soldier, "FLANK_EXPOSURE", "status=abandoned goal=%d reason=no_safe_full_turn_leg", goal);
            }
            ActionDone(soldier);
            EndAIGuysTurn(soldier);
            return true;
        };

        if (concealed.legs.empty() || concealed.legs.front().tiles.size() < 2 ||
            concealed.legs.front().tiles.size() > MAX_PATH_LIST_SIZE + 1)
        {
            soldier->usUIMovementMode = previousMode;
            if (advance)
            {
                TraceAIDecision(soldier, "ADVANCE_EXPOSURE", "status=check_staging_or_peek goal=%d", goal);
                return false;
            }
            if (protectedSeek || flank)
                return holdMove("no_affordable_leg");
            TraceAIDecision(soldier, "SAFE_LEG", "status=fallback_no_usable_leg goal=%d", goal);
            return false;
        }

        const SafeLeg& leg = concealed.legs.front();
        TraceAIDecision(soldier, "SAFE_LEG",
            "goal=%d stop=%d goalProgress=%d movementAP=%d stance=%d stanceAP=%d apLeft=%d concealed=%d exposedSteps=%d longestExposure=%d stopWorstCTGT=%d projectileSampled=%d",
            goal, leg.tiles.front(), PythSpacesAway(leg.tiles.back(), goal) - PythSpacesAway(leg.tiles.front(), goal),
            leg.movementAP, leg.endStance, leg.stanceAP,
            availableAP - leg.movementAP - leg.stanceAP, static_cast<int>(leg.concealed),
            leg.exposedSteps, leg.longestExposure,
            leg.stopProjectile.sampledContacts ? leg.stopProjectile.worstCTGT : -1,
            leg.stopProjectile.sampledContacts);
        // Taro: submit the actual tile sequence through the normal movement initializer.
        UINT16 directions[MAX_PATH_LIST_SIZE];
        UINT16 count = 0;
        auto tile = leg.tiles.rbegin();
        INT32 previous = *tile++;
        for (; tile != leg.tiles.rend(); ++tile)
        {
            UINT8 direction = 0;
            while (direction < NUM_WORLD_DIRECTIONS &&
                NewGridNo(previous, DirectionInc(direction)) != *tile)
                ++direction;
            if (direction == NUM_WORLD_DIRECTIONS || !NewOKDestination(soldier, *tile, TRUE, 0))
            {
                soldier->usUIMovementMode = previousMode;
                if (advance || protectedSeek || flank)
                    return holdMove("invalid_step");
                TraceAIDecision(soldier, "SAFE_LEG", "status=fallback_invalid_step goal=%d tile=%d", goal, *tile);
                return false;
            }
            directions[count++] = direction;
            previous = *tile;
        }

        const INT32 stop = leg.tiles.front();
        auto& path = soldier->pathing;
        std::memcpy(path.usPathingData, directions, count * sizeof(directions[0]));
        path.usPathIndex = 0;
        path.usPathDataSize = count;
        path.bPathStored = FALSE;
        soldier->aiData.usActionData = stop;
        const INT8 queuedAction = soldier->aiData.bNextAction;
        if ((advance && queuedAction == AI_ACTION_END_TURN) ||
            (blackAdvance && queuedAction == AI_ACTION_FIRE_GUN))
            soldier->aiData.bNextAction = AI_ACTION_NONE;
        if (!soldier->EVENT_InternalGetNewSoldierPath(stop, soldier->usUIMovementMode, FALSE, FALSE, TRUE))
        {
            soldier->aiData.bNextAction = queuedAction;
            soldier->aiData.usActionData = goal;
            soldier->usUIMovementMode = previousMode;
            path.usPathDataSize = path.usPathIndex = 0;
            if (!blackAdvance && (advance || protectedSeek || flank))
                return holdMove("movement_start_failed");
            TraceAIDecision(soldier, "SAFE_LEG", "status=fallback_start_failed goal=%d stop=%d", goal, stop);
            return false;
        }

        // Taro: with a sightline, let the next combat decision use the reserved AP.
        const bool endTurn = advance ? leg.attackReserveAP == 0 : protectedSeek || breakaway || alternateFlank || stop != goal;
        if (flank)
        {
            if (stop == goal)
                flankPlan = {};
            else
                flankPlan = {{goal, enemyMovementTurn, gWorldSectorX, gWorldSectorY, gbWorldSectorZ, flankThreat},
                    start, stop, action, unconnectedLegs + static_cast<unsigned>(alternateFlank)};
        }
        if (alternateFlank)
            TraceAIDecision(soldier, "FLANK_EXPOSURE", "status=staging_kept_goal goal=%d stop=%d stagingLegs=%u",
                goal, stop, unconnectedLegs + 1);
        safeMovementStops[soldier->ubID.i] = {stop, action, static_cast<UINT8>(leg.endStance), endTurn};
        if (advance)
        {
            // Taro: use spare AP for facing and weapon readiness after settling into cover.
            if (endTurn && leg.contactView && leg.stopProjectile.sampledContacts &&
                leg.stopProjectile.worstCTGT <= maxCoverApproachCTGT)
            {
                contactPreparations[soldier->ubID.i] = {{stop, enemyMovementTurn,
                    gWorldSectorX, gWorldSectorY, gbWorldSectorZ, threat.grid}};
                TraceAIDecision(soldier, "ADVANCE_CONTACT", "status=prepare_at_stop threat=%d stop=%d",
                    threat.grid, stop);
            }
            if (shortFlank)
            {
                advanceOwner->shiftedLane = true;
                TraceAIDecision(soldier, "ADVANCE_SHORT_FLANK",
                    "threat=%d allyGrid=%d stop=%d displacement=%d radius=%d",
                    threat.grid, laneAlly, stop, PythSpacesAway(start, stop), shortFlankRadius);
            }
            if (threat.buddySupported && buddy)
            {
                buddyTeams[soldier->ubID.i].lastBound = enemyMovementTurn;
                TraceAIDecision(soldier, "BUDDY_TEAM",
                    "status=bound buddy=%u threat=%d stop=%d baseReserveAP=%d keptReserveAP=%d",
                    static_cast<unsigned>(buddy->ubID.i), threat.grid, stop, reserveAP, leg.attackReserveAP);
            }
            RecordAdvanceLegResult(soldier, true);
            TraceAIDecision(soldier, "ADVANCE_CONTACT",
                "status=applied threat=%d stop=%d contactView=%d reserveAP=%d plannedAPLeft=%d endTurn=%d crowding=%d exposedSteps=%d",
                threat.grid, stop, static_cast<int>(leg.contactView), leg.attackReserveAP,
                availableAP - leg.movementAP - leg.stanceAP, static_cast<int>(endTurn), leg.crowdingCost, leg.exposedSteps);
        }
        TraceAIDecision(soldier, "SAFE_LEG", "status=applied goal=%d stop=%d steps=%u stance=%d endTurn=%d",
            goal, stop, static_cast<unsigned>(count), leg.endStance, static_cast<int>(endTurn));
        int step = 0;
        for (auto planned = leg.tiles.rbegin(); planned != leg.tiles.rend(); ++planned)
            TraceAIDecision(soldier, "SAFE_LEG_TILE", "step=%d tile=%d", step++, *planned);
        return true;
    }

    bool StartProtectedCoverPath(SOLDIERTYPE* soldier, const SafeMovementStop& stop, const SafeLeg& leg);

    // Taro: a rejected direct approach is one route, not proof that the soldier is trapped.
    bool DispatchCautiousDetour(SOLDIERTYPE* soldier, RouteVisibilityContext& visibility, INT32 threat)
    {
        if (TileIsOutOfBounds(threat))
            return false;

        const auto mode = soldier->usUIMovementMode;
        const INT32 origin = soldier->sGridNo;
        soldier->usUIMovementMode = SWATTING;
        const auto leg = FindSafeGroundLeg(soldier, origin, threat, visibility, soldier->bActionPoints,
            soldier->usAnimState, false, 0, nullptr, 0, true, false, true, NOWHERE, 1, false, true);
        soldier->usUIMovementMode = mode;
        if (leg.tiles.size() < 2)
            return false;

        const INT32 goal = soldier->aiData.usActionData;
        const INT32 destination = leg.tiles.front();
        const SafeMovementStop stop{destination, AI_ACTION_SEEK_OPPONENT, static_cast<UINT8>(leg.endStance), true};
        // Replace the stock queued end turn so the reserved stance can be applied first.
        const INT8 previousNext = soldier->aiData.bNextAction;
        soldier->aiData.bNextAction = AI_ACTION_NONE;
        soldier->aiData.usActionData = destination;
        safeMovementStops[soldier->ubID.i] = stop;
        if (!StartProtectedCoverPath(soldier, stop, leg))
        {
            safeMovementStops[soldier->ubID.i] = {};
            soldier->aiData.usActionData = goal;
            soldier->aiData.bNextAction = previousNext;
            soldier->usUIMovementMode = mode;
            return false;
        }

        recentCautiousDetours[soldier->ubID.i] = {origin, enemyMovementTurn, gWorldSectorX, gWorldSectorY, gbWorldSectorZ};
        TraceAIDecision(soldier, "CAUTIOUS_SEEK",
            "status=detour rejectedGoal=%d stop=%d threat=%d movementAP=%d exposedSteps=%d",
            goal, destination, threat, leg.movementAP, leg.exposedSteps);
        return true;
    }

    // Taro: if the engine route needs more than this turn's AP, stop at its best affordable prefix.
    bool DispatchBudgetedFallback(SOLDIERTYPE* soldier)
    {
        const auto action = soldier->aiData.bAction;
        if (!gfTurnBasedAI || is_networked || soldier->bTeam != ENEMY_TEAM ||
            soldier->aiData.bAlertStatus != STATUS_RED || !IS_MERC_BODY_TYPE(soldier) ||
            soldier->ubID.i >= TOTAL_SOLDIERS || soldier->pathing.bLevel != 0 ||
            soldier->bCollapsed || soldier->bReverse || soldier->MercInWater() ||
            soldier->flags.fDelayedMovement || soldier->flags.fNoAPToFinishMove ||
            soldier->ubQuoteActionID || !TileIsOutOfBounds(soldier->sAbsoluteFinalDestination) ||
            (soldier->aiData.bNextAction != AI_ACTION_NONE && soldier->aiData.bNextAction != AI_ACTION_END_TURN) ||
            (action != AI_ACTION_SEEK_OPPONENT && action != AI_ACTION_FLANK_LEFT && action != AI_ACTION_FLANK_RIGHT))
            return false;

        const INT32 goal = soldier->aiData.usActionData;
        const auto previousMode = soldier->usUIMovementMode;
        const auto mode = DetermineMovementMode(soldier, action);
        soldier->usUIMovementMode = mode;
        auto& path = soldier->pathing;
        path.bPathStored = FALSE;
        {
            const ScopedAIPathExposure exposure(soldier, action);
            if (!LegalNPCDestination(soldier, goal, ENSURE_PATH, WATEROK, 0))
            {
                soldier->usUIMovementMode = previousMode;
                return false;
            }
        }

        auto& visibility = GetRouteVisibility(soldier);
        const auto stance = gAnimControl[mode].ubHeight;
        INT32 grid = soldier->sGridNo;
        INT32 stop = grid;
        unsigned bestLength = 0;
        int cost = 0;
        int stopCost = 0;
        int bestProtection = 3;
        const auto startProjectile = visibility.ProjectileExposure(grid, 0, gAnimControl[soldier->usAnimState].ubEndHeight);
        if ((startProjectile.sampledContacts > 0 && startProjectile.worstCTGT == 0) ||
            (!visibility.contacts.empty() && !visibility.CountVisible(grid, 0, gAnimControl[soldier->usAnimState].ubEndHeight)))
            bestProtection = 1;

        const bool flank = action == AI_ACTION_FLANK_LEFT || action == AI_ACTION_FLANK_RIGHT;
        const auto& threat = routeTraceThreats[soldier->ubID.i];
        const bool advance = action == AI_ACTION_SEEK_OPPONENT && threat.advanceToContact;
        // Taro: the cautious Seek fallback must stage too, even without an advance assignment.
        const bool cautiousSeek = action == AI_ACTION_SEEK_OPPONENT &&
            (soldier->aiData.fAIFlags & AI_CAUTIOUS) && !visibility.contacts.empty() &&
            (bestProtection <= 1 || (startProjectile.sampledContacts &&
                startProjectile.worstCTGT <= maxCoverApproachCTGT));
        ContactPeek peek;
        ContactPeekStage stagingPoint;
        // Taro: the stock path can traverse doors and other special transitions.
        // Check it for an affordable shot before falling back to staging.
        const bool seekShot = (advance || cautiousSeek) && !TileIsOutOfBounds(threat.grid) &&
            threat.level >= 0 && threat.level <= 1 && AIGunAmmo(soldier);
        const int shotRange = seekShot ? AIGunRange(soldier) : 0;
        const int shotAP = shotRange > 0 ? MinAPsToAttack(soldier, threat.grid, ADDTURNCOST, 0, TRUE) : 0;
        const FLOAT firingHeight = stance == ANIM_PRONE ? PRONE_LOS_POS :
            (stance == ANIM_CROUCH ? CROUCHED_LOS_POS : STANDING_LOS_POS);
        bool crossedExposure = false;
        bool stopToFire = false;
        int exposureStreak = 0;
        const unsigned startIndex = path.usPathIndex;
        for (unsigned i = startIndex; i < path.usPathDataSize && i < MAX_PATH_LIST_SIZE; ++i)
        {
            const auto direction = path.usPathingData[i];
            if (direction >= NUM_WORLD_DIRECTIONS)
                break;
            const INT32 next = NewGridNo(grid, DirectionInc(static_cast<UINT8>(direction)));
            if (next == grid || TileIsOutOfBounds(next))
                break;
            cost += ActionPointCost(soldier, next, static_cast<UINT8>(direction), mode,
                i == startIndex ? soldier->usAnimState : mode);
            if (cost > soldier->bActionPoints)
                break;
            grid = next;
            if (action == AI_ACTION_SEEK_OPPONENT)
            {
                // Taro: only apply the recent cover-exit check to this path.
                if (RecentlyLeftExposedTile(soldier, grid))
                {
                    if (shotAP > 0 && !soldier->aiData.bUnderFire)
                    {
                        crossedExposure = true;
                    }
                    else
                    {
                        TraceAIDecision(soldier, "FALLBACK_LEG", "status=limited reason=recent_cover_exit tile=%d", grid);
                        break;
                    }
                }
            }
            if (flank)
            {
                exposureStreak = visibility.CountVisible(grid, 0, stance) ? exposureStreak + 1 : 0;
                if (exposureStreak > maxFlankExposureStreak)
                    break;
            }
            // Special transitions may pass through a tile where the soldier cannot stop.
            if (!NewOKDestination(soldier, grid, TRUE, 0))
                continue;

            if (shotAP > 0 && cost + shotAP <= soldier->bActionPoints &&
                PythSpacesAway(grid, threat.grid) <= shotRange &&
                LocationToLocationLineOfSightTest(grid, 0, threat.grid, threat.level, TRUE,
                    MaxNormalDistanceVisible(), firingHeight, STANDING_LOS_POS))
            {
                stop = grid;
                stopCost = cost;
                bestLength = i - startIndex + 1;
                stopToFire = true;
                peek = {};
                stagingPoint = {};
                break;
            }
            if (crossedExposure)
                continue;

            const auto projectile = visibility.ProjectileExposure(grid, 0, stance);
            const bool concealed = !visibility.contacts.empty() && !visibility.CountVisible(grid, 0, stance);
            const int protection = projectile.sampledContacts && projectile.worstCTGT == 0 ? 0 : (concealed ? 1 : 2);
            if ((advance || cautiousSeek) && !concealed &&
                (!projectile.sampledContacts || projectile.worstCTGT > maxCoverApproachCTGT))
            {
                // Taro: stage immediately before the exposed step, then try it with a fresh AP budget.
                if (advance && i == startIndex && bestProtection <= 1 &&
                    !PlanContactPeek(soldier, visibility, threat, grid, static_cast<UINT8>(direction), mode, cost, peek))
                {
                    stop = grid;
                    stopCost = cost;
                    bestLength = 1;
                }
                else if (advance && bestLength > 0 &&
                    NewGridNo(stop, DirectionInc(static_cast<UINT8>(direction))) == grid)
                {
                    stagingPoint = {stop, grid, threat.grid, threat.level, enemyMovementTurn,
                        gWorldSectorX, gWorldSectorY, gbWorldSectorZ};
                }
                TraceAIDecision(soldier, advance ? "ADVANCE_EXPOSURE" : "CAUTIOUS_SEEK",
                    "tile=%d staging=%d peek=%d returnAP=%d remembered=%d",
                    grid, stop, static_cast<int>(peek.returnAP > 0), peek.returnAP,
                    static_cast<int>(stagingPoint.cover != NOWHERE));
                if (shotAP <= 0)
                    break;
                crossedExposure = true;
                continue;
            }
            if (grid == goal || protection <= bestProtection)
            {
                stop = grid;
                stopCost = cost;
                bestLength = i - startIndex + 1;
                bestProtection = protection;
            }
            if (grid == goal)
                break;
        }

        if (bestLength > 0)
        {
            std::memmove(path.usPathingData, path.usPathingData + startIndex, bestLength * sizeof(path.usPathingData[0]));
            path.usPathIndex = 0;
            path.usPathDataSize = static_cast<UINT16>(bestLength);
            soldier->aiData.usActionData = stop;
            if (peek.returnAP > 0)
                contactPeeks[soldier->ubID.i] = peek;
            if (soldier->EVENT_InternalGetNewSoldierPath(stop, mode, FALSE, FALSE, TRUE))
            {
                const bool shortened = stop != goal;
                const bool staging = advance && !stopToFire && peek.returnAP == 0 && shortened;
                if (stopToFire)
                {
                    if (soldier->aiData.bNextAction == AI_ACTION_END_TURN)
                        soldier->aiData.bNextAction = AI_ACTION_NONE;
                    TraceAIDecision(soldier, "ADVANCE_CONTACT",
                        "status=door_or_stock_path_shot threat=%d stop=%d movementAP=%d shotAP=%d",
                        threat.grid, stop, stopCost, shotAP);
                }
                safeMovementStops[soldier->ubID.i] = {stop, action,
                    static_cast<UINT8>(staging && stance == ANIM_STAND &&
                        soldier->bActionPoints >= GetAPsCrouch(soldier, TRUE) + stopCost ? ANIM_CROUCH : stance),
                    shortened && !stopToFire && peek.returnAP == 0};
                if (advance)
                {
                    if (stagingPoint.cover != NOWHERE)
                        contactPeekStages[soldier->ubID.i] = stagingPoint;
                    RecordAdvanceLegResult(soldier, true);
                }
                TraceAIDecision(soldier, "FALLBACK_LEG", "status=applied goal=%d stop=%d movementAP=%d protection=%d shortened=%d",
                    goal, stop, stopCost, bestProtection, static_cast<int>(shortened));
                return true;
            }
        }

        if (bestLength == 0 && cautiousSeek &&
            DispatchCautiousDetour(soldier, visibility, threat.grid))
            return true;

        if (peek.returnAP > 0)
            contactPeeks[soldier->ubID.i] = {};
        soldier->aiData.usActionData = goal;
        soldier->usUIMovementMode = previousMode;
        if (soldier->aiData.bNextAction == AI_ACTION_END_TURN)
            soldier->aiData.bNextAction = AI_ACTION_NONE;
        TraceAIDecision(soldier, "FALLBACK_LEG", "status=hold goal=%d reason=%s",
            goal, bestLength ? "movement_start_failed" : "no_affordable_protected_prefix");
        if (advance)
            RecordAdvanceLegResult(soldier, false);
        ActionDone(soldier);
        EndAIGuysTurn(soldier);
        return true;
    }

    // Taro: read the movement path already prepared by NewDest without replanning.
    void TraceAIRouteVisibility(SOLDIERTYPE* soldier, int startingAP, UINT16 startingAnimation, const char* routeKind)
    {
        const unsigned id = soldier->ubID.i;
        if (!AITraceDecisionId(id))
            return;

        const INT8 action = soldier->aiData.bAction;
        if (action != AI_ACTION_SEEK_OPPONENT && action != AI_ACTION_FLANK_LEFT && action != AI_ACTION_FLANK_RIGHT)
            return;

        auto& visibility = GetRouteVisibility(soldier);
        if (visibility.contacts.empty())
        {
            TraceAIDecision(soldier, "ROUTE_VIS", "status=no_disturbance action=%d", action);
            return;
        }

        // Taro: log the complete snapshot once, with the per-tile count on ROUTE_VIS.
        for (const RouteContact& contact : visibility.contacts)
            TraceAIDecision(soldier, "ROUTE_CONTACT", "target=%d threatGrid=%d threatLevel=%d knowledge=%d",
                contact.id, contact.grid, contact.level, contact.knowledge);

        RouteTraceThreat threat = routeTraceThreats[id];
        if (TileIsOutOfBounds(threat.grid) || threat.level < 0 || threat.level > 1)
            threat = {visibility.contacts.front().grid, visibility.contacts.front().level};

        const int sightRange = visibility.range;
        const auto height = gAnimControl[soldier->usUIMovementMode].ubHeight;
        const auto& path = soldier->pathing;
        INT32 grid = soldier->sGridNo;
        // Taro: compare the dispatched route with an earlier reachable stop on it.
        const INT32 startGrid = grid;
        const INT32 endpoint = path.sFinalDestination;
        INT32 firstVisible = NOWHERE;
        INT32 alternative = NOWHERE;
        int alternativeAP = 0;
        int alternativeSteps = 0;
        int estimatedAP = 0;
        // Taro: report continuous exposure separately from the number of visible tiles.
        int visibleSteps = 0;
        int exposureStreak = 0;
        int longestExposure = 0;
        int step = 0;
        bool visible = false;
        for (unsigned index = path.usPathIndex; ; ++index)
        {
            const int visibleContacts = visibility.CountVisible(grid, path.bLevel, height);
            visible = visibleContacts > 0;
            if (visible && firstVisible == NOWHERE)
                firstVisible = grid;
            if (visible && step > 0)
            {
                ++visibleSteps;
                ++exposureStreak;
                longestExposure = max(longestExposure, exposureStreak);
            }
            else
                exposureStreak = 0;

            if (step > 0 && grid != endpoint && firstVisible == NOWHERE && estimatedAP <= startingAP &&
                NewOKDestination(soldier, grid, FALSE, path.bLevel))
            {
                alternative = grid;
                alternativeAP = estimatedAP;
                alternativeSteps = step;
            }

            TraceAIDecision(soldier, "ROUTE_VIS",
                "action=%d step=%d tile=%d endpoint=%d threat=%d threatLevel=%d range=%d moveMode=%d visible=%d estimatedAP=%d visibleContacts=%d",
                action, step, grid, endpoint, static_cast<int>(threat.grid), threat.level, sightRange,
                static_cast<int>(soldier->usUIMovementMode), static_cast<int>(visible), estimatedAP, visibleContacts);

            if (grid == path.sFinalDestination || index >= path.usPathDataSize || index >= MAX_PATH_LIST_SIZE ||
                path.usPathingData[index] >= NUM_WORLD_DIRECTIONS)
                break;

            const INT32 next = NewGridNo(grid, DirectionInc(static_cast<UINT8>(path.usPathingData[index])));
            if (next == grid || TileIsOutOfBounds(next))
                break;
            const UINT16 moveMode = soldier->usUIMovementMode;
            estimatedAP += EstimateActionPointCost(soldier, next, static_cast<INT8>(path.usPathingData[index]),
                moveMode, static_cast<INT8>(index), static_cast<INT8>(path.usPathDataSize),
                step == 0 ? startingAnimation : moveMode);
            grid = next;
            ++step;
        }

        if (grid != endpoint)
        {
            TraceAIDecision(soldier, "ROUTE_COMPARE", "status=incomplete_path lastTile=%d endpoint=%d", grid, endpoint);
            return;
        }

        const int startDistance = PythSpacesAway(startGrid, threat.grid);
        TraceAIDecision(soldier, "ROUTE_CANDIDATE",
            "option=%s tile=%d steps=%d movementAP=%d apLeft=%d threatProgress=%d firstVisible=%d exposedSteps=%d longestExposure=%d endpointVisible=%d",
            routeKind, endpoint, step, estimatedAP, startingAP - estimatedAP, startDistance - PythSpacesAway(endpoint, threat.grid),
            firstVisible, visibleSteps, longestExposure, static_cast<int>(visible));
        if (alternative == NOWHERE)
        {
            TraceAIDecision(soldier, "ROUTE_COMPARE", "status=no_unexposed_prefix");
            return;
        }

        TraceAIDecision(soldier, "ROUTE_CANDIDATE",
            "option=early_stop tile=%d steps=%d movementAP=%d apLeft=%d threatProgress=%d firstVisible=-1 exposedSteps=0 longestExposure=0 endpointVisible=0",
            alternative, alternativeSteps, alternativeAP, startingAP - alternativeAP,
            startDistance - PythSpacesAway(alternative, threat.grid));
        // Taro: an unseen waypoint can still be exposed ground, so visibility alone cannot recommend a stop.
        TraceAIDecision(soldier, "ROUTE_COMPARE", "status=visibility_only endpointVisible=%d waypointCover=unmeasured",
            static_cast<int>(visible));
    }

    // Taro: report the actual tile, including a turn ending before movement completes.
    void TraceRouteStop(SOLDIERTYPE* soldier, const char* phase)
    {
        const auto action = soldier->aiData.bAction;
        const auto grid = soldier->sGridNo;
        if (!AITraceDecisionId(soldier->ubID.i) || TileIsOutOfBounds(grid) ||
            (action != AI_ACTION_SEEK_OPPONENT && action != AI_ACTION_FLANK_LEFT && action != AI_ACTION_FLANK_RIGHT))
            return;

        const auto goal = soldier->aiData.usActionData;
        auto& visibility = GetRouteVisibility(soldier);
        const auto stance = gAnimControl[soldier->usAnimState].ubEndHeight;
        const auto level = soldier->pathing.bLevel;
        const auto projectile = visibility.ProjectileExposure(grid, level, stance);
        TraceAIDecision(soldier, "ROUTE_STOP",
            "phase=%s destination=%d actual=%d arrived=%d noAPToFinish=%d stance=%d visibleContacts=%d worstCTGT=%d projectileSampled=%d",
            phase, goal, grid, static_cast<int>(goal == grid), static_cast<int>(soldier->flags.fNoAPToFinishMove),
            stance, visibility.CountVisible(grid, level, stance),
            projectile.sampledContacts ? projectile.worstCTGT : -1, projectile.sampledContacts);
    }

    void TraceAIAction(const char* event, const SOLDIERTYPE* soldier)
    {
        std::FILE* file = OpenAITraceForSoldier(soldier->ubID.i);
        if (!file)
            return;

        std::fprintf(file, "JA2 AI %s id=%u grid=%d level=%d ap=%d action=%d data=%d",
            event, static_cast<unsigned>(soldier->ubID.i),
            static_cast<int>(soldier->sGridNo), static_cast<int>(soldier->pathing.bLevel),
            static_cast<int>(soldier->bActionPoints), static_cast<int>(soldier->aiData.bAction),
            static_cast<int>(soldier->aiData.usActionData));
        if (const unsigned decision = AITraceDecisionId(soldier->ubID.i))
            std::fprintf(file, " decision=%u", decision);
        if (soldier->ubID.i < TOTAL_SOLDIERS && std::strcmp(event, "CLEAR") == 0)
            traceDecisionBySoldier[soldier->ubID.i] = 0;
        EndAITraceRecord(file);
    }
}

// Taro: elect the closest eligible rifleman who knows this contact.
// Taro: use projectile protection independently from visibility when choosing a firing stance.
int AICurrentProjectileExposure(SOLDIERTYPE* soldier)
{
    const auto result = GetRouteVisibility(soldier).ProjectileExposure(soldier->sGridNo, soldier->pathing.bLevel,
        gAnimControl[soldier->usAnimState].ubEndHeight);
    return result.sampledContacts ? result.worstCTGT : -1;
}

int ChooseAIFiringCoverStance(SOLDIERTYPE* soldier, INT32 grid, UINT8 arrivalStance,
    int availableAP, const AIFiringCover& request)
{
    constexpr int minimumCoverGain = 15;
    if (request.currentExposure < minimumCoverGain || availableAP < request.shotAP || TileIsOutOfBounds(grid) ||
        (request.maxShiftTiles > 0 && PythSpacesAway(soldier->sGridNo, grid) > request.maxShiftTiles))
        return -1;
    if (request.requireFiringLane &&
        (grid == request.target || TileIsOutOfBounds(request.target) || request.level < 0 || request.level > 1 ||
        GetRangeInCellCoordsFromGridNoDiff(grid, request.target) > request.weaponRange))
        return -1;

    const int level = soldier->pathing.bLevel;
    auto& visibility = GetRouteVisibility(soldier);
    int bestExposure = request.currentExposure - minimumCoverGain;
    int bestStanceAP = availableAP + 1;
    int best = -1;
    const int stances[] = {ANIM_STAND, ANIM_CROUCH, ANIM_PRONE};
    for (const int stance : stances)
    {
        if (grid == soldier->sGridNo && !IsValidStance(soldier, static_cast<UINT8>(stance)))
            continue;

        const bool standTransition = stance != arrivalStance && (stance == ANIM_STAND || arrivalStance == ANIM_STAND);
        const bool proneTransition = stance != arrivalStance && (stance == ANIM_PRONE || arrivalStance == ANIM_PRONE);
        const int stanceAP = (standTransition ? GetAPsCrouch(soldier, TRUE) : 0) +
            (proneTransition ? GetAPsProne(soldier, TRUE) : 0);
        if (stanceAP + request.shotAP > availableAP)
            continue;

        const auto incoming = visibility.ProjectileExposure(grid, level, stance);
        if (!incoming.sampledContacts || incoming.worstCTGT > bestExposure ||
            (incoming.worstCTGT == bestExposure && stanceAP >= bestStanceAP))
            continue;

        // Taro: a purely defensive shift can break the firing lane to gain cover.
        if (!request.requireFiringLane)
        {
            bestExposure = incoming.worstCTGT;
            bestStanceAP = stanceAP;
            best = stance;
            continue;
        }

        const FLOAT height = stance == ANIM_PRONE ? PRONE_LOS_POS :
            (stance == ANIM_CROUCH ? CROUCHED_LOS_POS : STANDING_LOS_POS);
        if (!LocationToLocationLineOfSightTest(grid, level, request.target, request.level,
            TRUE, MaxNormalDistanceVisible(), height, STANDING_LOS_POS))
            continue;

        // Taro: sample the outgoing lane from this position and stance with the generic projectile.
        INT16 x, y, targetX, targetY;
        ConvertGridNoToCenterCellXY(grid, &x, &y);
        ConvertGridNoToCenterCellXY(request.target, &targetX, &targetY);
        const FLOAT z = STANDING_TORSO_TARGET_POS + request.level * PROFILE_Z_SIZE * HEIGHT_UNITS_PER_INDEX +
            CONVERT_PIXELS_TO_HEIGHTUNITS(gpWorldLevelData[request.target].sHeight);
        const INT32 oldGrid = soldier->sGridNo;
        const FLOAT oldX = soldier->dXPos, oldY = soldier->dYPos;
        const UINT16 oldAnimation = soldier->usAnimState;
        const UINT16 oldWeapon = soldier->usAttackingWeapon;
        const SoldierID oldTarget = soldier->ubCTGTTargetID;
        soldier->sGridNo = grid;
        soldier->dXPos = static_cast<FLOAT>(x);
        soldier->dYPos = static_cast<FLOAT>(y);
        soldier->usAnimState = stance == ANIM_PRONE ? PRONE : (stance == ANIM_CROUCH ? CROUCHING : STANDING);
        soldier->usAttackingWeapon = 0;
        soldier->ubCTGTTargetID = NOBODY;
        const int outgoing = ChanceToGetThrough(soldier, static_cast<FLOAT>(targetX), static_cast<FLOAT>(targetY), z);
        soldier->ubCTGTTargetID = oldTarget;
        soldier->usAttackingWeapon = oldWeapon;
        soldier->usAnimState = oldAnimation;
        soldier->dYPos = oldY;
        soldier->dXPos = oldX;
        soldier->sGridNo = oldGrid;
        if (outgoing <= 0)
            continue;

        bestExposure = incoming.worstCTGT;
        bestStanceAP = stanceAP;
        best = stance;
    }
    return best;
}

namespace
{
    // Taro: use the same protected path at selection and dispatch, with stance and shot AP reserved.
    SafeLeg FindProtectedCoverPath(SOLDIERTYPE* soldier, INT32 grid, UINT8 stance, int shotAP,
        bool concealedClimb = false)
    {
        if (soldier->pathing.bLevel != 0 || soldier->bReverse || soldier->flags.fDelayedMovement ||
            soldier->flags.fNoAPToFinishMove || soldier->ubID.i >= TOTAL_SOLDIERS)
            return {};

        auto& visibility = GetRouteVisibility(soldier);
        // Taro: reversing a cover move needs a real projectile protection gain.
        const auto& previous = lastCoverMoves[soldier->ubID.i];
        if (!concealedClimb && soldier->aiData.bAlertStatus == STATUS_BLACK &&
            previous.arrival.grid == soldier->sGridNo && previous.origin == grid &&
            IsRecentCoverRecord(previous.arrival) && !AIPeekReturnReserve(soldier) &&
            AICoverPressure(soldier) < 2)
        {
            const auto current = visibility.ProjectileExposure(soldier->sGridNo, 0,
                gAnimControl[soldier->usAnimState].ubEndHeight);
            const auto reverse = visibility.ProjectileExposure(grid, 0, stance);
            if (!current.sampledContacts || !reverse.sampledContacts ||
                current.worstCTGT - reverse.worstCTGT < 20)
                return {};
        }

        const UINT16 mode = DetermineMovementMode(soldier,
            concealedClimb ? AI_ACTION_MOVE_TO_CLIMB : AI_ACTION_TAKE_COVER);
        const UINT16 previousMode = soldier->usUIMovementMode;
        const auto plan = [&](UINT16 moveMode, int exposedExitSteps = 1)
        {
            const UINT8 movingStance = gAnimControl[moveMode].ubEndHeight;
            const bool standTransition = stance != movingStance && (stance == ANIM_STAND || movingStance == ANIM_STAND);
            const bool proneTransition = stance != movingStance && (stance == ANIM_PRONE || movingStance == ANIM_PRONE);
            const int stanceAP = (standTransition ? GetAPsCrouch(soldier, TRUE) : 0) +
                (proneTransition ? GetAPsProne(soldier, TRUE) : 0);
            soldier->usUIMovementMode = moveMode;
            auto leg = FindSafeGroundLeg(soldier, soldier->sGridNo, grid, visibility,
                soldier->bActionPoints - stanceAP - shotAP, soldier->usAnimState,
                true, 0, nullptr, 0, false, false, true, NOWHERE, exposedExitSteps, concealedClimb);
            soldier->usUIMovementMode = previousMode;
            return leg;
        };

        // Taro: compare the movement and the final stance as one AP budget.
        // A run remains preferable when lowering the movement stance gains no concealment.
        SafeLeg preferred = plan(mode);
        if (visibility.contacts.empty())
            return preferred;

        if (mode != RUNNING && (soldier->aiData.bUnderFire ||
            visibility.CountVisible(soldier->sGridNo, 0, gAnimControl[soldier->usAnimState].ubEndHeight) > 0))
        {
            SafeLeg running = plan(RUNNING);
            if (!running.tiles.empty() && !CrouchWalkReducesExposure(visibility, preferred, running))
                preferred = std::move(running);
        }
        if (preferred.movementMode != SWATTING &&
            (preferred.tiles.empty() || preferred.exposedSteps > 0 || RouteProjectileCost(visibility, preferred) > 0) &&
            (soldier->aiData.bAction == AI_ACTION_TAKE_COVER ||
                WithinPossibleContactView(visibility, soldier->sGridNo)))
        {
            SafeLeg crouched = plan(SWATTING);
            if (CrouchWalkReducesExposure(visibility, crouched, preferred))
                return crouched;
        }
        // Taro: when pinned in an exposed spot, accept a bounded dash if the
        // stop itself gives real cover. This is a defensive move, with no shot reserved.
        const auto current = visibility.ProjectileExposure(soldier->sGridNo, 0,
            gAnimControl[soldier->usAnimState].ubEndHeight);
        if (preferred.tiles.empty() && shotAP == 0 && soldier->aiData.bAlertStatus == STATUS_BLACK &&
            current.sampledContacts && current.worstCTGT >= 75 && !TileIsOutOfBounds(grid))
        {
            const auto destination = visibility.ProjectileExposure(grid, 0, stance);
            if (destination.sampledContacts && destination.worstCTGT <= maxCoverApproachCTGT)
            {
                SafeLeg escape = plan(RUNNING, 2);
                if (!escape.tiles.empty())
                    return escape;
                return plan(SWATTING, 2);
            }
        }
        return preferred;
    }

    bool StartProtectedCoverPath(SOLDIERTYPE* soldier, const SafeMovementStop& stop, const SafeLeg& leg)
    {
        if (leg.tiles.size() < 2 || leg.tiles.size() > MAX_PATH_LIST_SIZE + 1)
            return false;

        auto& path = soldier->pathing;
        UINT16 count = 0;
        auto tile = leg.tiles.rbegin();
        INT32 previous = *tile++;
        for (; tile != leg.tiles.rend(); ++tile)
        {
            UINT8 direction = 0;
            while (direction < NUM_WORLD_DIRECTIONS && NewGridNo(previous, DirectionInc(direction)) != *tile)
                ++direction;
            if (direction == NUM_WORLD_DIRECTIONS)
                return false;
            path.usPathingData[count++] = direction;
            previous = *tile;
        }
        path.usPathDataSize = count;
        path.usPathIndex = 0;
        path.bPathStored = FALSE;
        soldier->usUIMovementMode = leg.movementMode;
        const INT32 origin = soldier->sGridNo;
        const bool black = soldier->aiData.bAlertStatus == STATUS_BLACK;
        const auto exposure = black ? GetRouteVisibility(soldier).ProjectileExposure(origin, 0,
            gAnimControl[soldier->usAnimState].ubEndHeight) : RouteProjectileExposure{};
        const bool started = soldier->EVENT_InternalGetNewSoldierPath(stop.grid, leg.movementMode, FALSE, FALSE, TRUE);
        if (started && black && exposure.sampledContacts && exposure.worstCTGT >= 75)
        {
            const INT32 threat = ClosestKnownOpponent(soldier, nullptr, nullptr);
            recentCoverExits[soldier->ubID.i] = {origin, enemyMovementTurn, gWorldSectorX, gWorldSectorY, gbWorldSectorZ, threat};
            TraceAIDecision(soldier, "BLACK_COVER_EXIT", "avoidTile=%d stop=%d incoming=%d threat=%d",
                origin, stop.grid, exposure.worstCTGT, threat);
        }
        return started;
    }
}

// Taro: reconsider the approach while the soldier is still near a recent retreat.
bool AIRecentlyRetreatedFromContact(const SOLDIERTYPE* soldier, INT32 threat)
{
    if (TileIsOutOfBounds(threat) || soldier->ubID.i >= TOTAL_SOLDIERS)
        return false;
    const auto& exit = recentCoverExits[soldier->ubID.i];
    return !TileIsOutOfBounds(exit.grid) && !TileIsOutOfBounds(exit.threat) &&
        RecentlyLeftExposedTile(soldier, exit.grid) &&
        PythSpacesAway(exit.threat, threat) <= 2 && PythSpacesAway(exit.grid, soldier->sGridNo) <= 8;
}

// Taro: estimate pursuit reachability on the movement graph without changing either soldier.
static std::vector<std::pair<int, INT32>> EstimatePursuitReach(INT32 origin, INT8 level, int budget,
    unsigned maxTiles, SOLDIERTYPE* observer = nullptr,
    const std::vector<std::pair<int, INT32>>* prior = nullptr,
    const std::unordered_map<INT32, bool>* watched = nullptr,
    unsigned* blockedEdges = nullptr, unsigned* watchedEdges = nullptr)
{
    using Entry = std::pair<int, INT32>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
    std::unordered_map<INT32, int> costs;
    std::vector<Entry> reachable;
    const UINT16 moveMode = observer ? DetermineMovementMode(observer, AI_ACTION_GET_CLOSER) : RUNNING;
    if (prior && !prior->empty())
    {
        for (const auto& entry : *prior)
        {
            open.push(entry);
            costs.emplace(entry.second, entry.first);
        }
    }
    else
    {
        open.emplace(0, origin);
        costs.emplace(origin, 0);
    }
    while (!open.empty() && reachable.size() < maxTiles)
    {
        const auto entry = open.top();
        open.pop();
        const INT32 grid = entry.second;
        if (entry.first != costs.at(grid))
            continue;
        reachable.push_back(entry);
        // Taro: retain earlier candidates across observation changes, while
        // stopping new propagation out of a watched tile.
        if (watched && watched->count(grid))
        {
            if (watchedEdges)
                ++*watchedEdges;
            continue;
        }
        for (UINT8 direction = 0; direction < NUM_WORLD_DIRECTIONS; ++direction)
        {
            const INT32 next = NewGridNo(grid, DirectionInc(direction));
            if (next == grid || TileIsOutOfBounds(next))
                continue;
            auto terrain = gubWorldMovementCosts[next][direction][level];
            // Taro: an open or usable door can connect rooms to the pursuit graph.
            if (IS_TRAVELCOST_DOOR(terrain))
                terrain = DoorTravelCost(observer, next, terrain, FALSE, nullptr);
            // Taro: current occupants affect searcher movement. They cannot
            // rule out a route the missing contact may have used earlier.
            if (terrain < TRAVELCOST_DIRTROAD || terrain > TRAVELCOST_DEBRIS ||
                (observer && !NewOKDestination(observer, next, TRUE, level)))
            {
                if (blockedEdges)
                    ++*blockedEdges;
                continue;
            }
            if (watched && watched->count(next))
            {
                if (watchedEdges)
                    ++*watchedEdges;
                continue;
            }

            const int step = observer ? ActionPointCost(observer, next, direction, moveMode,
                grid == origin ? observer->usAnimState : moveMode) : (direction % 2 == 0 ? 2 : 3);
            const int cost = entry.first + step;
            const auto old = costs.find(next);
            if (step <= 0 || cost > budget || (old != costs.end() && old->second <= cost))
                continue;
            costs[next] = cost;
            open.emplace(cost, next);
        }
    }
    return reachable;
}

// Taro: distinguish current observation from evidence that a route was watched earlier.
// Geometric LOS only lowers a tile's priority here, since camouflaged targets can go unseen.
// Taro: a live movement order reserves its destination and its search goal.
static bool PursuitStopClaimed(const SOLDIERTYPE* soldier, const PursuitLoss& loss, INT32 grid,
    bool skipInspected = false)
{
    if (!loss.area || TileIsOutOfBounds(grid))
        return false;

    for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
    {
        const auto* ally = MercSlots[slot];
        if (!ally || ally == soldier || ally->ubID.i >= TOTAL_SOLDIERS ||
            !ally->bActive || !ally->bInSector || ally->stats.bLife < OKLIFE || ally->bCollapsed ||
            ally->bTeam != soldier->bTeam || ally->pathing.bLevel != soldier->pathing.bLevel)
            continue;
        const auto& other = pursuitLosses[ally->ubID.i];
        if (other.area != loss.area || !other.searching || other.Searched())
            continue;
        if (skipInspected && other.inspected.count(grid))
            return true;
        if (ally->aiData.bAction == AI_ACTION_GET_CLOSER &&
            (ally->aiData.usActionData == grid || other.activeApproach == grid))
            return true;
    }
    return false;
}

static bool TracePursuitEstimate(SOLDIERTYPE* soldier, PursuitLoss& loss, int age)
{
    const auto& location = loss.location;
    const INT32 lastSeen = location.grid;
    const INT8 level = loss.level;
    const INT32 contactId = location.threat;
    const bool realTime = loss.realTime;
    // Taro: publish the local envelope first, even when a delayed AI update
    // arrives after several movement opportunities.
    const unsigned dueTurns = min(pursuitMaxTurns,
        1u + static_cast<unsigned>(age) + loss.elapsedRealTime / 4000);
    auto& area = *loss.area;
    const unsigned nextTurn = max(area.expandedTurns, min(dueTurns, area.expandedTurns + 1));
    const int movementBudget = static_cast<int>(nextTurn) * pursuitRunTilesPerTurn * 2;
    const int lookBudget = realTime ? 48 : soldier->bActionPoints;
    unsigned blockedEdges = 0;
    unsigned watchedEdges = 0;
    // Taro: share only the same search lead among nearby or distant teammates
    // in this sector. Keep proposed stops separate from observations.
    std::vector<INT32> alliedStops;
    std::vector<INT32> alliedPositions;
    std::vector<SOLDIERTYPE*> watchers{soldier};
    unsigned partners = 0;
    constexpr int pursuitGuardRange = 24;
    const auto oldCoverage = loss.inspected.size();
    for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
    {
        auto* ally = MercSlots[slot];
        if (!ally || ally == soldier || ally->ubID.i >= TOTAL_SOLDIERS ||
            !ally->bActive || !ally->bInSector || ally->stats.bLife < OKLIFE ||
            ally->bTeam != soldier->bTeam || ally->bSide != soldier->bSide)
            continue;
        // Taro: an ally guarding an exit contributes vision even when
        // another soldier owns the pursuit and the guard never joins it.
        if (!ally->bBlindedCounter && !ally->bCollapsed && !TileIsOutOfBounds(ally->sGridNo) &&
            PythSpacesAway(ally->sGridNo, lastSeen) <= pursuitGuardRange)
            watchers.push_back(ally);
        const auto& other = pursuitLosses[ally->ubID.i];
        const auto& lead = other.location;
        if (!other.searching || lead.grid != lastSeen || other.level != level ||
            lead.sectorX != location.sectorX || lead.sectorY != location.sectorY ||
            lead.sectorZ != location.sectorZ ||
            (lead.threat >= 0 && contactId >= 0 && lead.threat != contactId))
            continue;
        loss.inspected.insert(other.inspected.begin(), other.inspected.end());
        ++partners;
        if (!other.Searched() && !TileIsOutOfBounds(other.proposedStop))
            alliedStops.push_back(other.proposedStop);
        if (ally->pathing.bLevel == soldier->pathing.bLevel && !TileIsOutOfBounds(ally->sGridNo))
            alliedPositions.push_back(ally->sGridNo);
    }
    const unsigned sharedTiles = static_cast<unsigned>(loss.inspected.size() - oldCoverage);

    // Taro: only a repeated close LOS check counts as a watched crossing.
    // Earlier possible positions are kept as seeds, so a newly watched lane
    // cannot erase the far side after the contact could have crossed it.
    std::unordered_map<INT32, bool> currentWatch;
    std::unordered_map<INT32, bool> crossings;
    std::unordered_map<unsigned, unsigned> watchedBy;
    constexpr int watchRadius = 8;
    for (auto* watcher : watchers)
    {
        const int x = watcher->sGridNo % WORLD_COLS;
        const int y = watcher->sGridNo / WORLD_COLS;
        for (int row = max(0, y - watchRadius); row <= min(WORLD_ROWS - 1, y + watchRadius); ++row)
        {
            for (int col = max(0, x - watchRadius); col <= min(WORLD_COLS - 1, x + watchRadius); ++col)
            {
                const INT32 grid = row * WORLD_COLS + col;
                if (PythSpacesAway(watcher->sGridNo, grid) > watchRadius ||
                    !SoldierToVirtualSoldierLineOfSightTest(watcher, grid, level,
                        ANIM_PRONE, TRUE, CALC_FROM_WANTED_DIR))
                    continue;
                currentWatch[grid] = true;
                // Taro: never use a late observation to cut a historical band.
                if (loss.watchRecordedAtTurn < nextTurn && nextTurn == dueTurns && loss.watched.count(grid))
                    crossings[grid] = true;
                ++watchedBy[watcher->ubID.i];
            }
        }
    }
    for (auto* watcher : watchers)
    {
        if (watcher != soldier)
            TraceAIDecision(soldier, "PURSUIT_GUARD", "contact=%d guard=%u grid=%d watchedTiles=%u",
                contactId, static_cast<unsigned>(watcher->ubID.i), watcher->sGridNo, watchedBy[watcher->ubID.i]);
    }
    loss.watched = std::move(currentWatch);
    loss.watchRecordedAtTurn = dueTurns;
    const bool grow = nextTurn > area.expandedTurns;
    if (grow)
    {
        area.possible = EstimatePursuitReach(lastSeen, level, movementBudget, pursuitMaxTiles,
            nullptr, &area.possible, &crossings, &blockedEdges, &watchedEdges);
        area.expandedTurns = nextTurn;
    }
    const auto& reachable = area.possible;
    TraceAIDecision(soldier, "PURSUIT_GROWTH",
        "contact=%d step=%u due=%u cached=%d blockedEdges=%u watchedTiles=%u watchedEdges=%u",
        contactId, area.expandedTurns, dueTurns, static_cast<int>(!grow), blockedEdges,
        static_cast<unsigned>(crossings.size()), watchedEdges);

    // Taro: score unchecked tiles from the shared area without assigning bands.
    std::vector<INT32> unseen;
    for (const auto& entry : reachable)
    {
        // Taro: retain observations of tiles the soldier has actually looked at.
        // A prone target is the more conservative geometric coverage test.
        // Taro: count the nearby guards' actual sight checks as well as the searcher's.
        if (!loss.inspected.count(entry.second) &&
            ((entry.second == soldier->sGridNo && level == soldier->pathing.bLevel) ||
                loss.watched.count(entry.second) || SoldierToVirtualSoldierLineOfSightTest(soldier, entry.second, level,
                ANIM_PRONE, TRUE, CALC_FROM_WANTED_DIR)))
            loss.inspected[entry.second] = true;
        if (!loss.inspected.count(entry.second))
            unseen.push_back(entry.second);
    }
    const unsigned unseenCount = static_cast<unsigned>(unseen.size());

    const auto observationStops = EstimatePursuitReach(soldier->sGridNo,
        soldier->pathing.bLevel, lookBudget, realTime ? 48 : 160, soldier);
    const int sightRange = MaxNormalDistanceVisible();
    INT32 bestStop = NOWHERE;
    INT32 firstRevealed = NOWHERE;
    int bestAP = 0;
    int bestGain = 0;
    int bestScore = 0;
    bool bestSupport = false;
    bool bestCover = false;
    // Taro: sample large areas for stop ranking. Coverage still checks the full area.
    const size_t sampleStride = max(static_cast<size_t>(1), (unseen.size() + 255) / 256);
    for (const auto& stop : observationStops)
    {
        if ((stop.second == lastSeen && stop.second != soldier->sGridNo &&
            soldier->pathing.bLevel == level) || PursuitStopClaimed(soldier, loss, stop.second))
            continue;
        // Taro: rank a single facing at a time. Close unchecked ground
        // outweighs a broad view of more distant tiles.
        int facingValue[NUM_WORLD_DIRECTIONS] = {};
        int facingGain[NUM_WORLD_DIRECTIONS] = {};
        INT32 facingTarget[NUM_WORLD_DIRECTIONS];
        std::fill_n(facingTarget, NUM_WORLD_DIRECTIONS, NOWHERE);
        for (size_t index = 0; index < unseen.size(); index += sampleStride)
        {
            const INT32 grid = unseen[index];
            const int distance = PythSpacesAway(stop.second, grid);
            if (distance > pursuitRunTilesPerTurn)
                continue;
            if (stop.second == grid && soldier->pathing.bLevel == level)
            {
                for (int direction = 0; direction < NUM_WORLD_DIRECTIONS; ++direction)
                {
                    facingValue[direction] += 16;
                    ++facingGain[direction];
                }
            }
            else if (LocationToLocationLineOfSightTest(stop.second, soldier->pathing.bLevel,
                grid, level, TRUE, sightRange, CROUCHED_LOS_POS, PRONE_LOS_POS))
            {
                const UINT8 direction = AIDirection(stop.second, grid);
                if (direction >= NUM_WORLD_DIRECTIONS)
                    continue;
                if (facingTarget[direction] == NOWHERE)
                    facingTarget[direction] = grid;
                facingValue[direction] += distance <= 4 ? 12 : distance <= 8 ? 6 : 2;
                ++facingGain[direction];
            }
        }

        int chosenFacing = -1;
        for (int direction = 0; direction < NUM_WORLD_DIRECTIONS; ++direction)
        {
            if (stop.second == soldier->sGridNo && direction == soldier->ubDirection)
                continue;
            if (chosenFacing < 0 || facingValue[direction] > facingValue[chosenFacing])
                chosenFacing = direction;
        }
        if (chosenFacing < 0)
            continue;
        const int gain = facingGain[chosenFacing];
        const INT32 revealed = facingTarget[chosenFacing];
        if (gain == 0)
            continue;
        // Taro: favor a different sightline while retaining visual support
        // from a teammate when the observation gain is otherwise comparable.
        int overlap = 0;
        for (const INT32 claim : alliedStops)
            overlap = max(overlap, (max(0, 4 - PythSpacesAway(stop.second, claim))) * 8);
        const bool support = std::any_of(alliedPositions.begin(), alliedPositions.end(), [&](INT32 allyGrid)
        {
            return PythSpacesAway(stop.second, allyGrid) <= 12 &&
                LocationToLocationLineOfSightTest(allyGrid, soldier->pathing.bLevel, stop.second,
                    soldier->pathing.bLevel, TRUE, sightRange, STANDING_LOS_POS, CROUCHED_LOS_POS);
        });
        // Taro: favor a covered stop with teammate support when the view is comparable.
        const bool cover = AnyCoverAtSpot(soldier, stop.second);
        const int score = facingValue[chosenFacing] - stop.first - overlap +
            (support ? 8 : 0) + (cover ? 12 : 0);
        if (score > bestScore)
        {
            bestScore = score;
            bestStop = stop.second;
            firstRevealed = revealed;
            bestAP = stop.first;
            bestGain = gain;
            bestSupport = support;
            bestCover = cover;
        }
    }
    loss.proposedStop = bestStop;
    loss.lookAt = firstRevealed;
    loss.approachTargets.clear();
    // Taro: when local views cannot reveal unchecked ground, keep a few
    // unchecked destinations for the normal pathfinder to approach.
    if (soldier->pathing.bLevel == level)
    {
        std::vector<std::pair<int, INT32>> approaches;
        for (const INT32 grid : unseen)
        {
            if (grid != lastSeen && grid != soldier->sGridNo)
                approaches.emplace_back(PythSpacesAway(soldier->sGridNo, grid), grid);
        }
        constexpr size_t maxApproaches = 6;
        const size_t count = min(maxApproaches, approaches.size());
        std::partial_sort(approaches.begin(), approaches.begin() + count, approaches.end());
        for (size_t index = 0; index < count; ++index)
            loss.approachTargets.push_back(approaches[index].second);
    }
    TraceAIDecision(soldier, "PURSUIT_TEAM", "contact=%d partners=%u sharedTiles=%u otherStops=%u unseen=%u stop=%d supported=%d cover=%d",
        contactId, partners, sharedTiles, static_cast<unsigned>(alliedStops.size()), unseenCount,
        bestStop, static_cast<int>(bestSupport), static_cast<int>(bestCover));

    TraceAIDecision(soldier, "PURSUIT_ESTIMATE",
        "mode=%s contact=%d lastSeen=%d level=%d age=%d elapsedMs=%u movementBudget=%d reachable=%u inspected=%u unseen=%u capped=%d",
        realTime ? "realtime" : "turnbased", contactId, lastSeen, level, age, loss.elapsedRealTime, movementBudget,
        static_cast<unsigned>(reachable.size()),
        static_cast<unsigned>(reachable.size() - unseenCount), unseenCount,
        static_cast<int>(movementBudget == pursuitMaxMovementCost));
    TraceAIDecision(soldier, "PURSUIT_LOOK",
        "contact=%d stop=%d estimatedMoveAP=%d lookBudget=%d newlyVisible=%d sampleTile=%d stopsChecked=%u sampleStride=%u",
        contactId, bestStop, bestAP, lookBudget, bestGain, firstRevealed,
        static_cast<unsigned>(observationStops.size()), static_cast<unsigned>(sampleStride));
    // Taro: hand off once almost all of the due area has been checked.
    const auto inspectedCount = reachable.size() - unseenCount;
    return !reachable.empty() && area.expandedTurns >= dueTurns &&
        inspectedCount * 100 >= reachable.size() * pursuitCoverageTarget;
}

void AIRecordPursuitLoss(SOLDIERTYPE* soldier, SoldierID target, INT32 lastSeen, INT8 level)
{
    if (soldier->bTeam != ENEMY_TEAM || !IS_MERC_BODY_TYPE(soldier) ||
        soldier->ubID.i >= TOTAL_SOLDIERS || target.i >= TOTAL_SOLDIERS ||
        !IsActivePursuitTarget(static_cast<INT32>(target.i)) || TileIsOutOfBounds(lastSeen) || level < 0 || level > 1)
        return;

    pursuitLosses[soldier->ubID.i] = {{lastSeen, enemyMovementTurn, gWorldSectorX, gWorldSectorY, gbWorldSectorZ,
        static_cast<INT32>(target.i)}, level, GetJA2Clock()};
    pursuitLosses[soldier->ubID.i].realTime =
        !(gTacticalStatus.uiFlags & TURNBASED) || !(gTacticalStatus.uiFlags & INCOMBAT);
    TraceAIDecision(soldier, "PURSUIT_LOST", "contact=%u lastSeen=%d level=%d",
        static_cast<unsigned>(target.i), lastSeen, level);
}

static bool HasVisiblePursuitContact(SOLDIERTYPE* soldier)
{
    for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
    {
        const auto* opponent = MercSlots[slot];
        if (opponent && IsActivePursuitTarget(static_cast<INT32>(opponent->ubID.i)) &&
            opponent->bSide != soldier->bSide && !CONSIDERED_NEUTRAL(soldier, opponent) &&
            Knowledge(soldier, opponent->ubID) == SEEN_CURRENTLY)
            return true;
    }
    return false;
}

static void TracePursuitUpdate(SOLDIERTYPE* soldier, bool realTime)
{
    if (is_networked || soldier->ubID.i >= TOTAL_SOLDIERS || soldier->bTeam != ENEMY_TEAM ||
        !IS_MERC_BODY_TYPE(soldier) || soldier->IsZombie() || soldier->bCollapsed ||
        soldier->bBlindedCounter || soldier->aiData.bAlertStatus < STATUS_RED)
        return;
    auto& loss = pursuitLosses[soldier->ubID.i];
    // Taro: a nearby ally can share an active lead with a soldier who
    // did not personally see the contact disappear.
    if (TileIsOutOfBounds(loss.location.grid) && !TileIsOutOfBounds(soldier->sGridNo))
    {
        for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
        {
            const auto* ally = MercSlots[slot];
            if (!ally || ally == soldier || ally->ubID.i >= TOTAL_SOLDIERS ||
                !ally->bActive || !ally->bInSector || ally->stats.bLife < OKLIFE ||
                ally->bTeam != soldier->bTeam || ally->bSide != soldier->bSide ||
                TileIsOutOfBounds(ally->sGridNo) || PythSpacesAway(soldier->sGridNo, ally->sGridNo) > 12)
                continue;
            const auto& shared = pursuitLosses[ally->ubID.i];
            if (!shared.searching || shared.Searched() || shared.location.sectorX != gWorldSectorX ||
                shared.location.sectorY != gWorldSectorY || shared.location.sectorZ != gbWorldSectorZ)
                continue;
            if (HasVisiblePursuitContact(soldier))
                break;
            loss.location = shared.location;
            loss.level = shared.level;
            loss.elapsedRealTime = shared.elapsedRealTime;
            loss.area = shared.area;
            loss.watched = shared.watched;
            loss.watchRecordedAtTurn = shared.watchRecordedAtTurn;
            loss.sampledAt = GetJA2Clock();
            loss.realTime = realTime;
            loss.searching = true;
            TraceAIDecision(soldier, "PURSUIT_PHASE", "status=joined contact=%d expected=%d ally=%u",
                loss.location.threat, loss.location.grid, static_cast<unsigned>(ally->ubID.i));
            break;
        }
    }
    const auto& location = loss.location;
    if (loss.Searched() || !IsActivePursuitTarget(location.threat) || TileIsOutOfBounds(location.grid) || location.sectorX != gWorldSectorX ||
        location.sectorY != gWorldSectorY || location.sectorZ != gbWorldSectorZ ||
        TileIsOutOfBounds(soldier->sGridNo) || soldier->pathing.bLevel < 0 || soldier->pathing.bLevel > 1)
        return;

    // Taro: wall-clock time in turn-based combat does not expand the search area.
    const UINT32 now = GetJA2Clock();
    if (loss.realTime && realTime)
        loss.elapsedRealTime += min(pursuitMaxElapsedMs - loss.elapsedRealTime, static_cast<unsigned>(now - loss.sampledAt));
    loss.sampledAt = now;
    if (loss.realTime != realTime)
    {
        loss.realTime = realTime;
        loss.loggedBucket = -1;
        TraceAIDecision(soldier, "PURSUIT_PHASE", "status=handoff mode=%s contact=%d",
            realTime ? "realtime" : "turnbased", location.threat);
    }

    if (HasVisiblePursuitContact(soldier))
        return;

    if (!loss.searching)
    {
        const bool arrived = soldier->sGridNo == location.grid && soldier->pathing.bLevel == loss.level;
        if (!arrived && !SoldierToVirtualSoldierLineOfSightTest(soldier, location.grid, loss.level,
            ANIM_CROUCH, TRUE, CALC_FROM_WANTED_DIR))
            return;
        loss.searching = true;
        TraceAIDecision(soldier, "PURSUIT_PHASE", "status=started contact=%d expected=%d check=%s",
            location.threat, location.grid, arrived ? "arrived" : "sightline");
    }

    if (!loss.area)
    {
        // Taro: independently recorded losses can share a map when they
        // describe the same contact, origin, level, sector and loss turn.
        for (const auto& other : pursuitLosses)
        {
            const auto& lead = other.location;
            if (other.area && lead.grid == location.grid && lead.threat == location.threat &&
                other.level == loss.level && lead.turn == location.turn && lead.sectorX == location.sectorX &&
                lead.sectorY == location.sectorY && lead.sectorZ == location.sectorZ)
            {
                loss.area = other.area;
                break;
            }
        }
        if (!loss.area)
            loss.area = std::make_shared<PursuitArea>();
    }

    const int age = static_cast<int>(min(pursuitMaxTurns, enemyMovementTurn - location.turn));
    // Taro: use the interval only to limit diagnostic work. It never expires pursuit.
    const int bucket = realTime ? static_cast<int>(loss.elapsedRealTime / 2000) : age;
    if (loss.loggedBucket >= 0)
    {
        const bool unchangedView = loss.lastObserverGrid == soldier->sGridNo &&
            loss.lastDirection == soldier->ubDirection;
        const unsigned dueTurns = min(pursuitMaxTurns,
            1u + static_cast<unsigned>(age) + loss.elapsedRealTime / 4000);
        if ((loss.loggedBucket == bucket && unchangedView && loss.area->expandedTurns >= dueTurns) ||
            (now - loss.estimatedAt < (realTime ? 2000u : 500u)))
            return;
    }
    loss.loggedBucket = bucket;
    loss.estimatedAt = now;
    loss.lastObserverGrid = soldier->sGridNo;
    loss.lastDirection = soldier->ubDirection;
    if (TracePursuitEstimate(soldier, loss, age))
    {
        TraceAIDecision(soldier, "PURSUIT_PHASE", "status=searched contact=%d coverageTarget=%u next=sweep_check",
            location.threat, pursuitCoverageTarget);
        loss.area->searched = true;
    }
}

// Taro: a checked disturbance can start a search without identifying a contact.
void AIObservePursuitDisturbance(SOLDIERTYPE* soldier, INT32 grid, INT8 level)
{
    if (is_networked || soldier->bTeam != ENEMY_TEAM || soldier->ubID.i >= TOTAL_SOLDIERS ||
        !IS_MERC_BODY_TYPE(soldier) || soldier->IsZombie() || soldier->bCollapsed ||
        soldier->bBlindedCounter || TileIsOutOfBounds(grid) || level < 0 || level > 1)
        return;

    auto& loss = pursuitLosses[soldier->ubID.i];
    const auto& location = loss.location;
    const bool sameSector = location.sectorX == gWorldSectorX && location.sectorY == gWorldSectorY &&
        location.sectorZ == gbWorldSectorZ;
    if (sameSector && !TileIsOutOfBounds(location.grid) && IsActivePursuitTarget(location.threat) &&
        (!loss.Searched() || (location.grid == grid && loss.level == level)))
        return;

    const bool arrived = soldier->sGridNo == grid && soldier->pathing.bLevel == level;
    if ((!arrived && !SoldierToVirtualSoldierLineOfSightTest(soldier, grid, level,
        ANIM_CROUCH, TRUE, CALC_FROM_WANTED_DIR)) || HasVisiblePursuitContact(soldier))
        return;

    loss = {{grid, enemyMovementTurn, gWorldSectorX, gWorldSectorY, gbWorldSectorZ, -1}, level, GetJA2Clock()};
    loss.realTime = !gfTurnBasedAI;
    TracePursuitUpdate(soldier, !gfTurnBasedAI);
}

extern UINT16 PickSoldierReadyAnimation(SOLDIERTYPE* soldier, BOOLEAN endReady, BOOLEAN hipStance);

bool AIHasActivePursuit(const SOLDIERTYPE* soldier)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS || soldier->bTeam != ENEMY_TEAM)
        return false;
    const auto& loss = pursuitLosses[soldier->ubID.i];
    const auto& lead = loss.location;
    return loss.searching && !loss.Searched() && IsActivePursuitTarget(lead.threat) && lead.sectorX == gWorldSectorX &&
        lead.sectorY == gWorldSectorY && lead.sectorZ == gbWorldSectorZ;
}

// Taro: pursue the search lead before selecting a generic red-alert patrol.
INT8 AIChoosePursuitAction(SOLDIERTYPE* soldier, bool canMove)
{
    if (is_networked || soldier->bTeam != ENEMY_TEAM || soldier->ubID.i >= TOTAL_SOLDIERS ||
        !IS_MERC_BODY_TYPE(soldier) || soldier->IsZombie() || soldier->bCollapsed ||
        soldier->bBlindedCounter || soldier->aiData.bUnderFire || soldier->MercInWater() ||
        soldier->aiData.bOrders == STATIONARY || soldier->ubQuoteActionID ||
        !TileIsOutOfBounds(soldier->sAbsoluteFinalDestination) ||
        soldier->aiData.bNextAction != AI_ACTION_NONE)
        return AI_ACTION_NONE;

    auto& loss = pursuitLosses[soldier->ubID.i];
    const auto& lead = loss.location;
    if (loss.Searched() || !IsActivePursuitTarget(lead.threat) || loss.realTime == gfTurnBasedAI || TileIsOutOfBounds(lead.grid) ||
        lead.sectorX != gWorldSectorX || lead.sectorY != gWorldSectorY || lead.sectorZ != gbWorldSectorZ ||
        HasVisiblePursuitContact(soldier))
        return AI_ACTION_NONE;

    // Taro: look at the last known spot from here when only facing prevents
    // the check. Do not walk onto a tile we can inspect from a distance.
    if (!loss.searching)
    {
        if (lead.grid == soldier->sGridNo)
            return AI_ACTION_NONE;
        const UINT8 direction = GetDirectionFromGridNo(lead.grid, soldier);
        const UINT8 stance = gAnimControl[soldier->usAnimState].ubEndHeight;
        if (direction == soldier->ubDirection ||
            (gfTurnBasedAI && GetAPsToLook(soldier) > soldier->bActionPoints) ||
            !soldier->InternalIsValidStance(direction, stance) ||
            !SoldierToVirtualSoldierLineOfSightTest(soldier, lead.grid, loss.level,
                ANIM_CROUCH, TRUE, CALC_FROM_ALL_DIRS))
            return AI_ACTION_NONE;

        soldier->aiData.usActionData = direction;
        TraceAIDecision(soldier, "PURSUIT_ACTION", "choice=check_last_seen target=%d direction=%d",
            lead.grid, direction);
        return AI_ACTION_CHANGE_FACING;
    }
    // Taro: one idle decision should not turn an active real-time search
    // into patrol. Refresh the search before letting this soldier leave.
    const auto waitForSearch = [&]() -> INT8
    {
        if (gfTurnBasedAI)
            return AI_ACTION_NONE;

        const UINT32 now = GetJA2Clock();
        if (loss.retryGrid != soldier->sGridNo)
        {
            loss.retryGrid = soldier->sGridNo;
            loss.retries = 0;
        }
        if (loss.retries == 0 || now - loss.retryAt >= 2000)
        {
            if (loss.retries >= 3)
                return AI_ACTION_NONE;
            ++loss.retries;
            loss.retryAt = now;
            loss.loggedBucket = -1;
        }

        soldier->aiData.usActionData = 500;
        TraceAIDecision(soldier, "PURSUIT_ACTION", "choice=wait_for_search retry=%u",
            loss.retries);
        return AI_ACTION_WAIT;
    };

    // Taro: establish a search position near the lead before spreading out.
    // A sightline confirms the empty tile, and does not require standing on it.
    constexpr int nearLeadDistance = 6;
    const int distanceToLead = PythSpacesAway(soldier->sGridNo, lead.grid);
    const bool sameLevel = soldier->pathing.bLevel == loss.level;
    if (sameLevel && distanceToLead <= nearLeadDistance)
        loss.approached = true;
    const bool closingIn = sameLevel && !loss.approached;
    const bool hasMove = canMove && (closingIn || (soldier->sGridNo != loss.proposedStop &&
        (!TileIsOutOfBounds(loss.proposedStop) || !loss.approachTargets.empty())));

    // Taro: ready the weapon before moving into unchecked ground, when possible.
    if (hasMove && gGameExternalOptions.fAllowWalkingWithWeaponRaised &&
        !WeaponReady(soldier) && soldier->aiData.bLastAction != AI_ACTION_RAISE_GUN &&
        soldier->inv[HANDPOS].exists() && Item[soldier->inv[HANDPOS].usItem].usItemClass == IC_GUN &&
        !ItemIsRocketLauncher(soldier->inv[HANDPOS].usItem) && AIGunAmmo(soldier))
    {
        const UINT16 animation = PickSoldierReadyAnimation(soldier, FALSE, FALSE);
        if (animation != INVALID_ANIMATION && (!gfTurnBasedAI ||
            GetAPsToReadyWeapon(soldier, animation) + APBPConstants[AP_MINIMUM] <= soldier->bActionPoints))
        {
            soldier->aiData.usActionData = NOWHERE;
            TraceAIDecision(soldier, "PURSUIT_ACTION", "choice=ready_weapon");
            return AI_ACTION_RAISE_GUN;
        }
    }

    // Taro: in real time, a searcher already in cover can watch a nearby
    // teammate's active leg. Release the hold as soon as that leg ends.
    if (hasMove && !gfTurnBasedAI && loss.area && WeaponReady(soldier) &&
        AIGunAmmo(soldier) && AnyCoverAtSpot(soldier, soldier->sGridNo))
    {
        for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
        {
            const auto* ally = MercSlots[slot];
            if (!ally || ally == soldier || ally->ubID.i >= TOTAL_SOLDIERS ||
                ally->pathing.bLevel != soldier->pathing.bLevel ||
                ally->aiData.bAction != AI_ACTION_GET_CLOSER || !ally->aiData.bActionInProgress ||
                pursuitLosses[ally->ubID.i].area != loss.area)
                continue;
            const INT32 stop = ally->aiData.usActionData;
            if (TileIsOutOfBounds(stop) || PythSpacesAway(soldier->sGridNo, stop) > 12 ||
                !SoldierToVirtualSoldierLineOfSightTest(soldier, stop, soldier->pathing.bLevel,
                    ANIM_STAND, TRUE, CALC_FROM_WANTED_DIR))
                continue;

            soldier->aiData.usActionData = 500;
            TraceAIDecision(soldier, "PURSUIT_ACTION", "choice=cover_buddy buddy=%u stop=%d",
                static_cast<unsigned>(ally->ubID.i), stop);
            return AI_ACTION_WAIT;
        }
    }

    if (closingIn && canMove)
    {
        const int budget = gfTurnBasedAI ? soldier->bActionPoints : 48;
        const auto candidates = EstimatePursuitReach(soldier->sGridNo, loss.level, budget, 160, soldier);
        INT32 approach = NOWHERE;
        int best = (std::numeric_limits<int>::max)();
        for (const auto& candidate : candidates)
        {
            const INT32 grid = candidate.second;
            const int distance = PythSpacesAway(grid, lead.grid);
            if (grid == lead.grid || grid == soldier->sGridNo || distance >= distanceToLead ||
                PursuitStopClaimed(soldier, loss, grid) || Water(grid, loss.level) || InGas(soldier, grid))
                continue;
            const int score = 12 * max(0, distance - nearLeadDistance) + candidate.first -
                (AnyCoverAtSpot(soldier, grid) ? 8 : 0);
            if (score < best)
            {
                approach = grid;
                best = score;
            }
        }
        if (!TileIsOutOfBounds(approach))
        {
            const INT32 stop = InternalGoAsFarAsPossibleTowards(soldier, approach, 0, AI_ACTION_GET_CLOSER, 0);
            if (!TileIsOutOfBounds(stop) && stop != soldier->sGridNo && stop != lead.grid &&
                PythSpacesAway(stop, lead.grid) < distanceToLead && !PursuitStopClaimed(soldier, loss, stop))
            {
                loss.activeApproach = approach;
                loss.retries = 0;
                soldier->aiData.usActionData = stop;
                TraceAIDecision(soldier, "PURSUIT_ACTION", "choice=close_in lastSeen=%d stop=%d distance=%d",
                    lead.grid, stop, PythSpacesAway(stop, lead.grid));
                return AI_ACTION_GET_CLOSER;
            }
        }
    }

    if (TileIsOutOfBounds(loss.proposedStop) || PursuitStopClaimed(soldier, loss, loss.proposedStop))
    {
        if (soldier->pathing.bLevel != loss.level)
            return AI_ACTION_NONE;
        if (!canMove)
            return waitForSearch();

        for (const INT32 target : loss.approachTargets)
        {
            if (loss.inspected.count(target) || PursuitStopClaimed(soldier, loss, target, true))
                continue;
            const INT32 stop = InternalGoAsFarAsPossibleTowards(soldier, target, 0, AI_ACTION_GET_CLOSER, 0);
            if (TileIsOutOfBounds(stop) || stop == soldier->sGridNo || stop == lead.grid ||
                PursuitStopClaimed(soldier, loss, stop))
                continue;

            loss.activeApproach = target;
            loss.retries = 0;
            soldier->aiData.usActionData = stop;
            TraceAIDecision(soldier, "PURSUIT_ACTION", "choice=approach_unchecked stop=%d goal=%d", stop, target);
            return AI_ACTION_GET_CLOSER;
        }
        return waitForSearch();
    }

    if (soldier->sGridNo == loss.proposedStop)
    {
        if (TileIsOutOfBounds(loss.lookAt) || loss.lookAt == soldier->sGridNo)
            return waitForSearch();
        const UINT8 direction = GetDirectionFromGridNo(loss.lookAt, soldier);
        const UINT8 stance = gAnimControl[soldier->usAnimState].ubEndHeight;
        if (direction == soldier->ubDirection || !soldier->InternalIsValidStance(direction, stance) ||
            (gfTurnBasedAI && GetAPsToLook(soldier) > soldier->bActionPoints))
            return waitForSearch();

        soldier->aiData.usActionData = direction;
        TraceAIDecision(soldier, "PURSUIT_ACTION", "choice=look target=%d direction=%d",
            loss.lookAt, direction);
        return AI_ACTION_CHANGE_FACING;
    }

    if (!canMove)
        return waitForSearch();

    // Use the normal movement entry point so path validation and new sightings
    // can interrupt the search exactly as they do other AI movement.
    const INT32 stop = InternalGoAsFarAsPossibleTowards(soldier, loss.proposedStop, 0,
        AI_ACTION_GET_CLOSER, 0);
    if (TileIsOutOfBounds(stop) || stop == soldier->sGridNo || PursuitStopClaimed(soldier, loss, stop))
    {
        TraceAIDecision(soldier, "PURSUIT_ACTION", "choice=blocked stop=%d", loss.proposedStop);
        return waitForSearch();
    }
    loss.activeApproach = loss.proposedStop;
    loss.retries = 0;
    soldier->aiData.usActionData = stop;
    TraceAIDecision(soldier, "PURSUIT_ACTION", "choice=move stop=%d goal=%d", stop, loss.proposedStop);
    return AI_ACTION_GET_CLOSER;
}

// Taro: retain the sweep in either timing mode until sight is regained or
// an unresolved pursuit takes priority.
void AIRecordSweepNoiseSource(const SOLDIERTYPE* soldier, INT32 grid, INT8 level, bool excluded)
{
    if (soldier->ubID.i < TOTAL_SOLDIERS)
        privateSweepNoise[soldier->ubID.i] = {grid, level, static_cast<BOOLEAN>(excluded)};
}

void AIShareSweepNoiseSource(const SOLDIERTYPE* soldier, INT8 team)
{
    auto& report = publicSweepNoise[team];
    report = {};
    if (soldier && soldier->ubID.i < TOTAL_SOLDIERS)
        report = privateSweepNoise[soldier->ubID.i];
}

bool AIIgnoreSweepNoise(const SOLDIERTYPE* soldier, INT32 grid, INT8 level, bool shared)
{
    if (soldier->bTeam != ENEMY_TEAM || soldier->ubID.i >= TOTAL_SOLDIERS ||
        !SweepInCurrentSector() || sectorSweep.inspected[0].empty())
        return false;
    const auto& report = shared ? publicSweepNoise[soldier->bTeam] : privateSweepNoise[soldier->ubID.i];
    return report.excluded && report.grid == grid && report.level == level;
}

bool AIHasActiveSweep(const SOLDIERTYPE* soldier)
{
    if (soldier->bTeam != ENEMY_TEAM || soldier->ubID.i >= TOTAL_SOLDIERS ||
        !SweepInCurrentSector() || sectorSweep.inspected[0].empty())
        return false;
    const auto& searcher = sectorSweep.searchers[soldier->ubID.i];
    return !TileIsOutOfBounds(searcher.goal) || !TileIsOutOfBounds(searcher.investigation);
}

INT8 AIChooseSweepAction(SOLDIERTYPE* soldier, bool canMove)
{
    const INT8 level = soldier->pathing.bLevel;
    if (is_networked || soldier->bTeam != ENEMY_TEAM || soldier->ubID.i >= TOTAL_SOLDIERS ||
        !IS_MERC_BODY_TYPE(soldier) || soldier->IsZombie() || soldier->bCollapsed ||
        soldier->bBlindedCounter || soldier->aiData.bUnderFire || soldier->MercInWater() ||
        soldier->ubQuoteActionID || !TileIsOutOfBounds(soldier->sAbsoluteFinalDestination) ||
        soldier->aiData.bNextAction != AI_ACTION_NONE || level < 0 || level > 1 ||
        TileIsOutOfBounds(soldier->sGridNo))
        return AI_ACTION_NONE;

    if (HasVisiblePursuitContact(soldier))
        return AI_ACTION_NONE;

    bool completedPursuit = false;
    for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
    {
        auto* ally = MercSlots[slot];
        if (!ally || !ally->bActive || !ally->bInSector || ally->bTeam != soldier->bTeam ||
            ally->bSide != soldier->bSide || ally->stats.bLife < OKLIFE || ally->ubID.i >= TOTAL_SOLDIERS)
            continue;
        if (HasVisiblePursuitContact(ally))
            return AI_ACTION_NONE;
        const auto& loss = pursuitLosses[ally->ubID.i];
        const auto& lead = loss.location;
        if (TileIsOutOfBounds(lead.grid) || lead.sectorX != gWorldSectorX ||
            lead.sectorY != gWorldSectorY || lead.sectorZ != gbWorldSectorZ)
            continue;
        if (loss.Searched())
            completedPursuit = true;
        else if (IsActivePursuitTarget(lead.threat))
            return AI_ACTION_NONE;
    }

    if (!SweepInCurrentSector() || sectorSweep.inspected[0].empty())
    {
        if (!completedPursuit)
            return AI_ACTION_NONE;
        sectorSweep = {};
        sectorSweep.sectorX = gWorldSectorX;
        sectorSweep.sectorY = gWorldSectorY;
        sectorSweep.sectorZ = gbWorldSectorZ;
        for (INT8 z = 0; z <= 1; ++z)
        {
            auto& inspected = sectorSweep.inspected[z];
            inspected.assign(WORLD_MAX, 1);
            for (INT32 grid = 0; grid < WORLD_MAX; ++grid)
            {
                for (UINT8 direction = 0; direction < NUM_WORLD_DIRECTIONS; ++direction)
                {
                    if (NewGridNo(grid, DirectionInc(direction)) == grid)
                        continue;
                    const auto edge = gubWorldMovementCosts[grid][direction][z];
                    if ((edge < TRAVELCOST_DIRTROAD || edge > TRAVELCOST_DEBRIS) &&
                        !IS_TRAVELCOST_DOOR(edge))
                        continue;
                    inspected[grid] = 0;
                    sectorSweep.tiles[z].push_back(grid);
                    break;
                }
            }
            sectorSweep.remaining[z] = static_cast<unsigned>(sectorSweep.tiles[z].size());
        }
        TraceAIDecision(soldier, "SWEEP_PHASE", "status=started ground=%u roof=%u",
            sectorSweep.remaining[0], sectorSweep.remaining[1]);
    }

    auto& searcher = sectorSweep.searchers[soldier->ubID.i];
    auto& inspected = sectorSweep.inspected[level];
    const INT32 origin = soldier->sGridNo;
    const UINT8 stance = gAnimControl[soldier->usAnimState].ubEndHeight;
    if (searcher.level != level)
        searcher = {};
    if (searcher.observedGrid != origin || searcher.direction != soldier->ubDirection ||
        searcher.stance != stance)
    {
        searcher.observedGrid = origin;
        searcher.level = level;
        searcher.direction = soldier->ubDirection;
        searcher.stance = stance;
        const int range = MaxNormalDistanceVisible();
        const int x = origin % WORLD_COLS;
        const int y = origin / WORLD_COLS;
        unsigned gained = 0;
        for (int row = max(0, y - range); row <= min(WORLD_MAX / WORLD_COLS - 1, y + range); ++row)
        {
            for (int col = max(0, x - range); col <= min(WORLD_COLS - 1, x + range); ++col)
            {
                const INT32 grid = row * WORLD_COLS + col;
                if (!inspected[grid] && (grid == origin ||
                    SoldierToVirtualSoldierLineOfSightTest(soldier, grid, level,
                        ANIM_CROUCH, TRUE, CALC_FROM_WANTED_DIR)))
                {
                    inspected[grid] = 1;
                    ++gained;
                }
            }
        }
        sectorSweep.remaining[level] -= gained;
        if (gained)
            TraceAIDecision(soldier, "SWEEP_COVERAGE", "level=%d gained=%u remaining=%u zone=%d",
                level, gained, sectorSweep.remaining[level], searcher.zone);
    }

    // Taro: filter roof destinations by the movement component underfoot.
    // Vision may inspect another roof, while a movement goal stays on this roof.
    std::vector<UINT8> connectedRoof;
    if (level == 1)
    {
        connectedRoof.resize(WORLD_MAX);
        for (const auto& entry : EstimatePursuitReach(origin, level, 3 * WORLD_MAX, WORLD_MAX))
            connectedRoof[entry.second] = 1;
    }
    const auto reachableLevel = [&](INT32 grid)
    {
        return !TileIsOutOfBounds(grid) && (level == 0 || connectedRoof[grid]);
    };
    if (!reachableLevel(searcher.goal) || inspected[searcher.goal])
        searcher.goal = NOWHERE;
    if (!reachableLevel(searcher.investigation))
        searcher.investigation = NOWHERE;
    if (!canMove || soldier->aiData.bOrders == STATIONARY)
        return AI_ACTION_NONE;

    // Taro: investigate current noise reports without replacing the sweep goal.
    const UINT32 now = GetJA2Clock();
    auto& investigated = sectorSweep.investigated[level];
    const INT32 privateNoise = soldier->aiData.ubNoiseVolume && soldier->bNoiseLevel == level &&
        !AIIgnoreSweepNoise(soldier, soldier->aiData.sNoiseGridno, level, false)
        ? soldier->aiData.sNoiseGridno : NOWHERE;
    const INT32 publicNoise = gubPublicNoiseVolume[soldier->bTeam] && gbPublicNoiseLevel[soldier->bTeam] == level &&
        !AIIgnoreSweepNoise(soldier, gsPublicNoiseGridNo[soldier->bTeam], level, true)
        ? gsPublicNoiseGridNo[soldier->bTeam] : NOWHERE;
    if (TileIsOutOfBounds(searcher.investigation))
    {
        // Taro: prefer the nearer report if this soldier can respond to both.
        INT32 reports[] = {privateNoise, publicNoise};
        if (!TileIsOutOfBounds(publicNoise) && (TileIsOutOfBounds(privateNoise) ||
            PythSpacesAway(origin, publicNoise) < PythSpacesAway(origin, privateNoise)))
            std::swap(reports[0], reports[1]);
        for (const INT32 noise : reports)
        {
            if (!reachableLevel(noise) ||
                (searcher.blockedInvestigation == noise && now - searcher.blockedInvestigationAt < 20000u))
                continue;
            const auto checked = investigated.find(noise);
            if (checked != investigated.end() && now - checked->second < 20000u)
                continue;
            // Taro: each grid/level is a separate assignment. Compare only
            // available soldiers who received this report.
            bool assignedElsewhere = false;
            const int distance = PythSpacesAway(origin, noise);
            for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
            {
                auto* ally = MercSlots[slot];
                if (!ally || ally == soldier || !ally->bActive || !ally->bInSector ||
                    ally->bTeam != soldier->bTeam || ally->bSide != soldier->bSide ||
                    ally->stats.bLife < OKLIFE || ally->bCollapsed || ally->ubID.i >= TOTAL_SOLDIERS ||
                    ally->pathing.bLevel != level || TileIsOutOfBounds(ally->sGridNo) ||
                    !IS_MERC_BODY_TYPE(ally) || ally->IsZombie() || ally->bBlindedCounter ||
                    ally->aiData.bUnderFire || ally->MercInWater() || ally->ubQuoteActionID ||
                    ally->aiData.bOrders == STATIONARY || !TileIsOutOfBounds(ally->sAbsoluteFinalDestination))
                    continue;

                const auto& other = sectorSweep.searchers[ally->ubID.i];
                if (other.level == level && !TileIsOutOfBounds(other.investigation))
                {
                    if (other.investigation == noise)
                    {
                        assignedElsewhere = true;
                        break;
                    }
                    continue;
                }
                if (other.level == level && other.blockedInvestigation == noise &&
                    now - other.blockedInvestigationAt < 20000u)
                    continue;
                if (noise != publicNoise && !(ally->aiData.ubNoiseVolume &&
                    ally->bNoiseLevel == level && ally->aiData.sNoiseGridno == noise &&
                    !AIIgnoreSweepNoise(ally, noise, level, false)))
                    continue;

                const int otherDistance = PythSpacesAway(ally->sGridNo, noise);
                if (otherDistance < distance || (otherDistance == distance && ally->ubID.i < soldier->ubID.i))
                {
                    assignedElsewhere = true;
                    break;
                }
            }
            if (!assignedElsewhere)
            {
                searcher.investigation = noise;
                TraceAIDecision(soldier, "SWEEP_INVESTIGATE", "status=started grid=%d resumeGoal=%d distance=%d",
                    noise, searcher.goal, distance);
                break;
            }
        }
    }

    INT32 noise = searcher.investigation;
    if (!TileIsOutOfBounds(noise) &&
        (noise == origin || (PythSpacesAway(origin, noise) < 6 &&
            SoldierToVirtualSoldierLineOfSightTest(soldier, noise, level,
                ANIM_CROUCH, TRUE, CALC_FROM_WANTED_DIR))))
    {
        investigated[noise] = now;
        if (privateNoise == noise)
        {
            soldier->aiData.sNoiseGridno = NOWHERE;
            soldier->aiData.ubNoiseVolume = 0;
        }
        searcher.investigation = NOWHERE;
        TraceAIDecision(soldier, "SWEEP_INVESTIGATE", "status=checked_empty grid=%d resumeGoal=%d",
            noise, searcher.goal);
        noise = NOWHERE;
    }
    if (!sectorSweep.remaining[level] && TileIsOutOfBounds(noise) &&
        (level == 0 || !sectorSweep.remaining[0]))
        return AI_ACTION_NONE;

    // Taro: use configured sight distance for cohesion, independent of walls.
    const int supportRange = MaxNormalDistanceVisible();
    std::vector<SOLDIERTYPE*> teammates;
    for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
    {
        auto* ally = MercSlots[slot];
        if (ally && ally != soldier && ally->bActive && ally->bInSector &&
            ally->bTeam == soldier->bTeam && ally->bSide == soldier->bSide &&
            ally->stats.bLife >= OKLIFE && !ally->bCollapsed && ally->pathing.bLevel == level &&
            ally->ubID.i < TOTAL_SOLDIERS && !TileIsOutOfBounds(ally->sGridNo))
            teammates.push_back(ally);
    }
    // Taro: keep a ground buddy for this sweep. An unpaired soldier searches
    // solo until an eligible unassigned teammate is nearby.
    constexpr bool useSweepBuddyTeams = true;
    const auto availableSearcher = [](SOLDIERTYPE* ally)
    {
        return ally->aiData.bOrders != STATIONARY && !ally->ubQuoteActionID &&
            TileIsOutOfBounds(ally->sAbsoluteFinalDestination) &&
            IS_MERC_BODY_TYPE(ally) && !ally->IsZombie() && !ally->MercInWater();
    };
    SOLDIERTYPE* buddy = nullptr;
    if (useSweepBuddyTeams && level == 0)
    {
        int nearest = supportRange + 1;
        for (auto* ally : teammates)
        {
            if (!availableSearcher(ally) || ally->bBlindedCounter)
                continue;
            const auto& other = sectorSweep.searchers[ally->ubID.i];
            if (searcher.buddy == static_cast<int>(ally->ubID.i) &&
                other.buddy == static_cast<int>(soldier->ubID.i))
            {
                buddy = ally;
                break;
            }
            if (searcher.zone >= 0 || other.zone >= 0 || other.buddy >= 0)
                continue;
            const int distance = PythSpacesAway(origin, ally->sGridNo);
            if (distance < nearest)
            {
                nearest = distance;
                buddy = ally;
            }
        }
        if (buddy && searcher.buddy != static_cast<int>(buddy->ubID.i))
        {
            searcher.buddy = static_cast<int>(buddy->ubID.i);
            auto& other = sectorSweep.searchers[buddy->ubID.i];
            other.level = level;
            other.buddy = static_cast<int>(soldier->ubID.i);
        }
    }
    if (!buddy)
        searcher.buddy = -1;

    const auto supportDistance = [&](INT32 grid)
    {
        int distance = WORLD_MAX;
        for (const auto* ally : teammates)
            distance = min(distance, static_cast<int>(PythSpacesAway(grid, ally->sGridNo)));
        return distance;
    };

    // Taro: allow ready walking when the engine and AP budget support it.
    if (gGameExternalOptions.fAllowWalkingWithWeaponRaised && !WeaponReady(soldier) &&
        soldier->aiData.bLastAction != AI_ACTION_RAISE_GUN && soldier->inv[HANDPOS].exists() &&
        Item[soldier->inv[HANDPOS].usItem].usItemClass == IC_GUN &&
        !ItemIsRocketLauncher(soldier->inv[HANDPOS].usItem) && AIGunAmmo(soldier))
    {
        const UINT16 animation = PickSoldierReadyAnimation(soldier, FALSE, FALSE);
        if (animation != INVALID_ANIMATION && (!gfTurnBasedAI ||
            GetAPsToReadyWeapon(soldier, animation) + APBPConstants[AP_MINIMUM] <= soldier->bActionPoints))
        {
            soldier->aiData.usActionData = NOWHERE;
            TraceAIDecision(soldier, "SWEEP_ACTION", "choice=ready_weapon");
            return AI_ACTION_RAISE_GUN;
        }
    }

    if (!TileIsOutOfBounds(noise))
    {
        const UINT8 direction = GetDirectionFromGridNo(noise, soldier);
        if (PythSpacesAway(origin, noise) < 6 && direction != soldier->ubDirection &&
            (!gfTurnBasedAI || GetAPsToLook(soldier) <= soldier->bActionPoints) &&
            soldier->InternalIsValidStance(direction, stance) &&
            SoldierToVirtualSoldierLineOfSightTest(soldier, noise, level,
                ANIM_CROUCH, TRUE, CALC_FROM_ALL_DIRS))
        {
            soldier->aiData.usActionData = direction;
            return AI_ACTION_CHANGE_FACING;
        }
        const INT32 stop = InternalGoAsFarAsPossibleTowards(soldier, noise, 0, AI_ACTION_GET_CLOSER, 0);
        if (!TileIsOutOfBounds(stop) && stop != origin)
        {
            soldier->aiData.usActionData = stop;
            TraceAIDecision(soldier, "SWEEP_INVESTIGATE", "status=move grid=%d stop=%d", noise, stop);
            return AI_ACTION_GET_CLOSER;
        }
        if (gfTurnBasedAI && soldier->bActionPoints < soldier->bInitialActionPoints)
        {
            soldier->aiData.usActionData = NOWHERE;
            return AI_ACTION_END_TURN;
        }
        searcher.blockedInvestigation = noise;
        searcher.blockedInvestigationAt = now;
        searcher.investigation = NOWHERE;
        TraceAIDecision(soldier, "SWEEP_INVESTIGATE", "status=unreachable grid=%d resumeGoal=%d",
            noise, searcher.goal);
    }

    // Taro: a covered searcher watches a nearby teammate's movement lane.
    // Turn-based watch roles alternate for each lower/higher ID pairing.
    if (WeaponReady(soldier) && AIGunAmmo(soldier) && AnyCoverAtSpot(soldier, origin))
    {
        for (auto* ally : teammates)
        {
            const auto& other = sectorSweep.searchers[ally->ubID.i];
            if ((buddy && ally != buddy) || other.level != level ||
                TileIsOutOfBounds(other.goal) || inspected[other.goal] ||
                PythSpacesAway(origin, ally->sGridNo) > supportRange)
                continue;
            const bool moving = ally->aiData.bAction == AI_ACTION_GET_CLOSER && ally->aiData.bActionInProgress;
            const bool watchTurn = (soldier->ubID.i < ally->ubID.i) == (enemyMovementTurn % 2 == 0);
            if (gfTurnBasedAI ? (!watchTurn || searcher.lastWatchTurn == enemyMovementTurn) : !moving)
                continue;
            const INT32 watched = moving ? ally->aiData.usActionData : other.goal;
            if (TileIsOutOfBounds(watched) || watched == origin ||
                !SoldierToVirtualSoldierLineOfSightTest(soldier, watched, level,
                    ANIM_CROUCH, TRUE, CALC_FROM_ALL_DIRS))
                continue;
            const UINT8 direction = GetDirectionFromGridNo(watched, soldier);
            if (direction != soldier->ubDirection)
            {
                if ((!gfTurnBasedAI || GetAPsToLook(soldier) <= soldier->bActionPoints) &&
                    soldier->InternalIsValidStance(direction, stance))
                {
                    soldier->aiData.usActionData = direction;
                    TraceAIDecision(soldier, "SWEEP_ACTION", "choice=face_buddy_lane buddy=%u lane=%d",
                        static_cast<unsigned>(ally->ubID.i), watched);
                    return AI_ACTION_CHANGE_FACING;
                }
                continue;
            }
            searcher.lastWatchTurn = enemyMovementTurn;
            soldier->aiData.usActionData = gfTurnBasedAI ? NOWHERE : 500;
            TraceAIDecision(soldier, "SWEEP_ACTION", "choice=watch_buddy buddy=%u lane=%d",
                static_cast<unsigned>(ally->ubID.i), watched);
            return gfTurnBasedAI ? AI_ACTION_END_TURN : AI_ACTION_WAIT;
        }
    }

    // Taro: allow movement through the previous tile without selecting it
    // as another sweep stop. Looking back remains a valid observation.
    const INT32 previousStop = searcher.lastMoveStop == origin ? searcher.lastMoveOrigin : NOWHERE;
    const auto tryGoal = [&](INT32 goal) -> INT8
    {
        const UINT8 direction = GetDirectionFromGridNo(goal, soldier);
        if (direction != soldier->ubDirection && (!gfTurnBasedAI || GetAPsToLook(soldier) <= soldier->bActionPoints) &&
            soldier->InternalIsValidStance(direction, stance) &&
            SoldierToVirtualSoldierLineOfSightTest(soldier, goal, level, ANIM_CROUCH, TRUE, CALC_FROM_ALL_DIRS))
        {
            searcher.goal = goal;
            soldier->aiData.usActionData = direction;
            TraceAIDecision(soldier, "SWEEP_ACTION", "choice=look goal=%d direction=%d", goal, direction);
            return AI_ACTION_CHANGE_FACING;
        }

        // Mark the goal during path planning so the normal search movement
        // mode is used when estimating and dispatching this leg.
        searcher.goal = goal;
        const INT32 reachable = InternalGoAsFarAsPossibleTowards(soldier, goal, 0, AI_ACTION_GET_CLOSER, 0);
        if (!TileIsOutOfBounds(reachable) && reachable != origin)
        {
            // Taro: inspect the affordable route prefix for a covered stop.
            // Prefer enough progress to avoid stopping at every isolated tile.
            INT32 stop = reachable == previousStop ? NOWHERE : reachable;
            INT32 tile = origin;
            int bestScore = (std::numeric_limits<int>::min)();
            for (unsigned step = soldier->pathing.usPathIndex; step < soldier->pathing.usPathDataSize &&
                step < MAX_PATH_LIST_SIZE; ++step)
            {
                const auto direction = soldier->pathing.usPathingData[step];
                if (direction >= NUM_WORLD_DIRECTIONS)
                    break;
                const INT32 next = NewGridNo(tile, DirectionInc(static_cast<UINT8>(direction)));
                if (next == tile || TileIsOutOfBounds(next))
                    break;
                tile = next;
                const int progress = static_cast<int>(step - soldier->pathing.usPathIndex + 1);
                if (tile != previousStop && (tile == reachable || progress >= 2) &&
                    NewOKDestination(soldier, tile, TRUE, level))
                {
                    const int separation = teammates.empty() ? 0 : max(0, supportDistance(tile) - supportRange);
                    const int score = progress * 2 + (AnyCoverAtSpot(soldier, tile) ? 12 : 0) -
                        separation * 4;
                    if (score >= bestScore)
                    {
                        stop = tile;
                        bestScore = score;
                    }
                }
                if (tile == reachable)
                    break;
            }
            if (TileIsOutOfBounds(stop))
            {
                soldier->pathing.bPathStored = FALSE;
                searcher.goal = NOWHERE;
                searcher.blocked[goal] = now;
                TraceAIDecision(soldier, "SWEEP_ACTION", "choice=avoid_reverse goal=%d previous=%d",
                    goal, previousStop);
                return AI_ACTION_NONE;
            }
            if (stop != reachable)
                soldier->pathing.bPathStored = FALSE;
            searcher.lastMoveOrigin = origin;
            searcher.lastMoveStop = stop;
            soldier->aiData.usActionData = stop;
            TraceAIDecision(soldier, "SWEEP_ACTION", "choice=move goal=%d stop=%d level=%d covered=%d buddyDistance=%d",
                goal, stop, level, static_cast<int>(AnyCoverAtSpot(soldier, stop)),
                teammates.empty() ? -1 : supportDistance(stop));
            return AI_ACTION_GET_CLOSER;
        }
        searcher.goal = NOWHERE;
        searcher.blocked[goal] = now;
        return AI_ACTION_NONE;
    };

    // Taro: share vision across boundaries, but reserve each ground zone for
    // one team. Zones are geometric so they also work on wilderness maps.
    constexpr int zoneWidth = 24;
    const int zoneColumns = (WORLD_COLS + zoneWidth - 1) / zoneWidth;
    const auto zoneOf = [&](INT32 grid)
    {
        return (grid / WORLD_COLS / zoneWidth) * zoneColumns + (grid % WORLD_COLS) / zoneWidth;
    };
    if (level == 0)
    {
        auto* partner = buddy ? &sectorSweep.searchers[buddy->ubID.i] : nullptr;
        if (partner && partner->zone >= 0 && searcher.zone != partner->zone)
        {
            searcher.zone = partner->zone;
            searcher.goal = NOWHERE;
        }

        const bool zoneHasWork = searcher.zone >= 0 &&
            std::any_of(sectorSweep.tiles[0].begin(), sectorSweep.tiles[0].end(), [&](INT32 grid)
            {
                return !inspected[grid] && zoneOf(grid) == searcher.zone;
            });
        if (!zoneHasWork)
        {
            if (searcher.zone >= 0)
                TraceAIDecision(soldier, "SWEEP_ZONE", "status=complete zone=%d", searcher.zone);
            searcher.zone = -1;
            searcher.goal = NOWHERE;
            if (partner)
            {
                partner->zone = -1;
                partner->goal = NOWHERE;
            }

            std::vector<int> reserved;
            for (auto* ally : teammates)
            {
                const auto& other = sectorSweep.searchers[ally->ubID.i];
                if (ally != buddy && availableSearcher(ally) && other.zone >= 0)
                    reserved.push_back(other.zone);
            }

            int bestDistance = WORLD_MAX;
            for (const INT32 grid : sectorSweep.tiles[0])
            {
                if (inspected[grid])
                    continue;
                const int zone = zoneOf(grid);
                if (std::find(reserved.begin(), reserved.end(), zone) != reserved.end())
                    continue;
                const auto deferred = searcher.deferredZones.find(zone);
                if (deferred != searcher.deferredZones.end() && now - deferred->second < 15000u)
                    continue;
                const int distance = PythSpacesAway(origin, grid);
                if (distance < bestDistance)
                {
                    bestDistance = distance;
                    searcher.zone = zone;
                }
            }
            searcher.failedZoneSearches = 0;
            if (partner)
            {
                partner->zone = searcher.zone;
                partner->failedZoneSearches = 0;
            }
            if (searcher.zone >= 0)
                TraceAIDecision(soldier, "SWEEP_ZONE", "status=assigned zone=%d buddy=%d", searcher.zone, searcher.buddy);
        }
    }

    if (!TileIsOutOfBounds(searcher.goal))
    {
        const INT8 action = tryGoal(searcher.goal);
        if (action != AI_ACTION_NONE)
        {
            searcher.failedZoneSearches = 0;
            return action;
        }
    }

    // Taro: keep closest unchecked goals, penalizing areas already assigned
    // to teammates. Try a bounded number of paths on each decision.
    constexpr unsigned candidatesPerDecision = 8;
    using SweepCandidate = std::pair<int, INT32>;
    std::priority_queue<SweepCandidate> candidates;
    std::vector<INT32> claims;
    for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
    {
        const auto* ally = MercSlots[slot];
        if (!ally || ally == soldier || !ally->bActive || !ally->bInSector ||
            ally->bTeam != soldier->bTeam || ally->bSide != soldier->bSide ||
            ally->stats.bLife < OKLIFE || ally->ubID.i >= TOTAL_SOLDIERS)
            continue;
        const auto& other = sectorSweep.searchers[ally->ubID.i];
        if (other.level == level && !TileIsOutOfBounds(other.goal) && !inspected[other.goal])
            claims.push_back(other.goal);
    }
    for (const INT32 grid : sectorSweep.tiles[level])
    {
        if (inspected[grid] || !reachableLevel(grid) || (level == 0 && zoneOf(grid) != searcher.zone) ||
            std::find(claims.begin(), claims.end(), grid) != claims.end())
            continue;
        const auto blocked = searcher.blocked.find(grid);
        if (blocked != searcher.blocked.end() && now - blocked->second < 15000u)
            continue;
        int score = PythSpacesAway(origin, grid) * 4;
        if (!teammates.empty())
            score += max(0, supportDistance(grid) - supportRange) * 4;
        for (const INT32 claim : claims)
            score += max(0, 8 - PythSpacesAway(grid, claim)) * 4;
        candidates.emplace(score, grid);
        if (candidates.size() > candidatesPerDecision)
            candidates.pop();
    }
    std::vector<SweepCandidate> ranked;
    while (!candidates.empty())
    {
        ranked.push_back(candidates.top());
        candidates.pop();
    }
    for (auto it = ranked.rbegin(); it != ranked.rend(); ++it)
    {
        const INT8 action = tryGoal(it->second);
        if (action != AI_ACTION_NONE)
        {
            searcher.failedZoneSearches = 0;
            return action;
        }
    }

    const bool roofHasLocalWork = level == 1 &&
        std::any_of(sectorSweep.tiles[1].begin(), sectorSweep.tiles[1].end(), [&](INT32 grid)
        {
            return connectedRoof[grid] && !inspected[grid];
        });
    if (level == 1 && sectorSweep.remaining[0] &&
        (!roofHasLocalWork || ++searcher.failedZoneSearches >= 2))
    {
        // Taro: a disconnected roof cannot reach other roof candidates.
        const INT32 descent = FindClosestClimbPoint(soldier, FALSE);
        if (!TileIsOutOfBounds(descent))
        {
            if (descent == origin && (!gfTurnBasedAI ||
                GetAPsToClimbRoof(soldier, FALSE) <= soldier->bActionPoints))
            {
                TraceAIDecision(soldier, "SWEEP_ZONE", "status=climb_down grid=%d", descent);
                soldier->aiData.usActionData = origin;
                return AI_ACTION_CLIMB_ROOF;
            }
            if (descent != origin)
            {
                const INT32 stop = InternalGoAsFarAsPossibleTowards(soldier, descent, 0,
                    AI_ACTION_MOVE_TO_CLIMB, 0);
                if (!TileIsOutOfBounds(stop) && stop != origin)
                {
                    TraceAIDecision(soldier, "SWEEP_ZONE", "status=approach_descent grid=%d stop=%d", descent, stop);
                    soldier->aiData.usActionData = stop;
                    return AI_ACTION_MOVE_TO_CLIMB;
                }
            }
        }
    }
    if (level == 0 && searcher.zone >= 0 &&
        (!gfTurnBasedAI || soldier->bActionPoints >= soldier->bInitialActionPoints) &&
        ++searcher.failedZoneSearches >= 3)
    {
        const int zone = searcher.zone;
        searcher.deferredZones[zone] = now;
        searcher.zone = -1;
        if (buddy)
        {
            auto& partner = sectorSweep.searchers[buddy->ubID.i];
            partner.deferredZones[zone] = now;
            partner.zone = -1;
            partner.goal = NOWHERE;
        }
        TraceAIDecision(soldier, "SWEEP_ZONE", "status=deferred zone=%d reason=no_reachable_candidate", zone);
    }
    TraceAIDecision(soldier, "SWEEP_ACTION", "choice=no_reachable_candidate level=%d remaining=%u zone=%d",
        level, sectorSweep.remaining[level], searcher.zone);
    soldier->aiData.usActionData = gfTurnBasedAI ? NOWHERE : 500;
    return gfTurnBasedAI ? AI_ACTION_END_TURN : AI_ACTION_WAIT;
}

// Taro: after repeated rejection, let the normal pathfinder make one
// same-level move toward the disturbance without the optional Seek rules.
INT8 AITryUnstallSeek(SOLDIERTYPE* soldier, INT32 goal, INT8 level)
{
    if (is_networked || soldier->ubID.i >= TOTAL_SOLDIERS || soldier->bTeam != ENEMY_TEAM ||
        !IS_MERC_BODY_TYPE(soldier) || soldier->IsZombie() || soldier->bCollapsed ||
        soldier->aiData.bUnderFire || soldier->MercInWater() || soldier->ubQuoteActionID ||
        soldier->aiData.bOrders == STATIONARY || soldier->aiData.bNextAction != AI_ACTION_NONE ||
        !TileIsOutOfBounds(soldier->sAbsoluteFinalDestination) ||
        TileIsOutOfBounds(goal) || level != soldier->pathing.bLevel || HasVisiblePursuitContact(soldier))
        return AI_ACTION_NONE;

    auto& stall = stalledSeeks[soldier->ubID.i];
    const UINT32 now = GetJA2Clock();
    const auto restart = [&]()
    {
        stall = {soldier->sGridNo, soldier->pathing.bLevel, static_cast<INT16>(gWorldSectorX),
            static_cast<INT16>(gWorldSectorY), static_cast<INT8>(gbWorldSectorZ),
            gfTurnBasedAI != FALSE, enemyMovementTurn, now};
    };
    if (!SameStalledSeekPosition(stall, soldier) || stall.turnBased != (gfTurnBasedAI != FALSE))
    {
        restart();
        return AI_ACTION_NONE;
    }

    constexpr unsigned stalledTurns = 2;
    constexpr UINT32 stalledMs = 30000;
    if (gfTurnBasedAI ? enemyMovementTurn - stall.turn < stalledTurns : now - stall.time < stalledMs)
        return AI_ACTION_NONE;

    const INT32 stop = InternalGoAsFarAsPossibleTowards(soldier, goal, GetAPsCrouch(soldier, TRUE),
        AI_ACTION_GET_CLOSER, 0);
    restart();
    if (TileIsOutOfBounds(stop) || stop == soldier->sGridNo || Water(stop, level) || InGas(soldier, stop))
    {
        TraceAIDecision(soldier, "SEEK_STALL", "status=blocked goal=%d stop=%d", goal, stop);
        return AI_ACTION_NONE;
    }
    soldier->aiData.usActionData = stop;
    TraceAIDecision(soldier, "SEEK_STALL", "status=move mode=%s goal=%d stop=%d",
        gfTurnBasedAI ? "turnbased" : "realtime", goal, stop);
    return AI_ACTION_GET_CLOSER;
}

// Taro: try one local contact check before red alert gives up and patrols.
INT8 AITryReacquireRecentContact(SOLDIERTYPE* soldier, INT32 preferredThreat)
{
    if (!gfTurnBasedAI || is_networked || soldier->bTeam != ENEMY_TEAM ||
        soldier->ubID.i >= TOTAL_SOLDIERS || !IS_MERC_BODY_TYPE(soldier) ||
        soldier->IsZombie() || soldier->pathing.bLevel != 0 || soldier->bCollapsed ||
        soldier->bBlindedCounter || soldier->aiData.bUnderFire || soldier->MercInWater() ||
        soldier->ubQuoteActionID || !TileIsOutOfBounds(soldier->sAbsoluteFinalDestination) ||
        FindAIUsableObjClass(soldier, IC_GUN) != HANDPOS || !AIGunAmmo(soldier))
        return AI_ACTION_NONE;

    auto& attempt = recentReacquire[soldier->ubID.i];
    if (attempt.grid != NOWHERE && attempt.turn == enemyMovementTurn &&
        attempt.sectorX == gWorldSectorX && attempt.sectorY == gWorldSectorY && attempt.sectorZ == gbWorldSectorZ)
        return AI_ACTION_NONE;

    constexpr int shiftRadius = 4;
    const INT32 start = soldier->sGridNo;
    const int gunRange = AIGunRange(soldier);
    INT32 threat = NOWHERE;
    INT8 threatLevel = -1;
    int nearest = gunRange + shiftRadius + 1;
    for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
    {
        const SOLDIERTYPE* opponent = MercSlots[slot];
        if (!opponent || opponent->bSide == soldier->bSide || CONSIDERED_NEUTRAL(soldier, opponent) ||
            !opponent->bInSector || opponent->stats.bLife < OKLIFE)
            continue;
        const INT8 knowledge = PersonalKnowledge(soldier, opponent->ubID);
        if (knowledge != SEEN_THIS_TURN && knowledge != SEEN_LAST_TURN && knowledge != SEEN_2_TURNS_AGO)
            continue;
        const INT32 grid = KnownPersonalLocation(soldier, opponent->ubID);
        const INT8 level = KnownPersonalLevel(soldier, opponent->ubID);
        if (TileIsOutOfBounds(grid) || level < 0 || level > 1 || grid == start ||
            (!TileIsOutOfBounds(preferredThreat) && PythSpacesAway(grid, preferredThreat) > 2))
            continue;
        const int distance = PythSpacesAway(start, grid);
        if (distance < nearest)
        {
            nearest = distance;
            threat = grid;
            threatLevel = level;
        }
    }
    if (TileIsOutOfBounds(threat))
        return AI_ACTION_NONE;

    const int shotAP = MinAPsToAttack(soldier, threat, ADDTURNCOST, 0, TRUE);
    if (shotAP <= 0 || shotAP >= soldier->bActionPoints)
        return AI_ACTION_NONE;

    SetAIRouteThreat(soldier, threat, threatLevel);
    attempt = {threat, enemyMovementTurn, gWorldSectorX, gWorldSectorY, gbWorldSectorZ};
    const UINT8 direction = GetDirectionFromGridNo(threat, soldier);
    const auto currentStance = gAnimControl[soldier->usAnimState].ubEndHeight;
    if (direction != soldier->ubDirection && nearest <= gunRange &&
        shotAP + GetAPsToLook(soldier) <= soldier->bActionPoints &&
        soldier->InternalIsValidStance(direction, currentStance) &&
        SoldierToVirtualSoldierLineOfSightTest(soldier, threat, threatLevel, ANIM_STAND, TRUE, CALC_FROM_ALL_DIRS))
    {
        soldier->aiData.usActionData = direction;
        TraceAIDecision(soldier, "RED_REACQUIRE", "choice=face threat=%d direction=%u shotAP=%d",
            threat, static_cast<unsigned>(direction), shotAP);
        return AI_ACTION_CHANGE_FACING;
    }

    const int startX = start % WORLD_COLS;
    const int startY = start / WORLD_COLS;
    const int weaponRange = GetModifiedGunRange(soldier->inv[HANDPOS].usItem);
    // Taro: check for a usable firing stance even if the starting tile already has cover.
    const AIFiringCover request{threat, threatLevel, shotAP, 115, weaponRange, true, shiftRadius};
    auto& visibility = GetRouteVisibility(soldier);
    INT32 bestGrid = NOWHERE;
    int bestStance = -1;
    std::pair<int, int> bestRank = {101, soldier->bActionPoints + 1};
    for (int y = max(0, startY - shiftRadius); y <= min(WORLD_MAX / WORLD_COLS - 1, startY + shiftRadius); ++y)
    {
        for (int x = max(0, startX - shiftRadius); x <= min(WORLD_COLS - 1, startX + shiftRadius); ++x)
        {
            const INT32 grid = y * WORLD_COLS + x;
            if (grid == start || grid == soldier->pathing.sBlackList ||
                !NewOKDestination(soldier, grid, TRUE, 0) || Water(grid, 0) || InGas(soldier, grid))
                continue;
            const int stance = ChooseAIFiringCoverStance(soldier, grid, ANIM_STAND, soldier->bActionPoints, request);
            if (stance < 0)
                continue;
            const auto incoming = visibility.ProjectileExposure(grid, 0, stance);
            if (!incoming.sampledContacts || incoming.worstCTGT > maxCoverApproachCTGT)
                continue;
            const auto leg = FindProtectedCoverPath(soldier, grid, static_cast<UINT8>(stance), shotAP);
            if (leg.tiles.empty())
                continue;
            const auto rank = std::make_pair(incoming.worstCTGT, leg.movementAP);
            if (rank < bestRank)
            {
                bestRank = rank;
                bestGrid = grid;
                bestStance = stance;
            }
        }
    }
    if (bestGrid == NOWHERE)
    {
        TraceAIDecision(soldier, "RED_REACQUIRE", "choice=no_protected_lane threat=%d shotAP=%d", threat, shotAP);
        return AI_ACTION_NONE;
    }

    AIPlanCoverStance(soldier, bestGrid, static_cast<UINT8>(bestStance), AI_ACTION_TAKE_COVER, shotAP);
    soldier->aiData.usActionData = bestGrid;
    TraceAIDecision(soldier, "RED_REACQUIRE", "choice=shift threat=%d stop=%d stance=%d shotAP=%d",
        threat, bestGrid, bestStance, shotAP);
    return AI_ACTION_TAKE_COVER;
}

// Taro: compare both ends and reserve enough AP to climb immediately.
bool AIHasShelteredRoofApproach(SOLDIERTYPE* soldier, INT32 ground, INT32 landing)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS || TileIsOutOfBounds(ground) || TileIsOutOfBounds(landing))
        return false;
    auto& visibility = GetRouteVisibility(soldier);
    if (visibility.CountVisible(ground, 0, ANIM_STAND))
        return false;
    // Taro: the ascent stays concealed, but a visible landing can still give projectile cover.
    if (visibility.CountVisible(landing, 1, ANIM_STAND))
    {
        const auto landingExposure = visibility.ProjectileExposure(landing, 1, ANIM_STAND);
        if (!landingExposure.sampledContacts || landingExposure.worstCTGT > maxCoverApproachCTGT)
            return false;
    }
    const int climbAP = GetAPsToClimbRoof(soldier, FALSE);
    if (ground == soldier->sGridNo)
        return soldier->bActionPoints >= climbAP;
    return !FindProtectedCoverPath(soldier, ground, ANIM_STAND, climbAP, true).tiles.empty();
}

void AIPlanShelteredRoofApproach(SOLDIERTYPE* soldier, INT32 ground)
{
    if (soldier->ubID.i < TOTAL_SOLDIERS)
        safeMovementStops[soldier->ubID.i] = {ground, AI_ACTION_MOVE_TO_CLIMB, ANIM_STAND, false, true,
            GetAPsToClimbRoof(soldier, FALSE)};
}

bool AIHasProtectedCoverPath(SOLDIERTYPE* soldier, INT32 grid, UINT8 stance, int shotAP)
{
    return !FindProtectedCoverPath(soldier, grid, stance, shotAP).tiles.empty();
}

// Taro: predict where a contact could first see the cover tile without moving
// either soldier or altering the engine's live paths.
static INT32 PredictCoverApproachTile(const SOLDIERTYPE* soldier, INT32 threat, INT8 level)
{
    if (level != soldier->pathing.bLevel || level < 0 || level > 1)
        return threat;

    const UINT8 stance = gAnimControl[soldier->usAnimState].ubEndHeight;
    const FLOAT height = stance == ANIM_PRONE ? PRONE_LOS_POS :
        (stance == ANIM_CROUCH ? CROUCHED_LOS_POS : STANDING_LOS_POS);
    const int sightRange = MaxNormalDistanceVisible();

    // Orthogonal steps cost two units and diagonal steps cost three.
    // Limit the prediction to a nearby approach and bound its search cost.
    constexpr int maxApproachCost = 32;
    constexpr unsigned maxExpandedTiles = 768;
    using ApproachEntry = std::pair<int, INT32>;
    std::priority_queue<ApproachEntry, std::vector<ApproachEntry>, std::greater<ApproachEntry>> open;
    std::unordered_map<INT32, int> costs;
    open.emplace(0, threat);
    costs.emplace(threat, 0);
    unsigned expanded = 0;
    while (!open.empty() && expanded < maxExpandedTiles)
    {
        const auto entry = open.top();
        open.pop();
        const INT32 grid = entry.second;
        if (entry.first != costs.at(grid))
            continue;
        ++expanded;

        if (LocationToLocationLineOfSightTest(grid, level, soldier->sGridNo, level, TRUE,
            sightRange, STANDING_LOS_POS, height))
            return grid;

        for (UINT8 direction = 0; direction < NUM_WORLD_DIRECTIONS; ++direction)
        {
            const INT32 next = NewGridNo(grid, DirectionInc(direction));
            if (next == grid || next == soldier->sGridNo || TileIsOutOfBounds(next))
                continue;
            const auto edge = gubWorldMovementCosts[next][direction][level];
            if (edge < TRAVELCOST_DIRTROAD || edge > TRAVELCOST_DEBRIS)
                continue;

            const int cost = entry.first + (direction % 2 == 0 ? 2 : 3);
            if (cost > maxApproachCost)
                continue;
            const auto old = costs.find(next);
            if (old != costs.end() && old->second <= cost)
                continue;
            costs[next] = cost;
            open.emplace(cost, next);
        }
    }
    return threat;
}

// Taro: preserve the ready walk when resuming the approach from this cover.
bool AIHasPreparedContactApproach(const SOLDIERTYPE* soldier)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS || soldier->pathing.bLevel != 0)
        return false;
    const auto& pos = contactPreparations[soldier->ubID.i].position;
    return pos.grid == soldier->sGridNo && enemyMovementTurn - pos.turn <= 1 &&
        pos.sectorX == gWorldSectorX && pos.sectorY == gWorldSectorY && pos.sectorZ == gbWorldSectorZ;
}

// Taro: spend spare AP turning and raising the gun while still behind cover.
static void QueueContactPreparation(SOLDIERTYPE* soldier)
{
    if (!gfTurnBasedAI || soldier->ubID.i >= TOTAL_SOLDIERS ||
        soldier->aiData.bNextAction != AI_ACTION_END_TURN ||
        soldier->aiData.bNewSituation == IS_NEW_SITUATION)
        return;
    auto& prep = contactPreparations[soldier->ubID.i];
    const auto& pos = prep.position;
    if (pos.grid != soldier->sGridNo || pos.turn != enemyMovementTurn ||
        pos.sectorX != gWorldSectorX || pos.sectorY != gWorldSectorY || pos.sectorZ != gbWorldSectorZ ||
        TileIsOutOfBounds(pos.threat))
        return;

    const UINT8 direction = GetDirectionFromGridNo(pos.threat, soldier);
    const UINT8 stance = gAnimControl[soldier->usAnimState].ubEndHeight;
    if (!prep.triedFacing && direction != soldier->ubDirection &&
        soldier->InternalIsValidStance(direction, stance) && GetAPsToLook(soldier) <= soldier->bActionPoints)
    {
        prep.triedFacing = true;
        soldier->aiData.bNextAction = AI_ACTION_CHANGE_FACING;
        soldier->aiData.usNextActionData = direction;
        TraceAIDecision(soldier, "BLACK_CONTACT_PREP", "action=face threat=%d direction=%d", pos.threat, direction);
    }
    else if (!prep.triedReady && direction == soldier->ubDirection && !WeaponReady(soldier) &&
        soldier->inv[HANDPOS].exists() && Item[soldier->inv[HANDPOS].usItem].usItemClass == IC_GUN)
    {
        const UINT16 animation = PickSoldierReadyAnimation(soldier, FALSE, FALSE);
        if (animation != INVALID_ANIMATION && GetAPsToReadyWeapon(soldier, animation) <= soldier->bActionPoints)
        {
            prep.triedReady = true;
            soldier->aiData.bNextAction = AI_ACTION_RAISE_GUN;
            TraceAIDecision(soldier, "BLACK_CONTACT_PREP", "action=raise threat=%d", pos.threat);
        }
    }
}

bool AITryStepBackFromContact(SOLDIERTYPE* soldier)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS || soldier->pathing.bLevel != 0)
        return false;

    auto& pending = interruptedAdvanceSteps[soldier->ubID.i];
    const auto step = pending;
    pending = {};
    if (step.threat != soldier->sGridNo || TileIsOutOfBounds(step.grid) ||
        step.turn != enemyMovementTurn || step.sectorX != gWorldSectorX ||
        step.sectorY != gWorldSectorY || step.sectorZ != gbWorldSectorZ ||
        SpacesAway(step.grid, soldier->sGridNo) != 1)
        return false;

    auto& visibility = GetRouteVisibility(soldier);
    const UINT8 currentStance = gAnimControl[soldier->usAnimState].ubEndHeight;
    const auto current = visibility.ProjectileExposure(soldier->sGridNo, 0, currentStance);
    if (!current.sampledContacts || current.worstCTGT <= maxCoverApproachCTGT)
        return false;

    // Taro: verify concealment, projectile protection and AP before stepping back.
    for (const UINT8 stance : {currentStance, static_cast<UINT8>(ANIM_CROUCH)})
    {
        if (visibility.CountVisible(step.grid, 0, stance))
            continue;
        const auto incoming = visibility.ProjectileExposure(step.grid, 0, stance);
        if (!incoming.sampledContacts || incoming.worstCTGT > maxCoverApproachCTGT ||
            !AIHasProtectedCoverPath(soldier, step.grid, stance, 0))
            continue;

        const auto closest = std::min_element(visibility.contacts.begin(), visibility.contacts.end(),
            [soldier](const RouteContact& lhs, const RouteContact& rhs)
            {
                return PythSpacesAway(soldier->sGridNo, lhs.grid) < PythSpacesAway(soldier->sGridNo, rhs.grid);
            });
        if (closest != visibility.contacts.end())
            contactPreparations[soldier->ubID.i] = {{step.grid, enemyMovementTurn,
                gWorldSectorX, gWorldSectorY, gbWorldSectorZ, closest->grid}};
        AIPlanCoverStance(soldier, step.grid, stance, AI_ACTION_TAKE_COVER, 0, true);
        soldier->aiData.usActionData = step.grid;
        TraceAIDecision(soldier, "BLACK_CONTACT_RETREAT", "status=chosen from=%d stop=%d incoming=%d stopIncoming=%d stance=%d",
            soldier->sGridNo, step.grid, current.worstCTGT, incoming.worstCTGT, stance);
        return true;
    }
    TraceAIDecision(soldier, "BLACK_CONTACT_RETREAT", "status=rejected from=%d stop=%d incoming=%d",
        soldier->sGridNo, step.grid, current.worstCTGT);
    return false;
}

// Taro: only start a black-alert flank when its first leg can reach concealment.
void AIRecordIncomingPressure(SOLDIERTYPE* soldier, SoldierID attacker, int damage, bool volley)
{
    if (!soldier || soldier->ubID.i >= TOTAL_SOLDIERS || soldier->bTeam != ENEMY_TEAM ||
        !IS_MERC_BODY_TYPE(soldier) || soldier->IsZombie() || soldier->stats.bLife < OKLIFE ||
        TileIsOutOfBounds(soldier->sGridNo) || is_networked ||
        !(gTacticalStatus.uiFlags & TURNBASED) || !(gTacticalStatus.uiFlags & INCOMBAT) ||
        attacker == NOBODY || attacker->bSide == soldier->bSide || CONSIDERED_NEUTRAL(soldier, attacker))
        return;
    auto& pressure = incomingPressure[soldier->ubID.i];
    if (!PressureApplies(pressure, soldier))
        pressure = {{soldier->sGridNo, enemyMovementTurn, gWorldSectorX, gWorldSectorY, gbWorldSectorZ},
            soldier->pathing.bLevel};

    pressure.position.turn = enemyMovementTurn;
    pressure.damage = min(100, pressure.damage + max(0, damage));
    pressure.volleys = min(10, pressure.volleys + static_cast<int>(volley));
    TraceAIDecision(soldier, "INCOMING_PRESSURE", "damage=%d totalDamage=%d volleys=%d attacker=%u",
        damage, pressure.damage, pressure.volleys, static_cast<unsigned>(attacker.i));
}

int AICoverPressure(const SOLDIERTYPE* soldier)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS || !gfTurnBasedAI || is_networked)
        return 0;
    const auto& pressure = incomingPressure[soldier->ubID.i];
    if (!PressureApplies(pressure, soldier))
        return 0;
    // Taro: a hard hit and sustained fire warrant a stronger response than a glancing hit.
    if (pressure.damage >= 20 || pressure.volleys >= 3)
        return 3;
    if (pressure.damage >= 8 || pressure.volleys >= 2)
        return 2;
    return pressure.damage > 0 ? 1 : 0;
}

bool AIFiredAtRecently(const SOLDIERTYPE* soldier, INT32 target)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS)
        return false;
    const auto& shot = recentGunfire[soldier->ubID.i];
    return shot.grid == target && shot.sectorX == gWorldSectorX && shot.sectorY == gWorldSectorY &&
        shot.sectorZ == gbWorldSectorZ && enemyMovementTurn - shot.turn <= 1;
}

// Taro: use the same flank waypoint during action selection and path dispatch.
INT32 AIRetainedFlankGoal(const SOLDIERTYPE* soldier, INT32 threat, INT8 action)
{
    if (!gfTurnBasedAI || soldier->ubID.i >= TOTAL_SOLDIERS || soldier->pathing.bLevel != 0)
        return NOWHERE;
    const auto& plan = flankObjectives[soldier->ubID.i];
    if (plan.action != action || plan.destination.threat != threat ||
        plan.destination.grid == soldier->sGridNo || !IsRecentCoverRecord(plan.destination))
        return NOWHERE;
    return plan.destination.grid;
}

bool AIHasConcealedFlankLeg(SOLDIERTYPE* soldier, INT32 goal, INT8 action)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS || soldier->pathing.bLevel != 0 ||
        soldier->bReverse || soldier->flags.fDelayedMovement || soldier->bCollapsed)
        return false;

    auto& visibility = GetRouteVisibility(soldier);
    if (visibility.contacts.empty())
        return false;

    const auto previousMode = soldier->usUIMovementMode;
    soldier->usUIMovementMode = DetermineMovementMode(soldier, action);
    // Taro: a new black-alert flank can start with a viable retreat even
    // when the flank waypoint cannot be approached directly this turn.
    SafeLeg leg;
    const auto& threat = routeTraceThreats[soldier->ubID.i];
    if (soldier->aiData.bAlertStatus == STATUS_BLACK && !AICheckIsFlanking(soldier) &&
        !TileIsOutOfBounds(threat.grid))
        leg = FindSafeGroundLeg(soldier, soldier->sGridNo, goal, visibility,
            soldier->bActionPoints, soldier->usAnimState, false, 0, nullptr, 0, false, true,
            false, NOWHERE, 1, false, false, NOWHERE, false, threat.grid);
    if (leg.tiles.empty())
        leg = FindSafeGroundLeg(soldier, soldier->sGridNo, goal, visibility,
            soldier->bActionPoints, soldier->usAnimState, false, 0, nullptr, 0, false, true);
    soldier->usUIMovementMode = previousMode;
    return !leg.tiles.empty();
}

int AIPeekReturnReserve(const SOLDIERTYPE* soldier)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS || !gfTurnBasedAI)
        return 0;
    const auto& peek = contactPeeks[soldier->ubID.i];
    return peek.turn == enemyMovementTurn && peek.exposed == soldier->sGridNo ? peek.returnAP : 0;
}

bool AIPeekAlreadyFired(const SOLDIERTYPE* soldier)
{
    return AIPeekReturnReserve(soldier) && contactPeeks[soldier->ubID.i].fired;
}

bool AITryReturnFromPeek(SOLDIERTYPE* soldier)
{
    if (!AIPeekReturnReserve(soldier))
        return false;
    auto& peek = contactPeeks[soldier->ubID.i];
    if (!AIHasProtectedCoverPath(soldier, peek.cover, peek.coverStance, 0))
        return false;
    soldier->aiData.usActionData = peek.cover;
    AIPlanCoverStance(soldier, peek.cover, peek.coverStance, AI_ACTION_TAKE_COVER, 0, true);
    TraceAIDecision(soldier, "ADVANCE_EXPOSURE", "status=return cover=%d afterShot=%d", peek.cover, static_cast<int>(peek.fired));
    if (!peek.fired)
        failedFiringMoves[soldier->ubID.i] = {peek.exposed, enemyMovementTurn,
            gWorldSectorX, gWorldSectorY, gbWorldSectorZ, peek.threat};
    peek = {};
    return true;
}

bool AIRecentlyFailedFiringPosition(const SOLDIERTYPE* soldier, INT32 grid, INT32 target)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS || TileIsOutOfBounds(target))
        return false;
    const auto& failed = failedFiringMoves[soldier->ubID.i];
    return failed.grid == grid && failed.threat == target && IsRecentCoverRecord(failed);
}

void AIRecordFiringMove(const SOLDIERTYPE* soldier, INT32 grid, INT32 target)
{
    if (soldier->ubID.i < TOTAL_SOLDIERS)
        plannedFiringMoves[soldier->ubID.i] = {grid, enemyMovementTurn,
            gWorldSectorX, gWorldSectorY, gbWorldSectorZ, target};
}

bool AIResolveFiringMove(SOLDIERTYPE* soldier, INT32 target, bool viable, bool urgent)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS)
        return false;
    auto& pending = plannedFiringMoves[soldier->ubID.i];
    const auto plan = pending;
    pending = {};
    if (plan.grid != soldier->sGridNo || !IsRecentCoverRecord(plan))
        return false;

    const bool fire = viable && !urgent && plan.threat == target;
    if (!fire)
        failedFiringMoves[soldier->ubID.i] = plan;
    TraceAIDecision(soldier, "BLACK_FIRING_MOVE", "status=%s stop=%d plannedTarget=%d target=%d reason=%s",
        fire ? "follow_through" : "failed", plan.grid, plan.threat, target,
        urgent ? "incoming_pressure" : !viable ? "no_viable_shot" : plan.threat != target ? "target_changed" : "ready");
    return fire;
}

void AIPlanCoverStance(SOLDIERTYPE* soldier, INT32 grid, UINT8 stance, INT8 afterAction, int shotAP, bool endTurn)
{
    // Taro: apply the stance on successful arrival or at the end of a shot.
    if (soldier->ubID.i < TOTAL_SOLDIERS)
        safeMovementStops[soldier->ubID.i] = {grid, afterAction, stance, endTurn,
            afterAction == AI_ACTION_TAKE_COVER, shotAP};
}

int AIStanceAfterFire(SOLDIERTYPE* soldier)
{
    if (soldier->ubID.i >= TOTAL_SOLDIERS)
        return -1;

    const auto current = gAnimControl[soldier->usAnimState].ubEndHeight;
    auto& visibility = GetRouteVisibility(soldier);
    const auto base = visibility.ProjectileExposure(soldier->sGridNo, soldier->pathing.bLevel, current);
    if (!base.sampledContacts)
        return -1;

    int best = -1;
    int bestExposure = base.worstCTGT - 15;
    for (const UINT8 stance : {static_cast<UINT8>(ANIM_CROUCH), static_cast<UINT8>(ANIM_PRONE)})
    {
        if (stance >= current || !IsValidStance(soldier, stance))
            continue;
        const auto next = visibility.ProjectileExposure(soldier->sGridNo, soldier->pathing.bLevel, stance);
        if (next.sampledContacts && next.worstCTGT <= bestExposure &&
            (best < 0 || next.worstCTGT < bestExposure))
        {
            best = stance;
            bestExposure = next.worstCTGT;
        }
    }
    return best;
}

bool TryAIProtectedSeek(SOLDIERTYPE* soldier, INT32 goal)
{
    // Taro: a failed long path can still have a reachable protected local stop.
    if (!gfTurnBasedAI || is_networked || soldier->bTeam != ENEMY_TEAM ||
        !IS_MERC_BODY_TYPE(soldier) || soldier->ubID.i >= TOTAL_SOLDIERS ||
        soldier->pathing.bLevel != 0 || soldier->bCollapsed || soldier->bReverse ||
        soldier->MercInWater() || soldier->ubQuoteActionID || soldier->flags.fDelayedMovement ||
        soldier->flags.fNoAPToFinishMove || soldier->aiData.bNextAction != AI_ACTION_NONE ||
        !TileIsOutOfBounds(soldier->sAbsoluteFinalDestination) || TileIsOutOfBounds(goal) ||
        Water(goal, 0))
        return false;

    auto& visibility = GetRouteVisibility(soldier);
    if (visibility.contacts.empty())
        return false;
    const auto previousMode = soldier->usUIMovementMode;
    soldier->usUIMovementMode = DetermineMovementMode(soldier, AI_ACTION_SEEK_OPPONENT);
    const SafeLeg leg = FindSafeGroundLeg(soldier, soldier->sGridNo, goal, visibility,
        soldier->bActionPoints, soldier->usAnimState, false, 0, nullptr, 0, true);
    soldier->usUIMovementMode = previousMode;
    const bool protectedStop = !leg.tiles.empty() && (leg.concealed ||
        (leg.stopProjectile.sampledContacts && leg.stopProjectile.worstCTGT == 0));
    if (!protectedStop)
    {
        TraceAIDecision(soldier, "PROTECTED_SEEK", "status=rejected goal=%d reason=no_protected_stop", goal);
        return false;
    }

    soldier->aiData.usActionData = goal;
    routeTraceThreats[soldier->ubID.i].protectedSeek = true;
    TraceAIDecision(soldier, "PROTECTED_SEEK", "status=selected goal=%d previewStop=%d", goal, leg.tiles.front());
    return true;
}

bool AssignAIAdvanceToContact(SOLDIERTYPE* soldier, INT32 threatGrid, INT8 threatLevel, bool advanceChosen)
{
    if (!gfTurnBasedAI || is_networked || soldier->bTeam != ENEMY_TEAM ||
        soldier->ubID.i >= TOTAL_SOLDIERS || TileIsOutOfBounds(threatGrid) ||
        threatLevel < 0 || threatLevel > 1)
        return false;

    if (advanceSectorX != gWorldSectorX || advanceSectorY != gWorldSectorY || advanceSectorZ != gbWorldSectorZ)
    {
        advanceAssignments.clear();
        advanceSectorX = gWorldSectorX;
        advanceSectorY = gWorldSectorY;
        advanceSectorZ = gbWorldSectorZ;
    }

    int contactId = -1;
    for (const auto& contact : GetRouteVisibility(soldier).contacts)
    {
        if (contact.id >= 0 && contact.grid == threatGrid && contact.level == threatLevel)
        {
            contactId = contact.id;
            break;
        }
    }

    const auto sameContact = [&](const AdvanceAssignment& candidate)
    {
        if (contactId >= 0 && candidate.contact >= 0)
            return contactId == candidate.contact;
        return candidate.grid == threatGrid && candidate.level == threatLevel;
    };
    const int soldierId = soldier->ubID.i;
    const auto isSoldier = [soldierId](const AdvanceOwner& owner) { return owner.id == soldierId; };
    for (auto& previous : advanceAssignments)
    {
        if (sameContact(previous))
            continue;

        const auto owner = std::find_if(previous.owners.begin(), previous.owners.end(), isSoldier);
        if (owner != previous.owners.end())
        {
            previous.owners.erase(owner);
            TraceAIDecision(soldier, "ADVANCE_ASSIGN", "status=released reason=contact_changed threat=%d", previous.grid);
        }
    }
    auto assignment = std::find_if(advanceAssignments.begin(), advanceAssignments.end(), sameContact);
    if (assignment == advanceAssignments.end())
    {
        advanceAssignments.push_back({threatGrid, threatLevel, contactId, {}});
        assignment = advanceAssignments.end() - 1;
    }
    assignment->grid = threatGrid;
    assignment->level = threatLevel;
    if (contactId >= 0)
        assignment->contact = contactId;

    SOLDIERTYPE* target = assignment->contact >= 0 ? MercPtrs[assignment->contact] : nullptr;
    std::vector<std::pair<int, int>> candidates;
    unsigned groupSize = 0;
    for (UINT32 slot = 0; slot < guiNumMercSlots; ++slot)
    {
        SOLDIERTYPE* candidate = MercSlots[slot];
        if (!candidate || candidate->bTeam != ENEMY_TEAM || candidate->ubID.i >= TOTAL_SOLDIERS)
            continue;

        const int id = candidate->ubID.i;
        if (!CanJoinAdvanceGroup(candidate))
        {
            TraceAIDecision(soldier, "ADVANCE_GROUP",
                "candidate=%d contact=%d excluded=ineligible alert=%d life=%d orders=%d usableGunSlot=%d loaded=%d",
                id, assignment->contact, candidate->aiData.bAlertStatus, candidate->stats.bLife,
                candidate->aiData.bOrders, FindAIUsableObjClass(candidate, IC_GUN), AIGunAmmo(candidate));
            continue;
        }
        if (candidate != soldier)
        {
            if (target)
            {
                // Taro: retain members who still know this contact when their closest contact changes.
                if (Knowledge(candidate, target->ubID) == NOT_HEARD_OR_SEEN ||
                    TileIsOutOfBounds(KnownLocation(candidate, target->ubID)))
                {
                    TraceAIDecision(soldier, "ADVANCE_GROUP", "candidate=%d contact=%d excluded=no_contact_position",
                        id, assignment->contact);
                    continue;
                }
            }
            else
            {
                const auto& threat = routeTraceThreats[id];
                if (threat.grid != threatGrid || threat.level != threatLevel)
                    continue;
            }
        }

        const auto assignedElsewhere = std::any_of(advanceAssignments.begin(), advanceAssignments.end(),
            [&](const AdvanceAssignment& other)
            {
                return &other != &*assignment && std::any_of(other.owners.begin(), other.owners.end(),
                    [id](const AdvanceOwner& owner) { return owner.id == id; });
            });
        if (assignedElsewhere)
            continue;

        ++groupSize;
        if (!AICheckIsFlanking(candidate))
            candidates.emplace_back(PythSpacesAway(candidate->sGridNo, threatGrid), id);
    }

    // Taro: one advance slot per pair. Keep the extra soldier free to flank in an odd group.
    const unsigned advanceSlots = groupSize / 2;
    auto& owners = assignment->owners;
    owners.erase(std::remove_if(owners.begin(), owners.end(), [&](const AdvanceOwner& owner)
    {
        return std::none_of(candidates.begin(), candidates.end(),
            [&](const std::pair<int, int>& candidate) { return candidate.second == owner.id; });
    }), owners.end());
    if (owners.size() > advanceSlots)
        owners.resize(advanceSlots);

    // Taro: fill vacancies by distance, giving a stalled owner another try only after the alternatives.
    const int failedOwner = assignment->failedOwner;
    std::sort(candidates.begin(), candidates.end(), [failedOwner](const std::pair<int, int>& left,
        const std::pair<int, int>& right)
    {
        if ((left.second == failedOwner) != (right.second == failedOwner))
            return right.second == failedOwner;
        return left < right;
    });
    for (const auto& candidate : candidates)
    {
        if (owners.size() >= advanceSlots)
            break;
        if (std::none_of(owners.begin(), owners.end(),
            [&](const AdvanceOwner& owner) { return owner.id == candidate.second; }))
            owners.push_back({candidate.second});
    }

    const bool assigned = std::any_of(owners.begin(), owners.end(), isSoldier);
    // Taro: slots guide the initial flank split and do not veto a chosen advance.
    routeTraceThreats[soldierId].advanceToContact = assigned || advanceChosen;
    TraceAIDecision(soldier, "ADVANCE_ASSIGN", "threat=%d contact=%d group=%u slots=%u filled=%u assigned=%d",
        threatGrid, assignment->contact, groupSize, advanceSlots, static_cast<unsigned>(owners.size()),
        static_cast<int>(assigned));
    return assigned || advanceChosen;
}

void SetAIRouteThreat(const SOLDIERTYPE* soldier, INT32 grid, INT8 level)
{
    if (soldier->ubID.i < TOTAL_SOLDIERS)
    {
        auto& previousThreat = routeTraceThreats[soldier->ubID.i];
        if (routeVisibility.owner == soldier && (previousThreat.grid != grid || previousThreat.level != level))
            routeVisibility.owner = nullptr;
        previousThreat = {grid, level};
    }
}

ScopedAIPathExposure::ScopedAIPathExposure(const SOLDIERTYPE* soldier, INT8 action, INT32 planningGoal)
    : previous(exposurePathSoldier)
{
    exposurePathSoldier = nullptr;
    if (gfTurnBasedAI && soldier->bTeam == ENEMY_TEAM && IS_MERC_BODY_TYPE(soldier) &&
        soldier->ubID.i < TOTAL_SOLDIERS &&
        (action == AI_ACTION_SEEK_OPPONENT || action == AI_ACTION_FLANK_LEFT || action == AI_ACTION_FLANK_RIGHT))
        exposurePathSoldier = soldier;
}

ScopedAIPathExposure::~ScopedAIPathExposure()
{
    exposurePathSoldier = previous;
}

int AIPathVisibleContactCount(SOLDIERTYPE* soldier, INT32 grid, INT8 level, UINT16 movementMode)
{
    if (soldier != exposurePathSoldier)
        return 0;

    return GetRouteVisibility(soldier).CountVisible(grid, level, gAnimControl[movementMode].ubHeight);
}

void TraceAIDecision(const SOLDIERTYPE* soldier, const char* stage, const char* format, ...)
{
    if (std::FILE* file = OpenAITraceForSoldier(soldier->ubID.i))
    {
        std::fprintf(file, "JA2 AI DECISION id=%u grid=%d level=%d ap=%d decision=%u stage=%s ",
            static_cast<unsigned>(soldier->ubID.i), static_cast<int>(soldier->sGridNo),
            static_cast<int>(soldier->pathing.bLevel), static_cast<int>(soldier->bActionPoints), AITraceDecisionId(soldier->ubID.i), stage);
        va_list args;
        va_start(args, format);
        std::vfprintf(file, format, args);
        va_end(args);
        EndAITraceRecord(file);
    }
}

void TraceAISighting(const SOLDIERTYPE* observer, SoldierID target,
    INT32 targetGrid, INT8 targetLevel, INT8 previous)
{
    // Taro: reacquisition supersedes the shared estimate for this contact.
    if (observer->bTeam == ENEMY_TEAM)
    {
        // Taro: the sight trace also reports bystanders. Only a live hostile
        // changes the area's sweep coverage.
        const SOLDIERTYPE* contact = target != NOBODY && target.i < TOTAL_SOLDIERS ? MercPtrs[target.i] : nullptr;
        if (contact && contact->bActive && contact->bInSector && contact->stats.bLife >= OKLIFE &&
            contact->bSide != observer->bSide && !CONSIDERED_NEUTRAL(observer, contact) &&
            !CONSIDERED_NEUTRAL(contact, observer) && previous != SEEN_CURRENTLY &&
            !TileIsOutOfBounds(targetGrid) && SweepInCurrentSector() && !sectorSweep.inspected[0].empty())
        {
            // Taro: this contact can have moved locally while sweep is paused.
            // Reopen only the surrounding search area, including both levels.
            constexpr int resetRadius = 37;
            unsigned reopened = 0;
            for (INT8 level = 0; level <= 1; ++level)
            {
                auto& inspected = sectorSweep.inspected[level];
                for (const INT32 grid : sectorSweep.tiles[level])
                {
                    if (inspected[grid] && PythSpacesAway(grid, targetGrid) <= resetRadius)
                    {
                        inspected[grid] = 0;
                        ++sectorSweep.remaining[level];
                        ++reopened;
                    }
                }
            }
            for (auto& searcher : sectorSweep.searchers)
                searcher.observedGrid = NOWHERE;
            TraceAIDecision(observer, "SWEEP_PHASE", "status=contact_found contact=%u grid=%d radius=%d reopened=%u",
                static_cast<unsigned>(target.i), targetGrid, resetRadius, reopened);
        }
        for (auto& loss : pursuitLosses)
        {
            const auto& lead = loss.location;
            if (lead.threat == static_cast<INT32>(target.i) && lead.sectorX == gWorldSectorX &&
                lead.sectorY == gWorldSectorY && lead.sectorZ == gbWorldSectorZ)
                loss = {};
        }
    }
    if (std::FILE* file = OpenAITraceForSoldier(observer->ubID.i))
    {
        std::fprintf(file, "JA2 AI SIGHT id=%u grid=%d level=%d ap=%d action=%d data=%d target=%u targetGrid=%d targetLevel=%d previous=%d newSituation=%d",
            static_cast<unsigned>(observer->ubID.i), static_cast<int>(observer->sGridNo),
            static_cast<int>(observer->pathing.bLevel), static_cast<int>(observer->bActionPoints),
            static_cast<int>(observer->aiData.bAction), static_cast<int>(observer->aiData.usActionData),
            static_cast<unsigned>(target.i), static_cast<int>(targetGrid), static_cast<int>(targetLevel),
            static_cast<int>(previous), static_cast<int>(observer->aiData.bNewSituation));
        EndAITraceRecord(file);
    }
}

static void ResetTacticalAIState()
{
    sectorSweep = {};
    for (auto& report : privateSweepNoise)
        report = {};
    for (auto& report : publicSweepNoise)
        report = {};
    // Taro: saves without an AI trailer start with fresh mod state.
    routeVisibility.owner = nullptr;
    exposurePathSoldier = nullptr;
    enemyMovementTurn = 0;
    for (auto& stall : stalledSeeks)
        stall = {};
    advanceSectorX = 0;
    advanceSectorY = 0;
    advanceSectorZ = -1;
    advanceAssignments.clear();
    for (auto& value : safeMovementStops)
        value = {};
    for (auto& value : interruptedAdvanceSteps)
        value = {};
    for (auto& value : contactPreparations)
        value = {};
    for (auto& exit : recentCoverExits)
        exit = {};
    for (auto& shot : recentGunfire)
        shot = {};
    for (auto& pair : buddyTeams)
        pair = {};
    for (auto& attempt : recentReacquire)
        attempt = {};
    for (auto& loss : pursuitLosses)
        loss = {};
    for (auto& detour : recentCautiousDetours)
        detour = {};
    for (auto& plan : plannedFiringMoves)
        plan = {};
    for (auto& failed : failedFiringMoves)
        failed = {};
    for (auto& move : lastCoverMoves)
        move = {};
    for (auto& objective : flankObjectives)
        objective = {};
    for (auto& pressure : incomingPressure)
        pressure = {};
    for (auto& peek : contactPeeks)
        peek = {};
    for (auto& stage : contactPeekStages)
        stage = {};
    for (auto& threat : routeTraceThreats)
        threat = {};
}

namespace
{
    // Taro: this optional, versioned trailer follows the vanilla save payload.
    // Read errors in the trailer can fall back to fresh AI state.
    constexpr UINT32 tacticalAIMagic = 0x53494154; // TAIS
    constexpr UINT32 tacticalAISchema = 3;

    UINT32 TacticalAIChecksum(const CHAR8* data, size_t size)
    {
        UINT32 hash = 2166136261u;
        for (size_t i = 0; i < size; ++i)
            hash = (hash ^ static_cast<unsigned char>(data[i])) * 16777619u;
        return hash;
    }

    struct TacticalAIArchive
    {
        bool reading = false;
        bool ok = true;
        const CHAR8* data = nullptr;
        size_t remaining = 0;
        std::vector<CHAR8> output;

        template<typename T>
        void Field(T& value)
        {
            static_assert(std::is_trivially_copyable_v<T>);
            if (!ok)
                return;
            if (reading)
            {
                if (sizeof(value) > remaining)
                {
                    ok = false;
                    return;
                }
                std::memcpy(&value, data, sizeof(value));
                data += sizeof(value);
                remaining -= sizeof(value);
            }
            else
            {
                const auto* first = reinterpret_cast<const CHAR8*>(&value);
                output.insert(output.end(), first, first + sizeof(value));
            }
        }

        template<typename... T>
        void Fields(T&... values)
        {
            (Field(values), ...);
        }

        UINT32 Count(size_t size, UINT32 limit)
        {
            UINT32 count = static_cast<UINT32>(size);
            Field(count);
            if (count > limit)
                ok = false;
            return ok ? count : 0;
        }

        template<typename T>
        void List(std::vector<T>& values, UINT32 limit)
        {
            const UINT32 count = Count(values.size(), limit);
            if (reading && ok)
                values.resize(count);
            if (ok)
                for (auto& value : values)
                    Field(value);
        }

        void TileSet(std::unordered_map<INT32, bool>& tiles)
        {
            std::vector<INT32> keys;
            if (!reading)
                for (const auto& tile : tiles)
                    keys.push_back(tile.first);
            List(keys, pursuitMaxTiles);
            if (reading && ok)
                for (const INT32 grid : keys)
                    tiles.emplace(grid, true);
        }
    };

    // Taro: save cooldown ages so loading can rebase them onto the new game clock.
    template<typename Key>
    void TransferSweepCooldowns(TacticalAIArchive& archive, std::unordered_map<Key, UINT32>& cooldowns,
        UINT32 now, UINT32 duration)
    {
        if (archive.reading)
        {
            const UINT32 count = archive.Count(0, WORLD_MAX);
            for (UINT32 i = 0; i < count && archive.ok; ++i)
            {
                Key key{};
                UINT32 age = 0;
                archive.Fields(key, age);
                if (!archive.ok || key < 0 || key >= WORLD_MAX || age >= duration ||
                    !cooldowns.emplace(key, now - age).second)
                    archive.ok = false;
            }
        }
        else
        {
            UINT32 count = 0;
            for (const auto& entry : cooldowns)
                if (now - entry.second < duration)
                    ++count;
            archive.Count(count, WORLD_MAX);
            for (const auto& entry : cooldowns)
            {
                UINT32 age = now - entry.second;
                if (age < duration)
                {
                    Key key = entry.first;
                    archive.Fields(key, age);
                }
            }
        }
    }

    bool TransferSweepState(TacticalAIArchive& archive)
    {
        auto& sweep = sectorSweep;
        const UINT32 now = GetJA2Clock();
        archive.Fields(sweep.sectorX, sweep.sectorY, sweep.sectorZ);
        for (INT8 level = 0; level <= 1; ++level)
        {
            auto& inspected = sweep.inspected[level];
            auto& tiles = sweep.tiles[level];
            archive.List(inspected, WORLD_MAX);
            archive.List(tiles, WORLD_MAX);
            if (!archive.ok || (inspected.empty() ? !tiles.empty() : inspected.size() != WORLD_MAX))
                return false;
            if (archive.reading)
            {
                // Coverage totals are derived from the validated tile lists.
                std::vector<UINT8> seen(inspected.size());
                unsigned remaining = 0;
                for (const INT32 grid : tiles)
                {
                    if (grid < 0 || grid >= WORLD_MAX || seen[grid] || inspected[grid] > 1)
                        return false;
                    seen[grid] = 1;
                    if (!inspected[grid])
                        ++remaining;
                }
                for (size_t grid = 0; grid < inspected.size(); ++grid)
                    if (!seen[grid] && inspected[grid] != 1)
                        return false;
                sweep.remaining[level] = remaining;
            }
            TransferSweepCooldowns(archive, sweep.investigated[level], now, 20000u);
        }
        if (sweep.inspected[0].empty() != sweep.inspected[1].empty())
            return false;

        const auto validGrid = [](INT32 grid) { return grid == NOWHERE || (grid >= 0 && grid < WORLD_MAX); };
        for (auto& searcher : sweep.searchers)
        {
            archive.Fields(searcher.observedGrid, searcher.level, searcher.direction, searcher.stance,
                searcher.goal, searcher.buddy, searcher.zone, searcher.failedZoneSearches,
                searcher.lastMoveOrigin, searcher.lastMoveStop, searcher.investigation,
                searcher.blockedInvestigation, searcher.lastWatchTurn);
            UINT32 blockedAge = archive.reading ? 0u : (std::min<UINT32>)(now - searcher.blockedInvestigationAt, 20000u);
            archive.Field(blockedAge);
            if (!archive.ok || searcher.level < -1 || searcher.level > 1 ||
                searcher.direction >= NUM_WORLD_DIRECTIONS ||
                searcher.buddy < -1 || searcher.buddy >= TOTAL_SOLDIERS ||
                searcher.zone < -1 || searcher.zone >= WORLD_MAX || blockedAge > 20000u ||
                !validGrid(searcher.observedGrid) || !validGrid(searcher.goal) ||
                !validGrid(searcher.lastMoveOrigin) || !validGrid(searcher.lastMoveStop) ||
                !validGrid(searcher.investigation) || !validGrid(searcher.blockedInvestigation))
                return false;
            if (archive.reading)
                searcher.blockedInvestigationAt = now - blockedAge;

            TransferSweepCooldowns(archive, searcher.deferredZones, now, 15000u);
            TransferSweepCooldowns(archive, searcher.blocked, now, 15000u);
        }

        // Include noise provenance even if Sweep had not started at save time.
        for (auto& report : privateSweepNoise)
            archive.Fields(report.grid, report.level, report.excluded);
        for (auto& report : publicSweepNoise)
            archive.Fields(report.grid, report.level, report.excluded);
        return archive.ok;
    }

    bool TransferTacticalAIState(TacticalAIArchive& archive)
    {
        UINT32 magic = tacticalAIMagic;
        UINT32 schema = tacticalAISchema;
        archive.Fields(magic, schema);
        if (!archive.ok || magic != tacticalAIMagic || schema == 0 || schema > tacticalAISchema)
            return false;

        archive.Fields(enemyMovementTurn, advanceSectorX, advanceSectorY, advanceSectorZ,
            safeMovementStops, routeTraceThreats, recentCoverExits, recentGunfire, buddyTeams,
            recentReacquire, interruptedAdvanceSteps, contactPreparations, recentCautiousDetours,
            flankObjectives, plannedFiringMoves, failedFiringMoves, lastCoverMoves,
            incomingPressure, contactPeeks, contactPeekStages);
        if (!archive.ok)
            return false;

        const UINT32 assignmentCount = archive.Count(advanceAssignments.size(), WORLD_MAX);
        if (archive.reading && archive.ok)
            advanceAssignments.resize(assignmentCount);
        for (auto& assignment : advanceAssignments)
        {
            archive.Fields(assignment.grid, assignment.level, assignment.contact, assignment.failedOwner);
            archive.List(assignment.owners, TOTAL_SOLDIERS);
            if (!archive.ok)
                return false;
        }

        std::vector<std::shared_ptr<PursuitArea>> areas;
        if (!archive.reading)
            for (const auto& loss : pursuitLosses)
                if (loss.area && std::find(areas.begin(), areas.end(), loss.area) == areas.end())
                    areas.push_back(loss.area);
        const UINT32 areaCount = archive.Count(areas.size(), TOTAL_SOLDIERS);
        if (!archive.ok)
            return false;
        if (archive.reading)
        {
            areas.resize(areaCount);
            for (auto& area : areas)
                area = std::make_shared<PursuitArea>();
        }
        for (const auto& area : areas)
        {
            archive.Fields(area->expandedTurns, area->searched);
            const UINT32 tileCount = archive.Count(area->possible.size(), pursuitMaxTiles);
            if (!archive.ok || area->expandedTurns > pursuitMaxTurns)
                return false;
            if (archive.reading)
                area->possible.resize(tileCount);
            for (auto& tile : area->possible)
            {
                archive.Fields(tile.first, tile.second);
                if (!archive.ok || tile.first < 0 || tile.first > pursuitMaxMovementCost ||
                    TileIsOutOfBounds(tile.second))
                    return false;
            }
        }
        for (auto& loss : pursuitLosses)
        {
            archive.Fields(loss.location, loss.level, loss.elapsedRealTime, loss.realTime,
                loss.searching, loss.proposedStop, loss.lookAt, loss.watchRecordedAtTurn);
            if (schema >= 2)
                archive.Field(loss.approached);
            archive.List(loss.approachTargets, 6);
            archive.TileSet(loss.watched);
            archive.TileSet(loss.inspected);
            UINT32 index = areaCount;
            if (!archive.reading && loss.area)
                index = static_cast<UINT32>(std::find(areas.begin(), areas.end(), loss.area) - areas.begin());
            archive.Field(index);
            if (!archive.ok || index > areaCount || loss.elapsedRealTime > pursuitMaxElapsedMs)
                return false;
            if (archive.reading && index < areaCount)
                loss.area = areas[index];
        }
        return archive.ok && (schema < 3 || TransferSweepState(archive));
    }
}

bool SaveTacticalAIState(HWFILE file)
{
    TacticalAIArchive archive;
    if (!TransferTacticalAIState(archive))
        return false;
    UINT32 checksum = TacticalAIChecksum(archive.output.data(), archive.output.size());
    archive.Field(checksum);
    const UINT32 size = static_cast<UINT32>(archive.output.size());
    UINT32 written = 0;
    return FileWrite(file, archive.output.data(), size, &written) && written == size;
}

void LoadTacticalAIState(const CHAR8* data, UINT32 bytes)
{
    ResetTacticalAIState();
    if (bytes < sizeof(UINT32))
        return;
    UINT32 magic = 0;
    std::memcpy(&magic, data, sizeof(magic));
    if (magic != tacticalAIMagic)
        return;

    // Taro: validate the optional payload before restoring any runtime state.
    if (bytes < 3 * sizeof(UINT32))
        return;
    const size_t payloadSize = bytes - sizeof(UINT32);
    UINT32 checksum = 0;
    std::memcpy(&checksum, data + payloadSize, sizeof(checksum));
    if (checksum != TacticalAIChecksum(data, payloadSize))
    {
        DebugMsg(TOPIC_JA2, DBG_LEVEL_3, "Taro: tactical AI trailer checksum mismatch, using fresh AI state");
        return;
    }

    TacticalAIArchive archive;
    archive.reading = true;
    archive.data = data;
    archive.remaining = payloadSize;
    if (!TransferTacticalAIState(archive) || archive.remaining != 0)
    {
        ResetTacticalAIState();
        DebugMsg(TOPIC_JA2, DBG_LEVEL_3, "Taro: tactical AI trailer unreadable, using fresh AI state");
    }
}

void TraceAILoadedSave(int slot)
{
    // Taro: restart elapsed-time sampling after loading the battle.
    routeVisibility.owner = nullptr;
    const UINT32 now = GetJA2Clock();
    for (auto& loss : pursuitLosses)
        loss.sampledAt = now;

    if (AITraceSoldier() == -1)
        return;

    std::memset(traceDecisionBySoldier, 0, sizeof(traceDecisionBySoldier));
    if (std::FILE* file = OpenAITrace())
    {
        std::fprintf(file, "\n--- JA2 AI SAVE LOADED slot=%d ---\n", slot);
        std::fclose(file);
    }
}

BOOLEAN gfLogsEnabled = TRUE;

void DebugAI( INT8 bMsgType, SOLDIERTYPE *pSoldier, STR szOutput, INT8 bAction )
{
	FILE*	DebugFile;
	CHAR8	msg[1024];
	CHAR8	buf[1024];

	if (!gfLogsEnabled || pSoldier == nullptr)
		return;

	memset(buf, 0, 1024 * sizeof(char));

	/*if (bMsgType == AI_MSG_TOPIC && !gGameExternalOptions.fDecisionTopicInfo)
	{
		return;
	}*/

	if (bMsgType == AI_MSG_START)
	{
		guiAIStartCounter = GetJA2Clock();
		guiAILastCounter = GetJA2Clock();
	}

	sprintf(msg, "");

	sprintf(buf, "[%d] (%d)", pSoldier->ubID.i, pSoldier->sGridNo);
	strcat(msg, buf);

	if (pSoldier->ubProfile != NO_PROFILE)
	{
		wcstombs(buf, pSoldier->GetName(), 1024 - 1);
		strcat(msg, " ");
		strcat(msg, buf);
	}

	strcat(msg, " ");

	if (bAction >= 0)
	{
		sprintf(buf, " (total %d ms)", GetJA2Clock() - guiAIStartCounter);
		strcat(msg, buf);
	}
	else
	{
		sprintf(buf, " (%d ms)", GetJA2Clock() - guiAILastCounter);
		strcat(msg, buf);
	}

	if (bAction >= AI_ACTION_NONE && bAction <= AI_ACTION_LAST)
	{
		strcat(msg, " ");
		strcat(msg, szAction[bAction]);

		sprintf(buf, " %d", pSoldier->aiData.usActionData);
		strcat(msg, buf);

		if (pSoldier->aiData.bNextAction != AI_ACTION_NONE)
		{
			strcat(msg, " ");
			strcat(msg, szAction[pSoldier->aiData.bNextAction]);

			sprintf(buf, " %d", pSoldier->aiData.usNextActionData);
			strcat(msg, buf);
		}
	}

	strcat(msg, " ");
	strcat(msg, szOutput);

	guiAILastCounter = GetJA2Clock();

	DebugMsg(TOPIC_DECISIONS, DBG_LEVEL_3, szOutput);

	if ((DebugFile = fopen("Logs\\AI_Decisions.txt", "a+t")) != NULL)
	{
		if (bMsgType == AI_MSG_START)
		{
			fputs("\n", DebugFile);
		}
		fputs(msg, DebugFile);
		fputs("\n", DebugFile);
		fclose(DebugFile);
	}
	else
	{
		// cannot open file in Logs folder, stop logging
		gfLogsEnabled = FALSE;
		return;
	}

	// also log to individual file for selected soldier
	sprintf(buf, "Logs\\AI_Decisions [%d].txt", pSoldier->ubID.i);
	if ((DebugFile = fopen(buf, "a+t")) != NULL)
	{
		if (bMsgType == AI_MSG_START)
		{
			fputs("\n", DebugFile);
		}
		fputs(msg, DebugFile);
		fputs("\n", DebugFile);
		fclose(DebugFile);
	}
}

extern	UINT32			guiDay;
extern	UINT32			guiHour;
extern	UINT32			guiMin;

void DebugQuestInfo(STR szOutput)
{
	/*CHAR16 buf16[1024];
	memset(buf16, 0, 1024 * sizeof(wchar_t));

	if (strlen(szOutput) > 0)
	{
		mbstowcs(buf16, szOutput, 1024 - 1);
		AddTacticalDebugMessage(buf16);
	}*/
	CHAR8 buf[1024];

	if (!gfLogsEnabled)
		return;

	FILE*	DebugFile;

	DebugFile = fopen("Logs\\QuestInfo.txt", "a+t");
	if (DebugFile != NULL)
	{
		// first write game clock and date/time
		sprintf(buf, "(%d) Day %d %d:%d ", GetJA2Clock(), guiDay, guiHour, guiMin);
		fputs(buf, DebugFile);

		fputs(szOutput, DebugFile);
		fputs("\n", DebugFile);
		fclose(DebugFile);
	}
	else
	{
		// cannot open file in Logs folder, stop logging
		gfLogsEnabled = FALSE;
		return;
	}
}


BOOLEAN InitAI( void )
{
#ifdef JA2TESTVERSION
	FILE *		DebugFile;
#endif

#ifdef _DEBUG
	if (gfDisplayCoverValues)
	{
		//memset( gsCoverValue, 0x7F, sizeof( INT16 ) * WORLD_MAX );
	}
#endif

	//If we are not loading a saved game ( if we are, this has already been called )
	if( !( gTacticalStatus.uiFlags & LOADING_SAVED_GAME ) )
	{
		//init the panic system
		InitPanicSystem();
	}

#ifdef JA2TESTVERSION
	// Clear the AI debug txt file to prevent it from getting huge
	if ((DebugFile = fopen( "aidebug.txt", "w" )) != NULL)
	{
		fputs( "\n", DebugFile );
		fclose( DebugFile );
	}
#endif

	// sevenfm: Clear the AI debug txt file to prevent it from getting huge
	remove("Logs\\AI_Decisions.txt");
	//remove("Logs\\QuestInfo.txt");

	// remove all individual files
	CHAR8	buf[1024];
	for (UINT16 cnt = 0; cnt < TOTAL_SOLDIERS; cnt++)
	{
		sprintf(buf, "Logs\\AI_Decisions [%d].txt", cnt);
		remove(buf);
	}

	return( TRUE );
}

BOOLEAN AimingGun(SOLDIERTYPE *pSoldier)
{
	return(FALSE);
}

void HandleSoldierAI( SOLDIERTYPE *pSoldier ) // FIXME - this function is named inappropriately
{
	// ATE
	// Bail if we are engaged in a NPC conversation/ and/or sequence ... or we have a pause because 
	// we just saw someone... or if there are bombs on the bomb queue
	if ( pSoldier->flags.uiStatusFlags & SOLDIER_ENGAGEDINACTION || gTacticalStatus.fEnemySightingOnTheirTurn || (gubElementsOnExplosionQueue != 0) )
	{
		return;
	}

	if ( gfExplosionQueueActive )
	{
		return;
	}

	if (pSoldier->flags.uiStatusFlags & SOLDIER_PC)
	{
		// if we're in autobandage, or the AI control flag is set and the player has a quote record to perform, or is a boxer,
		// let AI process this merc; otherwise abort
		if ( !(gTacticalStatus.fAutoBandageMode) && !(pSoldier->flags.uiStatusFlags & SOLDIER_PCUNDERAICONTROL && (pSoldier->ubQuoteRecord != 0 || pSoldier->flags.uiStatusFlags & SOLDIER_BOXER) ) )
		{
			// patch...
			if ( pSoldier->aiData.fAIFlags & AI_HANDLE_EVERY_FRAME )
			{
				pSoldier->aiData.fAIFlags &= ~AI_HANDLE_EVERY_FRAME;
			}
			return;
		}

	}
	// determine what sort of AI to use
    //gfTurnBasedAI = (bool)( (gTacticalStatus.uiFlags & TURNBASED) && (gTacticalStatus.uiFlags & INCOMBAT) );
    gfTurnBasedAI = ( (gTacticalStatus.uiFlags & TURNBASED) && (gTacticalStatus.uiFlags & INCOMBAT) );

	// If TURN BASED and NOT NPC's turn, or realtime and not our chance to think, bail...
	if (gfTurnBasedAI)
	{
		if ( (pSoldier->bTeam != OUR_TEAM) && gTacticalStatus.ubCurrentTeam == gbPlayerNum )
		{
			return;
		}
		// why do we let the quote record thing be in here?  we're in turnbased the quote record doesn't matter,
		// we can't act out of turn!
		if ( !(pSoldier->flags.uiStatusFlags & SOLDIER_UNDERAICONTROL) )
			//if ( !(pSoldier->flags.uiStatusFlags & SOLDIER_UNDERAICONTROL) && (pSoldier->ubQuoteRecord == 0))
		{
			return;
		}

		if ( pSoldier->bTeam != gTacticalStatus.ubCurrentTeam )
		{
#ifdef JA2BETAVERSION
			ScreenMsg( FONT_MCOLOR_LTYELLOW, MSG_ERROR, L"Turning off AI flag for %d because trying to act out of turn", pSoldier->ubID );
#endif
			pSoldier->flags.uiStatusFlags &= ~SOLDIER_UNDERAICONTROL;
			return;
		}
		if ( pSoldier->aiData.bMoved )
		{
#ifdef TESTAICONTROL
			if (gfTurnBasedAI)
			{
				DebugAI( String("Ending turn for %d because set to moved", pSoldier->ubID.i ) );
			}
#endif
			// this guy doesn't get to act!
			EndAIGuysTurn( pSoldier );
			return;
		}

	}
	else if ( !(pSoldier->aiData.fAIFlags & AI_HANDLE_EVERY_FRAME) ) // if set to handle every frame, ignore delay!
	{
		//#ifndef AI_PROFILING
		//Time to handle guys in realtime (either combat or not )
		if ( !TIMECOUNTERDONE( pSoldier->timeCounters.AICounter, pSoldier->uiAIDelay ) )
		{
			// CAMFIELD, LOOK HERE!
			return;
		}
		else
		{
			//Reset counter!
			RESETTIMECOUNTER( pSoldier->timeCounters.AICounter, pSoldier->uiAIDelay );
		}
		//#endif
	}

	if ( pSoldier->aiData.fAIFlags & AI_HANDLE_EVERY_FRAME ) // if set to handle every frame, ignore delay!
	{
		if (pSoldier->ubQuoteActionID != QUOTE_ACTION_ID_TURNTOWARDSPLAYER)
		{
			// turn off flag!
			pSoldier->aiData.fAIFlags &= (~AI_HANDLE_EVERY_FRAME);
		}
	}

	// if this NPC is getting hit, abort
	if (pSoldier->flags.fGettingHit)
	{
		return;
	}

	if ( gTacticalStatus.bBoxingState == PRE_BOXING || gTacticalStatus.bBoxingState == BOXING || gTacticalStatus.bBoxingState == WON_ROUND || gTacticalStatus.bBoxingState == LOST_ROUND )
	{
		if ( ! ( pSoldier->flags.uiStatusFlags & SOLDIER_BOXER ) )
		{
			// do nothing!
#ifdef TESTAICONTROL
			if (gfTurnBasedAI)
			{
				DebugAI( String("Ending turn for %d because not a boxer", pSoldier->ubID.i ) );
			}
#endif
			EndAIGuysTurn( pSoldier );
			return;
		}
	}

	// if this NPC is dying, bail
	if (pSoldier->stats.bLife < OKLIFE || !pSoldier->bActive )
	{
		if ( pSoldier->bActive && pSoldier->flags.fMuzzleFlash )
		{
			EndMuzzleFlash( pSoldier );
		}
#ifdef TESTAICONTROL
		if (gfTurnBasedAI)
		{
			DebugAI( String("Ending turn for %d because bad life/inactive", pSoldier->ubID.i ) );
		}
#endif

		EndAIGuysTurn( pSoldier );
		return;
	}

	if ( pSoldier->aiData.fAIFlags & AI_ASLEEP )
	{
		if ( gfTurnBasedAI && pSoldier->bVisible == TRUE )
		{
			// turn off sleep flag, guy's got to be able to do stuff in turnbased
			// if he's visible
			pSoldier->aiData.fAIFlags &= ~AI_ASLEEP;
		}
		else if ( !(pSoldier->aiData.fAIFlags & AI_CHECK_SCHEDULE) )
		{
			// don't do anything!
#ifdef TESTAICONTROL
			if (gfTurnBasedAI)
			{
				DebugAI( String("Ending turn for %d because asleep and no scheduled action", pSoldier->ubID.i ) );
			}
#endif

			EndAIGuysTurn( pSoldier );
			return;
		}
	}

	if ( pSoldier->bInSector == FALSE && !(pSoldier->aiData.fAIFlags & AI_CHECK_SCHEDULE) )
	{
		// don't do anything!
#ifdef TESTAICONTROL
		if (gfTurnBasedAI)
		{
			DebugAI( String("Ending turn for %d because out of sector and no scheduled action", pSoldier->ubID.i ) );
		}
#endif

		EndAIGuysTurn( pSoldier );
		return;
	}

	if ( (!gGameExternalOptions.fEnemyTanksCanMoveInTactical && ((pSoldier->flags.uiStatusFlags & SOLDIER_VEHICLE) && !ARMED_VEHICLE( pSoldier ))) || AM_A_ROBOT( pSoldier ) )
	{
		// bail out!
#ifdef TESTAICONTROL
		if (gfTurnBasedAI)
		{
			DebugAI( String("Ending turn for %d because is vehicle or robot", pSoldier->ubID.i ) );
		}
#endif

		EndAIGuysTurn( pSoldier );
		return;
	}

	if (pSoldier->bCollapsed)
	{
		// being handled so turn off muzzle flash
		if ( pSoldier->flags.fMuzzleFlash )
		{
			EndMuzzleFlash( pSoldier );
		}

#ifdef TESTAICONTROL
		if (gfTurnBasedAI)
		{
			DebugAI( String("Ending turn for %d because unconscious", pSoldier->ubID.i ) );
		}
#endif

		// stunned/collapsed!
		DebugAI(AI_MSG_INFO, pSoldier, String("CancelAIAction: collapsed"));
		CancelAIAction( pSoldier, FORCE );
		EndAIGuysTurn( pSoldier );
		return;
	}

	// in the unlikely situation (Sgt Krott et al) that we have a quote trigger going on
	// during turnbased, don't do any AI
	if ( pSoldier->ubProfile != NO_PROFILE && (pSoldier->ubProfile == SERGEANT || pSoldier->ubProfile == MIKE || pSoldier->ubProfile == JOE) && (gTacticalStatus.uiFlags & INCOMBAT) && (gfInTalkPanel || gfWaitingForTriggerTimer || !DialogueQueueIsEmpty() ) )
	{
		return;
	}

	// ATE: Did some changes here
	// DON'T rethink if we are determined to get somewhere....
	if ( pSoldier->aiData.bNewSituation == IS_NEW_SITUATION )
	{
		BOOLEAN fProcessNewSituation;

		// if this happens during an attack then do nothing... wait for the A.B.C.
		// to be reduced to 0 first -- CJC December 13th
		if ( gTacticalStatus.ubAttackBusyCount > 0 )
		{
			fProcessNewSituation = FALSE;
		}
		else
		{
			fProcessNewSituation = TRUE;
		}

		if ( fProcessNewSituation )
		{
			if ( (pSoldier->flags.uiStatusFlags & SOLDIER_UNDERAICONTROL) && pSoldier->ubQuoteActionID >= QUOTE_ACTION_ID_TRAVERSE_EAST &&
                    pSoldier->ubQuoteActionID <= QUOTE_ACTION_ID_TRAVERSE_NORTH && !GridNoOnVisibleWorldTile( pSoldier->sGridNo ) )
			{
				// traversing offmap, ignore new situations
			}
			else if ( pSoldier->ubQuoteRecord == 0 && !gTacticalStatus.fAutoBandageMode  )
			{
				// don't force, don't want escorted mercs reacting to new opponents, etc.
				// now we don't have AI controlled escorted mercs though - CJC
				DebugAI(AI_MSG_INFO, pSoldier, String("CancelAIAction: escorted merc"));
				CancelAIAction( pSoldier, FORCE );
				// zap any next action too
				if ( pSoldier->aiData.bAction != AI_ACTION_END_COWER_AND_MOVE )
				{
					pSoldier->aiData.bNextAction = AI_ACTION_NONE;
				}
				DecideAlertStatus( pSoldier );
			}
			else
			{
				if ( pSoldier->ubQuoteRecord )
				{
					// make sure we're not using combat AI
					pSoldier->aiData.bAlertStatus = STATUS_GREEN;
				}
				pSoldier->aiData.bNewSituation = WAS_NEW_SITUATION;
			}
		}
	}
	else
	{
		// might have been in 'was' state; no longer so...
		pSoldier->aiData.bNewSituation = NOT_NEW_SITUATION;
	}

#ifdef TESTAI
	DebugMsg( TOPIC_JA2AI, DBG_LEVEL_3,String( ".... HANDLING AI FOR %d",pSoldier->ubID));
#endif

	/*********
	Start of new overall AI system
	********/

	if (gfTurnBasedAI)
	{
		time_t tCurrentTime = time(0);
		UINT32 uiShortDelay = 10;
		UINT32 uiDelay = (UINT32)gGameExternalOptions.gubDeadLockDelay;
		UINT32 uiTime = (UINT32)(tCurrentTime - gtTimeSinceMercAIStart);
		BOOLEAN fKeyPressed = _KeyDown(ESC);

		if ((uiTime > uiDelay || uiTime > uiShortDelay && fKeyPressed) && !gfUIInDeadlock)
		//if ( ( GetJA2Clock() - gTacticalStatus.uiTimeSinceMercAIStart	) > ( (UINT32)gGameExternalOptions.gubDeadLockDelay * 1000 ) && !gfUIInDeadlock )
		{
			// ATE: Display message that deadlock occured...
			LiveMessage( "Breaking Deadlock" );

			ScreenMsg(FONT_MCOLOR_LTRED, MSG_INTERFACE, L"Aborting AI deadlock for [%d] %s %s data %d", pSoldier->ubID.i, pSoldier->GetName(), utf8_to_wstring(std::string(szAction[pSoldier->aiData.bAction])).c_str(), pSoldier->aiData.usActionData);
			DebugAI(String("Aborting AI deadlock for [%d] %s data %d", pSoldier->ubID.i, szAction[pSoldier->aiData.bAction], pSoldier->aiData.usActionData));

#ifdef JA2TESTVERSION
			// display deadlock message
			gfUIInDeadlock = TRUE;
			DebugAI(  String("DEADLOCK soldier %d action %s ABC %d", pSoldier->ubID.i, gzActionStr[pSoldier->aiData.bAction], gTacticalStatus.ubAttackBusyCount ) );
#else

			// If we are in beta version, also report message!
#ifdef JA2BETAVERSION
			ScreenMsg( FONT_MCOLOR_LTYELLOW, MSG_ERROR, L"Aborting AI deadlock for %d. Please sent DEBUG.TXT file and SAVE.", pSoldier->ubID.i );
#endif
			// just abort
			EndAIDeadlock();
			if ( !(pSoldier->flags.uiStatusFlags & SOLDIER_UNDERAICONTROL) )
			{
				return;
			}
#endif
		}
	}

	// We STILL do not want to issue new orders while an attack busy situation is going on.  This can happen, for example,
	// when a gun is fired in real-time and an enemy sees it.  Delay the AI until that action is done.
	if ( gTacticalStatus.ubAttackBusyCount > 0 )
	{
		return;
	}

	if (pSoldier->aiData.bAction == AI_ACTION_NONE)
	{
		// being handled so turn off muzzle flash
		if ( pSoldier->flags.fMuzzleFlash )
		{
			EndMuzzleFlash( pSoldier );
		}

		gubAICounter++;

        if (pSoldier->ubID.i < TOTAL_SOLDIERS && stalledSeeks[pSoldier->ubID.i].grid != NOWHERE &&
            (pSoldier->aiData.bAlertStatus != STATUS_RED ||
                !SameStalledSeekPosition(stalledSeeks[pSoldier->ubID.i], pSoldier)))
            stalledSeeks[pSoldier->ubID.i] = {};
        TracePursuitUpdate(pSoldier, !gfTurnBasedAI);
        if(gfTurnBasedAI)
            TurnBasedHandleNPCAI(pSoldier);
        else
            RTHandleAI( pSoldier );
	}
	else
	{

		// an old action was in progress; continue it
		if (pSoldier->aiData.bAction >= FIRST_MOVEMENT_ACTION && pSoldier->aiData.bAction <= LAST_MOVEMENT_ACTION && !pSoldier->flags.fDelayedMovement)
		{
			if (pSoldier->pathing.usPathIndex == pSoldier->pathing.usPathDataSize)
			{
				INT8 bEscapeDirection = NOWHERE;

				if (!TileIsOutOfBounds(pSoldier->sAbsoluteFinalDestination))
				{
					if ( !ACTING_ON_SCHEDULE( pSoldier ) &&  SpacesAway( pSoldier->sGridNo, pSoldier->sAbsoluteFinalDestination ) < 4 )
					{
						// This is close enough... reached final destination for NPC system move
						if ( pSoldier->sAbsoluteFinalDestination != pSoldier->sGridNo )
						{
							// update NPC records to replace our final dest with this location
							ReplaceLocationInNPCDataFromProfileID( pSoldier->ubProfile, pSoldier->sAbsoluteFinalDestination, pSoldier->sGridNo );
						}
						pSoldier->sAbsoluteFinalDestination = pSoldier->sGridNo;
						// change action data so that we consider this our final destination below
						pSoldier->aiData.usActionData = pSoldier->sGridNo;
					}

					if ( pSoldier->sAbsoluteFinalDestination == pSoldier->sGridNo )
					{
						pSoldier->sAbsoluteFinalDestination = NOWHERE;

						if ( !ACTING_ON_SCHEDULE( pSoldier ) && pSoldier->ubQuoteRecord && pSoldier->ubQuoteActionID == QUOTE_ACTION_ID_CHECKFORDEST )
						{
							NPCReachedDestination( pSoldier, FALSE );
							// wait just a little bit so the queue can be processed
							pSoldier->aiData.bNextAction = AI_ACTION_WAIT;
							pSoldier->aiData.usNextActionData = 500;

						}
						else if (pSoldier->ubQuoteActionID >= QUOTE_ACTION_ID_TRAVERSE_EAST && pSoldier->ubQuoteActionID <= QUOTE_ACTION_ID_TRAVERSE_NORTH)
						{
							HandleAITacticalTraversal( pSoldier );
							return;
						}
					}
					else
					{
						// make sure this guy is handled next frame!
						pSoldier->flags.uiStatusFlags |= AI_HANDLE_EVERY_FRAME;
					}
				}
				// for regular guys still have to check for leaving the map
				else if (pSoldier->ubQuoteActionID >= QUOTE_ACTION_ID_TRAVERSE_EAST && pSoldier->ubQuoteActionID <= QUOTE_ACTION_ID_TRAVERSE_NORTH &&
						GridNoOnEdgeOfMap(pSoldier->sGridNo, &bEscapeDirection) && EscapeDirectionIsValid(&bEscapeDirection))
				{
					HandleAITacticalTraversal( pSoldier );
					return;
				}

				// reached destination
#ifdef TESTAI
				DebugMsg( TOPIC_JA2AI, DBG_LEVEL_0, String("OPPONENT %d REACHES DEST - ACTION DONE",pSoldier->ubID ) );
#endif

				if ( pSoldier->sGridNo == pSoldier->pathing.sFinalDestination )
				{
					if ( pSoldier->aiData.bAction == AI_ACTION_MOVE_TO_CLIMB )
					{
						// successfully moved to roof!

						if (IsActionAffordable(pSoldier, AI_ACTION_CLIMB_ROOF))
						{
							// set action to none and next action to climb roof so we do that next
							pSoldier->aiData.bAction = AI_ACTION_NONE;
							pSoldier->aiData.bNextAction = AI_ACTION_CLIMB_ROOF;
						}

					}
				}

				ActionDone(pSoldier);
			}

			//*** TRICK- TAKE INTO ACCOUNT PAUSED FOR NO TIME ( FOR NOW )
			// sevenfm: check if we still have where to go and what to do
			if (pSoldier->aiData.bAction != AI_ACTION_NONE &&
				pSoldier->aiData.bNewSituation != IS_NEW_SITUATION &&
				!TileIsOutOfBounds(pSoldier->aiData.usActionData) &&
				NewOKDestination(pSoldier, pSoldier->aiData.usActionData, TRUE, pSoldier->pathing.bLevel))
			{
				if (pSoldier->flags.fNoAPToFinishMove)
				{
					SoldierTriesToContinueAlongPath(pSoldier);
				}
				// ATE: Let's also test if we are in any stationary animation...
				else if ((gAnimControl[pSoldier->usAnimState].uiFlags & ANIM_STATIONARY))
				{
					// ATE: Put some ( MORE ) refinements on here....
					// If we are trying to open door, or jump fence  don't continue until done...
					if (!pSoldier->flags.fContinueMoveAfterStanceChange && !pSoldier->bEndDoorOpenCode)
					{
						//ATE: just a few more.....
						// If we have ANY pending aninmation that is movement.....
						if (pSoldier->usPendingAnimation != NO_PENDING_ANIMATION && (gAnimControl[pSoldier->usPendingAnimation].uiFlags & ANIM_MOVING))
						{
							// Don't do anything, we're waiting on a pending animation....
						}
						else
						{
							// OK, we have a move to finish...
#ifdef TESTAI
							DebugMsg( TOPIC_JA2AI, DBG_LEVEL_0, String("GONNA TRY TO CONTINUE PATH FOR %d", pSoldier->ubID ) );
#endif
							SoldierTriesToContinueAlongPath(pSoldier);
						}
					}
				}
			}			
		}
		else if (pSoldier->aiData.bAction == AI_ACTION_CLIMB_ROOF && !pSoldier->aiData.bActionInProgress)
		{
			ActionDone(pSoldier);
		}
	}
	/*********
	End of new overall AI system
	********/
}

#define NOSCORE 99

void TraceAITeamTurn(UINT8 team)
{
    if (team == ENEMY_TEAM)
        ++enemyMovementTurn;

    if (AITraceSoldier() == -1)
        return;

    ++traceTeamTurn;
    if (std::FILE* file = OpenAITrace())
    {
        std::fprintf(file, "\n--- JA2 AI TEAM TURN START sequence=%u team=%u ---\n",
            traceTeamTurn, static_cast<unsigned>(team));
        std::fclose(file);
    }
}

void EndAIGuysTurn( SOLDIERTYPE *pSoldier )
{
    TraceRouteStop(pSoldier, "turn_end");
    // Taro: the next turn starts with a fresh route and threat snapshot.
    if (pSoldier->ubID.i < TOTAL_SOLDIERS)
        safeMovementStops[pSoldier->ubID.i] = {};

	if (gfTurnBasedAI)
	{
		if (gTacticalStatus.uiFlags & PLAYER_TEAM_DEAD)
		{
			EndAITurn();
			return;
		}

		// search for any player merc to say close call quote
		for ( SoldierID ubID = gTacticalStatus.Team[ gbPlayerNum ].bFirstID; ubID <= gTacticalStatus.Team[ gbPlayerNum ].bLastID; ++ubID )
		{
			SOLDIERTYPE *pMerc = ubID;

			if ( OK_INSECTOR_MERC( pMerc ) )
			{
				if ( pMerc->flags.fCloseCall )
				{
					if ( !gTacticalStatus.fSomeoneHit && pMerc->bNumHitsThisTurn == 0 && !(pMerc->usQuoteSaidExtFlags & SOLDIER_QUOTE_SAID_EXT_CLOSE_CALL) && Random( 3 ) == 0 )
					{
						// say close call quote!
						TacticalCharacterDialogue( pMerc, QUOTE_CLOSE_CALL );
						pMerc->usQuoteSaidExtFlags |= SOLDIER_QUOTE_SAID_EXT_CLOSE_CALL;
					}
					pMerc->flags.fCloseCall = FALSE;
				}
			}
		}
		gTacticalStatus.fSomeoneHit = FALSE;

		// if civ in civ group and hostile, try to change nearby guys to hostile
		if ( pSoldier->ubCivilianGroup != NON_CIV_GROUP && !pSoldier->aiData.bNeutral )
		{

			if ( !(pSoldier->flags.uiStatusFlags & SOLDIER_BOXER)	|| !( gTacticalStatus.bBoxingState == PRE_BOXING || gTacticalStatus.bBoxingState == BOXING ) )
			{
				UINT8 ubFirstProfile;

				ubFirstProfile = CivilianGroupMembersChangeSidesWithinProximity( pSoldier );
				if ( ubFirstProfile != NO_PROFILE )
				{
					TriggerFriendWithHostileQuote( ubFirstProfile );
				}
			}
		}

		if ( gTacticalStatus.uiFlags & SHOW_ALL_ROOFS && ( gTacticalStatus.uiFlags & INCOMBAT ) )
		{
			SetRenderFlags( RENDER_FLAG_FULL );
			gTacticalStatus.uiFlags &= (~SHOW_ALL_ROOFS );
			InvalidateWorldRedundency( );
		}

		// End this NPC's control, move to next dude
		EndRadioLocator( pSoldier->ubID );
		pSoldier->flags.uiStatusFlags &= ( ~SOLDIER_UNDERAICONTROL );
		pSoldier->flags.fTurnInProgress = FALSE;
		pSoldier->aiData.bMoved = TRUE;
		pSoldier->aiData.bBypassToGreen = FALSE;

#ifdef TESTAICONTROL
		if (!(gTacticalStatus.uiFlags & DEMOMODE))
			DebugAI( String("Ending control for %d", pSoldier->ubID.i ) );
#endif

		// find the next AI guy
		SoldierID ubID = RemoveFirstAIListEntry();
		if (ubID != NOBODY)
		{
			StartNPCAI( ubID );
			return;
		}

		// We are at the end, return control to next team
		DebugAI( String("Ending AI turn\n" ) );
		EndAITurn();

	}
	else
	{
		// realtime
	}
}



void EndAIDeadlock(void)
{
	INT32 cnt;
	SOLDIERTYPE *pSoldier;
	INT8 bFound=FALSE;

	// ESCAPE ENEMY'S TURN

	// find enemy with problem and free him up...
	for (cnt=0,pSoldier=Menptr; cnt < MAXMERCS; cnt++,pSoldier++)
	{
		if ( pSoldier->bActive && pSoldier->bInSector )
		{
			if (pSoldier->flags.uiStatusFlags & SOLDIER_UNDERAICONTROL)
			{
				CancelAIAction(pSoldier,FORCE);
#ifdef TESTAICONTROL
				if (gfTurnBasedAI)
				{
					DebugAI( String("Ending turn for %d because breaking deadlock", pSoldier->ubID.i ) );
				}
#endif
				// sevenfm: abort flanking
				if (pSoldier->IsFlanking())
				{
					pSoldier->numFlanks = MAX_FLANKS_RED + 1;
					DebugAI(AI_MSG_INFO, pSoldier, String("abort flanking, numFlanks = %d", pSoldier->numFlanks));
				}

				DebugMsg( TOPIC_JA2, DBG_LEVEL_3, String( "Number of bullets in the air is %ld", guiNumBullets ) );

				DebugMsg( TOPIC_JA2, DBG_LEVEL_3, String("Setting attack busy count to 0 from deadlock break" ) );
				gTacticalStatus.ubAttackBusyCount = 0;

				EndAIGuysTurn(pSoldier);
				bFound = TRUE;
				break;
			}
		}
	}

	if (!bFound)
	{
		StartPlayerTeamTurn( TRUE, FALSE );
	}
}


void StartNPCAI(SOLDIERTYPE *pSoldier)
{

	BOOLEAN fInValidSoldier = FALSE;

	// Only the host should do this
	////pSoldier->flags.uiStatusFlags |= SOLDIER_UNDERAICONTROL;
	//if (!(pSoldier->flags.uiStatusFlags & SOLDIER_PC))

	//{
	//SetSoldierAsUnderAiControl( pSoldier );
	//}

	if (!is_networked || is_server)
		pSoldier->SetSoldierAsUnderAiControl( );


	pSoldier->flags.fTurnInProgress = TRUE;
	TraceAIAction("ACTIVATE", pSoldier);

	pSoldier->sLastTwoLocations[0] = NOWHERE;
	pSoldier->sLastTwoLocations[1] = NOWHERE;

	RefreshAI(pSoldier);

#ifdef TESTAICONTROL
	if (!(gTacticalStatus.uiFlags & DEMOMODE))
		DebugAI( String("Giving control to %d", pSoldier->ubID.i ) );
#endif

	gTacticalStatus.uiTimeSinceMercAIStart = GetJA2Clock();
	gtTimeSinceMercAIStart = time(0);

	DebugMsg( TOPIC_JA2AI, DBG_LEVEL_3 , "Clock set" );

	// important: if "fPausedAnimation" is TRUE, then we have to turn it off else
	// HandleSoldierAI() will not be called!

	if( pSoldier->flags.uiStatusFlags & SOLDIER_VEHICLE )
	{
		if ( GetNumberInVehicle(  pSoldier->bVehicleID ) == 0 )
		{
			fInValidSoldier = TRUE;
		}
	}

	// Locate to soldier
	// If we are not in an interrupt situation!
	if ( (( gTacticalStatus.uiFlags & TURNBASED ) && ( gTacticalStatus.uiFlags & INCOMBAT )) && gubOutOfTurnPersons == 0 )
	{
#ifdef JA2UB	
			//JA25 UB
				//if this is Morris
			if( pSoldier->ubProfile == MORRIS_UB  ) //MORRIS
			{
				//if we are to say the line if we are hurt the player
				if( gJa25SaveStruct.fMorrisToSayHurtPlayerQuoteNextTurn )
				{
					TriggerNPCRecord( MORRIS_UB, 6 ); //MORRIS
				}
			}
#endif						
		if( ( ( pSoldier->bVisible != -1 && pSoldier->stats.bLife) || ( gTacticalStatus.uiFlags & SHOW_ALL_MERCS ) ) && ( fInValidSoldier == FALSE ) )
		{
			// If we are on a roof, set flag for rendering...
			if ( pSoldier->pathing.bLevel != 0 && ( gTacticalStatus.uiFlags & INCOMBAT ) )
			{
				gTacticalStatus.uiFlags |= SHOW_ALL_ROOFS;
				SetRenderFlags( RENDER_FLAG_FULL );
				InvalidateWorldRedundency( );
			}


			//ATE: Changed to show locator

			// Skip locator for green friendly militia
			if ( !(pSoldier->bTeam == MILITIA_TEAM && pSoldier->bSide == 0 && pSoldier->aiData.bAlertStatus == STATUS_GREEN) )
			{
				LocateSoldier( pSoldier->ubID, SETLOCATORFAST );
			}

			// try commenting this out altogether
			/*
			// so long as he's not a neutral civ or a militia friendly to the player
			if ( !(pSoldier->aiData.bNeutral || (pSoldier->bTeam == MILITIA_TEAM && pSoldier->bSide == 0) ) )
			{
			PauseAITemporarily();
			}
			*/
		}

		UpdateEnemyUIBar( );

	}

	// Remove deadlock message
	DebugMsg( TOPIC_JA2AI, DBG_LEVEL_3 , "About to remove deadlock message" );
	EndDeadlockMsg( );
	DebugMsg( TOPIC_JA2AI, DBG_LEVEL_3 , "About to decide alert status" );
	DecideAlertStatus( pSoldier );
	DebugMsg( TOPIC_JA2AI, DBG_LEVEL_3 , "Alert status decided - startnpcai done" );
}



BOOLEAN DestNotSpokenFor(SOLDIERTYPE *pSoldier, INT32 sGridNo)
{
	SOLDIERTYPE *pOurTeam;
	SoldierID cnt = gTacticalStatus.Team[pSoldier->bTeam].bFirstID;

	// make a list of all of our team's mercs
	for ( ; cnt <= gTacticalStatus.Team[pSoldier->bTeam].bLastID; ++cnt )
	{
		pOurTeam = cnt;
		if ( pOurTeam->bActive )
		{
			if (pOurTeam->sGridNo == sGridNo || pOurTeam->aiData.usActionData == sGridNo)
				return(FALSE);
		}
	}

	return(TRUE);	// dest is free to go to...
}


INT32 FindAdjacentSpotBeside(SOLDIERTYPE *pSoldier, INT32 sGridNo)
{
	INT32 cnt;
	INT16 mods[4] = {-1,static_cast<INT16>(-WORLD_COLS),1,static_cast<INT16>(WORLD_COLS)};
	INT32 sTempGridNo = NOWHERE, sCheapestDest = MAX_MAP_POS;
	INT16 sCheapestCost=500, sMovementCost;

	for (cnt=0; cnt < 4; cnt++)
	{
		sTempGridNo = sGridNo + mods[cnt];
		if (!OutOfBounds(sGridNo,sTempGridNo))
		{
			if (NewOKDestination(pSoldier,sTempGridNo,PEOPLETOO, pSoldier->pathing.bLevel ) && DestNotSpokenFor(pSoldier,sTempGridNo))
			{
				sMovementCost = PlotPath(pSoldier,sTempGridNo,FALSE,FALSE,FALSE,WALKING,FALSE,FALSE,0);
				if (sMovementCost < sCheapestCost)
				{
					sCheapestCost	= sMovementCost;
					sCheapestDest = sTempGridNo;
				}

			}
		}

	}

	return(sCheapestDest);
}

SoldierID GetMostThreateningOpponent( SOLDIERTYPE *pSoldier )
{
	UINT32			uiLoop;
	INT32			iThreatVal,iMinThreat = 30000;
	SOLDIERTYPE		*pTargetSoldier;
	SoldierID		ubTargetSoldier = NOBODY;

	// Loop through all mercs

	for (uiLoop = 0; uiLoop < guiNumMercSlots; uiLoop++)
	{
		pTargetSoldier = MercSlots[ uiLoop ];

		if (!pTargetSoldier)
		{
			continue;
		}

		// if this soldier is on same team as me, skip him
		if (pTargetSoldier->bTeam == pSoldier->bTeam || pTargetSoldier->bSide == pSoldier->bSide)
		{
			continue;
		}

		// if potential opponent is dead, skip him
		if (!pTargetSoldier->stats.bLife)
		{
			continue;
		}

		if (pSoldier->aiData.bOppList[pTargetSoldier->ubID] != SEEN_CURRENTLY)
			continue;

		// Special stuff for Carmen the bounty hunter
		if (pSoldier->aiData.bAttitude == ATTACKSLAYONLY && pTargetSoldier->ubProfile != SLAY)
		{
			continue;  // next opponent
		}

		iThreatVal = CalcManThreatValue(pTargetSoldier, pSoldier->sGridNo, TRUE, pSoldier);
		if (iThreatVal < iMinThreat)
		{
			iMinThreat			= iThreatVal;
			ubTargetSoldier	= pTargetSoldier->ubID;
		}

	}

	return( ubTargetSoldier );
}



void FreeUpNPCFromPendingAction( 	SOLDIERTYPE *pSoldier )
{
	if ( pSoldier )
	{
		if ( pSoldier->aiData.bAction == AI_ACTION_PENDING_ACTION
			|| pSoldier->aiData.bAction == AI_ACTION_OPEN_OR_CLOSE_DOOR
			|| pSoldier->aiData.bAction == AI_ACTION_CREATURE_CALL
			|| pSoldier->aiData.bAction == AI_ACTION_YELLOW_ALERT
			|| pSoldier->aiData.bAction == AI_ACTION_RED_ALERT
			|| pSoldier->aiData.bAction == AI_ACTION_UNLOCK_DOOR
			|| pSoldier->aiData.bAction == AI_ACTION_PULL_TRIGGER
			|| pSoldier->aiData.bAction == AI_ACTION_LOCK_DOOR	)
		{
			if ( pSoldier->ubProfile != NO_PROFILE )
			{
				if ( pSoldier->ubQuoteRecord == NPC_ACTION_KYLE_GETS_MONEY )
				{
					// Kyle after getting money
					pSoldier->ubQuoteRecord = 0;
					TriggerNPCRecord( KYLE, 11 );
				}
				else if (pSoldier->usAnimState == END_OPENSTRUCT)
				{
					TriggerNPCWithGivenApproach( pSoldier->ubProfile, APPROACH_DONE_OPEN_STRUCTURE, TRUE );
					//TriggerNPCWithGivenApproach( pSoldier->ubProfile, APPROACH_DONE_OPEN_STRUCTURE, FALSE );
				}
				else if (pSoldier->usAnimState == PICKUP_ITEM || pSoldier->usAnimState == ADJACENT_GET_ITEM || pSoldier->usAnimState == ADJACENT_GET_ITEM_CROUCHED )
				{
					TriggerNPCWithGivenApproach( pSoldier->ubProfile, APPROACH_DONE_GET_ITEM, TRUE );
				}
			}
			ActionDone(pSoldier);
		}
	}
}

void FreeUpNPCFromAttacking(SoldierID ubID)
{
	// Taro: flank decisions can use completed allied fire in the current or previous turn.
	if (ubID.i < TOTAL_SOLDIERS && ubID->bTeam == ENEMY_TEAM && gfTurnBasedAI &&
		ubID->aiData.bAction == AI_ACTION_FIRE_GUN && !TileIsOutOfBounds(ubID->aiData.usActionData))
		recentGunfire[ubID.i] = {ubID->aiData.usActionData, enemyMovementTurn,
            gWorldSectorX, gWorldSectorY, gbWorldSectorZ, ubID->sGridNo};
	ActionDone(ubID);
	ubID->pathing.bNeedToLook = TRUE;
}

void FreeUpNPCFromLoweringGun( SOLDIERTYPE *pSoldier )
{
	if ( pSoldier && pSoldier->aiData.bAction == AI_ACTION_LOWER_GUN )
	{
		ActionDone(pSoldier);
	}
}

void FreeUpNPCFromTurning(SOLDIERTYPE *pSoldier, INT8 bLook)
{

	// if NPC is in the process of changing facing, mark him as being done!
	if ((pSoldier->aiData.bAction == AI_ACTION_CHANGE_FACING) && pSoldier->aiData.bActionInProgress)
	{
#ifdef TESTAI
		DebugMsg( TOPIC_JA2AI, DBG_LEVEL_3,
			String("FREEUPNPCFROMTURNING: our action %d, desdir %d dir %d",pSoldier->aiData.bAction,pSoldier->pathing.bDesiredDirection,pSoldier->ubDirection) );
#endif


		ActionDone(pSoldier);

		if ( bLook )
		{
			//HandleSight(pSoldier,SIGHT_LOOK | SIGHT_RADIO); // no interrupt possible
		}

	}
}


void FreeUpNPCFromStanceChange(SOLDIERTYPE *pSoldier )
{
	// are we/were we doing something?
	if (pSoldier->aiData.bActionInProgress)
	{
		// check and see if we were changing stance
		if (pSoldier->aiData.bAction == AI_ACTION_CHANGE_STANCE || pSoldier->aiData.bAction == AI_ACTION_COWER || pSoldier->aiData.bAction == AI_ACTION_STOP_COWERING)
		{
			// yes we were - are we finished?
			if ( gAnimControl[ pSoldier->usAnimState ].ubHeight == pSoldier->aiData.usActionData )
			{
				// yes! Free us up to do other fun things
				ActionDone(pSoldier);
			}
		}
	}
}

void FreeUpNPCFromRoofClimb(SOLDIERTYPE *pSoldier )
{
	// are we/were we doing something?
	if (pSoldier->aiData.bActionInProgress)
	{
		// check and see if we were climbing
		if (pSoldier->aiData.bAction == AI_ACTION_CLIMB_ROOF)
		{
			// yes! Free us up to do other fun things
			ActionDone(pSoldier);
		}
	}
}




void ActionDone(SOLDIERTYPE *pSoldier)
{
    // Taro: after one peek shot, spend the remaining budget on the return to cover.
    if (pSoldier->aiData.bAction == AI_ACTION_FIRE_GUN && AIPeekReturnReserve(pSoldier))
        contactPeeks[pSoldier->ubID.i].fired = true;

    if (pSoldier->ubID.i < TOTAL_SOLDIERS && pSoldier->aiData.bNextAction == AI_ACTION_NONE &&
        pSoldier->aiData.bNewSituation != IS_NEW_SITUATION)
    {
        const auto& prep = contactPreparations[pSoldier->ubID.i];
        if (prep.position.grid == pSoldier->sGridNo && prep.position.turn == enemyMovementTurn &&
            ((prep.triedFacing && pSoldier->aiData.bAction == AI_ACTION_CHANGE_FACING) ||
             (prep.triedReady && pSoldier->aiData.bAction == AI_ACTION_RAISE_GUN)))
        {
            pSoldier->aiData.bNextAction = AI_ACTION_END_TURN;
            pSoldier->aiData.usNextActionData = NOWHERE;
        }
    }

    // Taro: spend reserved stance AP only when the planned stop was actually reached.
    if (pSoldier->ubID.i < TOTAL_SOLDIERS)
    {
        auto& pending = safeMovementStops[pSoldier->ubID.i];
        SafeMovementStop stop = pending;
        pending = {};
        // Taro: both stock and protected cover moves check facing after arrival.
        if (gfTurnBasedAI && !is_networked && pSoldier->bTeam == ENEMY_TEAM &&
            IS_MERC_BODY_TYPE(pSoldier) && !pSoldier->IsZombie() &&
            pSoldier->aiData.bAlertStatus >= STATUS_RED &&
            pSoldier->aiData.bAction == AI_ACTION_TAKE_COVER &&
            pSoldier->aiData.usActionData == pSoldier->sGridNo &&
            pSoldier->sOldGridNo != pSoldier->sGridNo)
        {
            if (stop.action == AI_ACTION_NONE)
                stop = {pSoldier->sGridNo, AI_ACTION_TAKE_COVER,
                    gAnimControl[pSoldier->usAnimState].ubEndHeight};
            // A move-and-fire plan can spend this AP on turning as part of the shot.
            stop.faceThreat = stop.shotAP == 0;
        }
        if (stop.grid == pSoldier->sGridNo && stop.action == pSoldier->aiData.bAction &&
            pSoldier->aiData.bNewSituation != IS_NEW_SITUATION && gfTurnBasedAI &&
            pSoldier->aiData.bNextAction == AI_ACTION_NONE)
        {
            if (stop.action != AI_ACTION_CHANGE_STANCE &&
                gAnimControl[pSoldier->usAnimState].ubEndHeight != stop.stance &&
                IsValidStance(pSoldier, stop.stance))
            {
                const int stanceAP = GetAPsToChangeStance(pSoldier, stop.stance);
                if (stanceAP <= pSoldier->bActionPoints)
                {
                    pSoldier->aiData.bNextAction = AI_ACTION_CHANGE_STANCE;
                    pSoldier->aiData.usNextActionData = stop.stance;
                    pending = {stop.grid, AI_ACTION_CHANGE_STANCE, stop.stance, stop.endTurn,
                        false, 0, stop.faceThreat};
                }
            }
            // Taro: face the closest known contact from the final stance.
            if (pending.action == AI_ACTION_NONE && stop.faceThreat &&
                GetAPsToLook(pSoldier) <= pSoldier->bActionPoints)
            {
                INT8 threatLevel = -1;
                const INT32 threat = ClosestKnownOpponent(pSoldier, nullptr, &threatLevel);
                if (!TileIsOutOfBounds(threat) && threat != pSoldier->sGridNo)
                {
                    const INT32 approach = PredictCoverApproachTile(pSoldier, threat, threatLevel);
                    const UINT8 direction = GetDirectionFromGridNo(approach, pSoldier);
                    const UINT8 stance = gAnimControl[pSoldier->usAnimState].ubEndHeight;
                    if (direction != pSoldier->ubDirection && pSoldier->InternalIsValidStance(direction, stance))
                    {
                        pSoldier->aiData.bNextAction = AI_ACTION_CHANGE_FACING;
                        pSoldier->aiData.usNextActionData = direction;
                        pending = {stop.grid, AI_ACTION_CHANGE_FACING, stance, stop.endTurn};
                        TraceAIDecision(pSoldier, "COVER_FACING", "threat=%d approach=%d direction=%d stance=%d",
                            threat, approach, direction, stance);
                    }
                }
            }
            if (pending.action == AI_ACTION_NONE && stop.endTurn)
            {
                pSoldier->aiData.bNextAction = AI_ACTION_END_TURN;
                pSoldier->aiData.usNextActionData = NOWHERE;
            }
        }
    }

	// if an action is currently selected
	if (pSoldier->aiData.bAction != AI_ACTION_NONE)
	{
		if (pSoldier->flags.uiStatusFlags & SOLDIER_MONSTER)
		{
#ifdef TESTAI
			DebugMsg( TOPIC_JA2AI, DBG_LEVEL_3,
				String("Cancelling actiondone: our action %d, desdir %d dir %d",pSoldier->aiData.bAction,pSoldier->pathing.bDesiredDirection,pSoldier->ubDirection) );
#endif
		}

		// If doing an attack, reset attack busy count and # of bullets
		//if ( gTacticalStatus.ubAttackBusyCount )
		//{
		//	gTacticalStatus.ubAttackBusyCount = 0;
		//	DebugMsg( TOPIC_JA2, DBG_LEVEL_3, String( "Setting attack busy count to 0 due to Action Done" ) );
		//	pSoldier->bBulletsLeft = 0;
		//}

        // Taro: remember the last actual step before clearing an interrupted seek.
        if (gfTurnBasedAI && !is_networked && pSoldier->bTeam == ENEMY_TEAM &&
            pSoldier->ubID.i < TOTAL_SOLDIERS && pSoldier->pathing.bLevel == 0 &&
            pSoldier->aiData.bAction == AI_ACTION_SEEK_OPPONENT &&
            pSoldier->sGridNo != pSoldier->aiData.usActionData &&
            (pSoldier->aiData.bNewSituation == IS_NEW_SITUATION || pSoldier->flags.fNoAPToFinishMove ||
                pSoldier->aiData.bAlertStatus == STATUS_BLACK))
        {
            interruptedAdvanceSteps[pSoldier->ubID.i] = {pSoldier->sOldGridNo, enemyMovementTurn,
                gWorldSectorX, gWorldSectorY, gbWorldSectorZ, pSoldier->sGridNo};
        }

		TraceRouteStop(pSoldier, "action_done");

		// cancel any turning & movement by making current settings desired ones
		pSoldier->pathing.sFinalDestination	= pSoldier->sGridNo;

		if ( !pSoldier->flags.fNoAPToFinishMove )
		{
			pSoldier->EVENT_StopMerc( pSoldier->sGridNo, pSoldier->ubDirection );
			pSoldier->AdjustNoAPToFinishMove( FALSE );
		}

		//Lalien: moved later in ExecuteAction() case AI_ACTION_RAISE_GUN:
		//AXP 23.03.2007: Sniper deadlock fix
		//if ( pSoldier->aiData.bOrders == SNIPER && pSoldier->aiData.bAction == AI_ACTION_RAISE_GUN && pSoldier->aiData.bLastAction == AI_ACTION_RAISE_GUN)
		//{
		//	pSoldier->aiData.bNextAction = AI_ACTION_END_TURN;
		//}

		// cancel current action
		TraceAIAction("CLEAR", pSoldier);
		pSoldier->aiData.bLastAction		= pSoldier->aiData.bAction;
		pSoldier->aiData.bAction			= AI_ACTION_NONE;
		pSoldier->aiData.usActionData		= NOWHERE;
		pSoldier->aiData.bActionInProgress	= FALSE;
		pSoldier->flags.fDelayedMovement	= FALSE;

		/*
		if ( pSoldier->aiData.bLastAction == AI_ACTION_CHANGE_STANCE || pSoldier->aiData.bLastAction == AI_ACTION_COWER || pSoldier->aiData.bLastAction == AI_ACTION_STOP_COWERING )
		{
		pSoldier->SoldierGotoStationaryStance( );
		}
		*/

		if ( pSoldier->aiData.bLastAction == AI_ACTION_RAISE_GUN )
		{
			HandleSight( pSoldier, SIGHT_LOOK );
		}

		// make sure pathStored is not left TRUE by accident.
		// This is possible if we decide on an action that we have no points for
		// (but which set pathStored).  The action is retained until next turn,
		// although NewDest isn't called.  A newSit. could cancel it before then!
		pSoldier->pathing.bPathStored = FALSE;
	}

	if (pSoldier->flags.uiStatusFlags & SOLDIER_DEAD)
	{
		// The last action killed the soldier (stepped on a mine, detonated a LAW too close, etc)
		EndAIGuysTurn( pSoldier);
	}
}


// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////

//	O L D    D G    A I    C O D E

// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////
// ////////////////////////////////////////////////////////////////////////////////////


// GLOBALS:

UINT8 SkipCoverCheck = FALSE;
THREATTYPE Threat[MAXMERCS];

// threat percentage is based on the certainty of opponent knowledge:
// opplist value:        -4  -3  -2  -1 SEEN  1    2   3   4   5
int ThreatPercent[10] = { 20, 40, 60, 80, 25, 100, 90, 75, 60, 45 };



void NPCDoesAct(SOLDIERTYPE *pSoldier)
{
	DebugMsg (TOPIC_JA2,DBG_LEVEL_3,"NPCDoesAct");

	// if the action is visible and we're in a hidden turnbased mode, go to turnbased
	if (gTacticalStatus.uiFlags & TURNBASED && !(gTacticalStatus.uiFlags & INCOMBAT) && (pSoldier->aiData.bAction == AI_ACTION_FIRE_GUN || pSoldier->aiData.bAction == AI_ACTION_TOSS_PROJECTILE || pSoldier->aiData.bAction == AI_ACTION_KNIFE_MOVE || pSoldier->aiData.bAction == AI_ACTION_KNIFE_STAB || pSoldier->aiData.bAction == AI_ACTION_THROW_KNIFE) )
	{
		DisplayHiddenTurnbased( pSoldier );
	}

	if (gfHiddenInterrupt)
	{
		DisplayHiddenInterrupt( pSoldier );
	}
	//StartInterruptVisually(pSoldier->ubID);
	// *** IAN deleted lots of interrupt related code here to simplify JA2	development

	// CJC Feb 18 99: make sure that soldier is not in the middle of a turn due to visual crap to make enemies
	// face and point their guns at us
	if ( pSoldier->pathing.bDesiredDirection != pSoldier->ubDirection )
	{
		pSoldier->pathing.bDesiredDirection = pSoldier->ubDirection;
	}

	DebugMsg (TOPIC_JA2,DBG_LEVEL_3,"NPCDoesAct done");
}



void NPCDoesNothing(SOLDIERTYPE *pSoldier)
{
	// NPC, for whatever reason, did/could not start an action, so end his turn
	//pSoldier->moved = TRUE;
#ifdef TESTAICONTROL
	if (gfTurnBasedAI)
	{
		DebugAI( String("Ending turn for %d because doing no-action", pSoldier->ubID.i ) );
	}
#endif
	EndAIGuysTurn(pSoldier);
	// *** IAN deleted lots of interrupt related code here to simplify JA2	development
}


extern BOOLEAN AreInMeanwhile();

void CancelAIAction(SOLDIERTYPE *pSoldier, UINT8 ubForce)
{
#ifdef DEBUGDECISIONS
	if (SkipCoverCheck)
	{
		STR tempstr;
		sprintf( tempstr, "CancelAIAction: SkipCoverCheck turned OFF\n",0 );
		DebugAI (tempstr);
	}
#endif

	// Taro: cancel a pending safe stop or its queued stance when the situation changes.
	if (pSoldier->ubID.i < TOTAL_SOLDIERS)
	{
		auto& stop = safeMovementStops[pSoldier->ubID.i];
		if (stop.action == AI_ACTION_CHANGE_STANCE && pSoldier->aiData.bNextAction == AI_ACTION_CHANGE_STANCE)
			pSoldier->aiData.bNextAction = AI_ACTION_NONE;
		stop = {};
	}

	DebugAI(AI_MSG_INFO, pSoldier, String("CancelAIAction"));

	// re-enable cover checking, something is new or something strange happened
	if (!TANK(pSoldier) || gGameExternalOptions.fEnemyTanksCanMoveInTactical)
		SkipCoverCheck = FALSE;

	// turn off new situation flag to stop this from repeating all the time!
	if (pSoldier->aiData.bNewSituation == IS_NEW_SITUATION)
	{
		pSoldier->aiData.bNewSituation = WAS_NEW_SITUATION;
	}

	// NPCs getting escorted do NOT react to new situations, unless forced!
	if (pSoldier->aiData.bUnderEscort && !ubForce)
		return;

	// turn off RED/YELLOW status "bypass to Green", to re-check all actions
	pSoldier->aiData.bBypassToGreen = FALSE;

	ActionDone(pSoldier);

	// sevenfm: reset next action
	/*if(!AreInMeanwhile())
	{
		pSoldier->aiData.bNextAction = AI_ACTION_NONE;
		pSoldier->aiData.usNextActionData = 0;
		pSoldier->aiData.bNextTargetLevel = 0;
		pSoldier->iNextActionSpecialData = 0;
	}*/	
}


INT16 ActionInProgress(SOLDIERTYPE *pSoldier)
{
	// if NPC has a desired destination, but isn't currently going there	
	if ((!TileIsOutOfBounds(pSoldier->pathing.sFinalDestination)) && (pSoldier->pathing.sDestination != pSoldier->pathing.sFinalDestination))
	{
		// return success (TRUE) if we successfully resume the movement
		return(TryToResumeMovement(pSoldier,pSoldier->pathing.sFinalDestination));
	}


	// this here should never happen, but it seems to (turns sometimes hang!)
	if ((pSoldier->aiData.bAction == AI_ACTION_CHANGE_FACING) && (pSoldier->pathing.bDesiredDirection != pSoldier->aiData.usActionData))
	{
#ifdef TESTVERSION
		PopMessage("ActionInProgress: WARNING - CONTINUING FACING CHANGE...");
#endif

		// don't try to pay any more APs for this, it was paid for once already!
		pSoldier->pathing.bDesiredDirection = (INT8) pSoldier->aiData.usActionData;   // turn to face direction in actionData
		return(TRUE);
	}


	// needs more time to complete action
	return(TRUE);
}

void TurnBasedHandleNPCAI(SOLDIERTYPE *pSoldier)
{
	// added by Flugente: static pointers, used to break out of an endless circles (currently only used for zombie AI)
	static SOLDIERTYPE* pLastDecisionSoldier = NULL;
	static INT16	lastdecisioncount = 0;

	// simple solution to prevent an endless clock: remember the last soldier that decided an action. If its the same one, increase the counter.
	// if counter is high enough, end this guy's turn
	if ( pSoldier == pLastDecisionSoldier )
	{
		// we will only end our turn this way if this function was called over 100 times with same soldier without ending a turn.
		// so many actions in a single turn smell of an endless clock. 
		// If we end a turn normally, the counter will be set back to 0, so this wont be a problem if you have a single soldier left for multiple turns
		if ( lastdecisioncount >= 100 )
		{
			// zombie is done doing harm...
			EndAIGuysTurn( pSoldier);
			lastdecisioncount = 0;
			return ;
		}
		else
		++lastdecisioncount;
	}
	else
	{
		pLastDecisionSoldier = pSoldier;
		lastdecisioncount = 0;
	}

	// yikes, this shouldn't occur! we should be trying to finish our move!
	// pSoldier->flags.fNoAPToFinishMove = FALSE;

	// Flugente: pows don't do anything
	if ( pSoldier->usSoldierFlagMask & SOLDIER_POW || pSoldier->usSkillCooldown[SOLDIER_COOLDOWN_CRYO] )
	{
		EndAIGuysTurn( pSoldier);
		return;
	}
	
	// Flugente: if we are distracted by chatting and not alert, do nothing
	if ( pSoldier->usChatPartnerID != NOBODY )
	{
		if ( pSoldier->aiData.bAlertStatus < STATUS_RED )
		{
			EndAIGuysTurn( pSoldier );
			return;
		}
		else
		{
			pSoldier->StopChatting();
		}
	}

	if ((pSoldier->aiData.bAction != AI_ACTION_NONE) && pSoldier->aiData.bActionInProgress)
	{
		// if action should remain in progress
		if (ActionInProgress(pSoldier))
		{
#ifdef DEBUGBUSY
			AINumMessage("Busy with action, skipping guy#",pSoldier->ubID);
#endif

			// let it continue
			return;
		}
	}


#ifdef DEBUGDECISIONS
	STR tempstr;
	sprintf( tempstr, "HandleManAI - DECIDING for guynum %d(%s) at gridno %d, APs %d\n",
		pSoldier->ubID,pSoldier->name,pSoldier->sGridNo,pSoldier->bActionPoints );
	DebugAI ( tempstr );
#endif


	// if man has nothing to do
	if (pSoldier->aiData.bAction == AI_ACTION_NONE)
	{
		// make sure this flag is turned off (it already should be!)
		pSoldier->aiData.bActionInProgress = FALSE;

		// Since we're NEVER going to "continue" along an old path at this point,
		// then it would be nice place to reinitialize "pathStored" flag for
		// insurance purposes.
		//
		// The "pathStored" variable controls whether it's necessary to call
		// findNewPath() after you've called NewDest(). Since the AI calls
		// findNewPath() itself, a speed gain can be obtained by avoiding
		// redundancy.
		//
		// The "normal" way for pathStored to be reset is inside
		// SetNewCourse() [which gets called after NewDest()].
		//
		// The only reason we would NEED to reinitialize it here is if I've
		// incorrectly set pathStored to TRUE in a process that doesn't end up
		// calling NewDest()
		pSoldier->pathing.bPathStored = FALSE;

        // Taro: finish cover preparation before acting on the queued end turn.
        QueueContactPreparation(pSoldier);

        const unsigned traceSoldierId = pSoldier->ubID.i;
        if (traceSoldierId < TOTAL_SOLDIERS)
        {
            // Taro: re-evaluate the threat on each fresh action decision.
            routeVisibility.owner = nullptr;
            routeTraceThreats[traceSoldierId] = {};
            if (AITraceSoldier() == TraceAllSoldiers || AITraceSoldier() == static_cast<int>(traceSoldierId))
                traceDecisionBySoldier[traceSoldierId] = ++traceDecisionSequence;
        }

		// decide on the next action
		if (pSoldier->aiData.bNextAction != AI_ACTION_NONE)
		{
			TraceAIDecision(pSoldier, "QUEUED", "action=%d data=%d",
				static_cast<int>(pSoldier->aiData.bNextAction), static_cast<int>(pSoldier->aiData.usNextActionData));
			// do the next thing we have to do...
			if ( pSoldier->aiData.bNextAction == AI_ACTION_END_COWER_AND_MOVE )
			{
				if ( pSoldier->flags.uiStatusFlags & SOLDIER_COWERING )
				{
					pSoldier->aiData.bAction = AI_ACTION_STOP_COWERING;
					pSoldier->aiData.usActionData = ANIM_STAND;
				}
				else if ( gAnimControl[ pSoldier->usAnimState ].ubEndHeight < ANIM_STAND )
				{
					// stand up!
					pSoldier->aiData.bAction = AI_ACTION_CHANGE_STANCE;
					pSoldier->aiData.usActionData = ANIM_STAND;
				}
				else
				{
					pSoldier->aiData.bAction = AI_ACTION_NONE;
				}
				if ( pSoldier->sGridNo == pSoldier->aiData.usNextActionData )
				{
					// no need to walk after this
					pSoldier->aiData.bNextAction = AI_ACTION_NONE;
					pSoldier->aiData.usNextActionData = NOWHERE;
				}
				else
				{
					pSoldier->aiData.bNextAction = AI_ACTION_WALK;
					// leave next-action-data as is since that's where we want to go
				}
			}
			else
			{
				pSoldier->aiData.bAction = pSoldier->aiData.bNextAction;
				pSoldier->aiData.usActionData = pSoldier->aiData.usNextActionData;
				pSoldier->bTargetLevel = pSoldier->aiData.bNextTargetLevel;
				pSoldier->aiData.bNextAction = AI_ACTION_NONE;
				pSoldier->aiData.usNextActionData = 0;
				pSoldier->aiData.bNextTargetLevel = 0;
			}
			if (pSoldier->aiData.bAction == AI_ACTION_PICKUP_ITEM)
			{
				// the item pool index was stored in the special data field
				pSoldier->aiData.uiPendingActionData1 = pSoldier->iNextActionSpecialData;
			}
		}		
		else if (!TileIsOutOfBounds(pSoldier->sAbsoluteFinalDestination))
		{
			if ( ACTING_ON_SCHEDULE( pSoldier ) )
			{
				pSoldier->aiData.bAction = AI_ACTION_SCHEDULE_MOVE;
			}
			else
			{
				pSoldier->aiData.bAction = AI_ACTION_WALK;
			}
			pSoldier->aiData.usActionData = pSoldier->sAbsoluteFinalDestination;
			TraceAIDecision(pSoldier, "SCRIPTED", "action=%d data=%d",
				static_cast<int>(pSoldier->aiData.bAction), static_cast<int>(pSoldier->aiData.usActionData));
		}
		else
		{
			// sevenfm: clear next action data before making decisions
			pSoldier->aiData.bNextAction = AI_ACTION_NONE;
			pSoldier->aiData.usNextActionData = 0;
			pSoldier->aiData.bNextTargetLevel = 0;
			pSoldier->iNextActionSpecialData = 0;

			if (!(gTacticalStatus.uiFlags & ENGAGED_IN_CONV))
			{
				if(!pSoldier->ai_masterplan_) // if the Soldier has no plan, create one
				{
					if(pSoldier->bAIIndex == 0) // not yet initialized, use bTeam+1 as default
						pSoldier->bAIIndex = pSoldier->bTeam + 1;
					AI::tactical::AIInputData ai_input;
					AI::tactical::PlanFactoryLibrary* plan_lib(AI::tactical::PlanFactoryLibrary::instance());
					pSoldier->ai_masterplan_ = plan_lib->create_plan(pSoldier->bAIIndex, pSoldier, ai_input);
				}
				AI::tactical::PlanInputData plan_input(true, gTacticalStatus);
				TraceAIDecision(pSoldier, "PLAN_BEGIN", "alert=%d aiIndex=%d underFire=%d",
					static_cast<int>(pSoldier->aiData.bAlertStatus), static_cast<int>(pSoldier->bAIIndex),
					static_cast<int>(pSoldier->aiData.bUnderFire));
				pSoldier->ai_masterplan_->execute(plan_input);
				TraceAIDecision(pSoldier, "PLAN_RESULT", "action=%d data=%d next=%d nextData=%d",
					static_cast<int>(pSoldier->aiData.bAction), static_cast<int>(pSoldier->aiData.usActionData),
					static_cast<int>(pSoldier->aiData.bNextAction), static_cast<int>(pSoldier->aiData.usNextActionData));
			}
		}

		if (pSoldier->aiData.bAction == AI_ACTION_ABSOLUTELY_NONE)
		{
			pSoldier->aiData.bAction = AI_ACTION_NONE;
		}

        TraceAIDecision(pSoldier, "CHOSEN", "action=%d data=%d",
            static_cast<int>(pSoldier->aiData.bAction), static_cast<int>(pSoldier->aiData.usActionData));

		// if he chose to continue doing nothing
		if (pSoldier->aiData.bAction == AI_ACTION_NONE)
		{
#ifdef RECORDNET
			fprintf(NetDebugFile,"\tMOVED BECOMING TRUE: Chose to do nothing, guynum %d\n",pSoldier->ubID);
#endif

			DebugMsg (TOPIC_JA2AI,DBG_LEVEL_3,"NPC has no action assigned");
			NPCDoesNothing(pSoldier);  // sets pSoldier->moved to TRUE
			return;
		}
		// to get here, we MUST have an action selected, but not in progress...
		// see if we can afford to do this action
		TraceAIAction("SELECTED", pSoldier);
		if (IsActionAffordable(pSoldier))
		{
			NPCDoesAct(pSoldier);

			// perform the chosen action
			TraceAIAction("DISPATCH", pSoldier);
			pSoldier->aiData.bActionInProgress = ExecuteAction(pSoldier); // if started, mark us as busy
			
			if ( !pSoldier->aiData.bActionInProgress && !TileIsOutOfBounds(pSoldier->sAbsoluteFinalDestination))
			{
				// turn based... abort this guy's turn
				EndAIGuysTurn( pSoldier );
				lastdecisioncount = 0;
			}
		}
		else
		{
#ifdef DEBUGDECISIONS
			AINumMessage("HandleManAI - Not enough APs, skipping guy#",pSoldier->ubID);
#endif
            TraceAIDecision(pSoldier, "REJECTED", "rule=affordability_check");
			HaltMoveForSoldierOutOfPoints( pSoldier);
			return;
		}
	}
}


void RefreshAI(SOLDIERTYPE *pSoldier)
{
	// produce our own private "mine map" so we can avoid the ones we can detect
	// MarkDetectableMines(pSoldier);

	// whether last attack hit or not doesn't matter once control has been lost
	pSoldier->aiData.bLastAttackHit = FALSE;

	// get an up-to-date alert status for this guy
	DecideAlertStatus(pSoldier);

	if (pSoldier->aiData.bAlertStatus == STATUS_YELLOW)
	{
		SkipCoverCheck = FALSE;
		DebugAI(AI_MSG_INFO, pSoldier, String("RefreshAI: disable SkipCoverCheck in yellow AI"));
	}
	if (!gGameExternalOptions.fEnemyTanksCanMoveInTactical && ARMED_VEHICLE(pSoldier))//dnl ch64 290813 tanks don't have move animations
	{
		SkipCoverCheck = TRUE;
		DebugAI(AI_MSG_INFO, pSoldier, String("RefreshAI: enable SkipCoverCheck for armed vehicle"));
	}

	// if he's in battle or knows opponents are here
	if (gfTurnBasedAI)
	{
		if ((pSoldier->aiData.bAlertStatus == STATUS_BLACK) || (pSoldier->aiData.bAlertStatus == STATUS_RED))
		{
			// always freshly rethink things at start of his turn
			pSoldier->aiData.bNewSituation = IS_NEW_SITUATION;
		}
		else
		{
			// make sure any paths stored during out last AI decision but not reacted
			// to (probably due to lack of APs) get re-tested by the ExecuteAction()
			// function in AI, since the->pathing.sDestination may no longer be legal now!
			pSoldier->pathing.bPathStored = FALSE;

			// if not currently engaged, or even alerted
			// take a quick look around to see if any friends seem to be in trouble
			ManChecksOnFriends(pSoldier);

			// allow stationary GREEN Civilians to turn again at least 1/turn!
		}
		pSoldier->aiData.bLastAction = AI_ACTION_NONE;

	}
}


void AIDecideRadioAnimation( SOLDIERTYPE *pSoldier )
{
	if ( pSoldier->ubBodyType != REGMALE && pSoldier->ubBodyType != BIGMALE )
	{
		// no animation available
		ActionDone( pSoldier );
		return;
	}

	if ( PTR_CIVILIAN && pSoldier->ubCivilianGroup != KINGPIN_CIV_GROUP )
	{
		// don't play anim
		ActionDone( pSoldier );
		return;
	}

	// sevenfm: no radio animation for invisible soldiers
	if (pSoldier->bVisible == FALSE)
	{
		// don't play animation
		ActionDone(pSoldier);
		return;
	}

	// sevenfm: no radio animation in water
	if (Water(pSoldier->sGridNo, pSoldier->pathing.bLevel))
	{
		// don't play animation
		ActionDone(pSoldier);
		return;
	}

	// sevenfm: only allow radio animation on initial red alert
	if (gTacticalStatus.Team[pSoldier->bTeam].bAwareOfOpposition || SectorJammed())
	{
		// don't play animation
		ActionDone(pSoldier);
		return;
	}

	switch( gAnimControl[ pSoldier->usAnimState ].ubEndHeight )
	{
	case ANIM_STAND:

		pSoldier->EVENT_InitNewSoldierAnim( AI_RADIO, 0 , FALSE );
		break;

	case ANIM_CROUCH:

		pSoldier->EVENT_InitNewSoldierAnim( AI_CR_RADIO, 0 , FALSE );
		break;

	case ANIM_PRONE:

		ActionDone( pSoldier );
		break;
	}
}

UINT32 GetTankCannonIndex()
{
	for ( UINT32 i = 0; i < gMAXITEMS_READ; ++i )
	{
		if (ItemIsCannon(i))
		{
			return Item[i].uiIndex;
		}
	}

	return 0;
}



INT8 ExecuteAction(SOLDIERTYPE *pSoldier)
{
	INT32 iRetCode;
	//NumMessage("ExecuteAction - Guy#",pSoldier->ubID);
	//ScreenMsg(FONT_MCOLOR_LTRED, MSG_INTERFACE, L"Execute action: [%d] %s %s data %d", pSoldier->ubID, pSoldier->GetName(), utf8_to_wstring(std::string(szAction[pSoldier->aiData.bAction])), pSoldier->aiData.usActionData);

	// in most cases, merc will change location, or may cause damage to opponents,
	// so a new cover check will be necessary.  Exceptions handled individually.
	if ( gGameExternalOptions.fEnemyTanksCanMoveInTactical || !ARMED_VEHICLE( pSoldier ) || !ENEMYROBOT( pSoldier ) )//dnl ch64 290813
		SkipCoverCheck = FALSE;

	// reset this field, too
	pSoldier->aiData.bLastAttackHit = FALSE;

	// WANNE.TANK: Choose cannon or rocket
	UINT16 usHandItem = pSoldier->inv[HANDPOS].usItem;

	INT8 bSlot;
	SoldierID usSoldierIndex; // added by SANDRO

#ifdef TESTAICONTROL
	if (gfTurnBasedAI || gTacticalStatus.fAutoBandageMode)
	{
		DebugAI( String( "%d does %s (a.d. %d) in %d with %d APs left", pSoldier->ubID.i, gzActionStr[pSoldier->aiData.bAction], pSoldier->aiData.usActionData, pSoldier->sGridNo, pSoldier->bActionPoints ) );
	}
#endif

	DebugAI( String( "%d does %s (a.d. %d) at time %u", pSoldier->ubID.i, gzActionStr[pSoldier->aiData.bAction], pSoldier->aiData.usActionData, GetJA2Clock() ) );

	// 0verhaul:  The decideaction stage does so many path plots and overrides that
	// relying on a stored path from there is a bad idea.
	pSoldier->pathing.usPathDataSize = pSoldier->pathing.usPathIndex = pSoldier->pathing.bPathStored = 0;

	// sevenfm: update fast forward mode
	UpdateFastForwardMode(pSoldier, pSoldier->aiData.bAction);

	switch (pSoldier->aiData.bAction)
    {
        case AI_ACTION_NONE:                  // maintain current position & facing
            // do nothing
            break;

        case AI_ACTION_WAIT:									 // hold AI_ACTION_NONE for a specified time
            if (gfTurnBasedAI)
            {
                // probably an action set as a next-action in the realtime prior to combat
                // do nothing
            }
            else
            {
                RESETTIMECOUNTER( pSoldier->timeCounters.AICounter, pSoldier->aiData.usActionData );
                if (pSoldier->ubProfile != NO_PROFILE)
                {
                    //DebugMsg( TOPIC_JA2, DBG_LEVEL_0, String( "%s waiting %d from %d", pSoldier->name, pSoldier->timeCounters.AICounter, GetJA2Clock() ) );
                }
            }
            ActionDone( pSoldier );
            break;

        case AI_ACTION_CHANGE_FACING:         // turn this way & that to look
            // as long as we don't see anyone new, cover won't have changed
            // if we see someone new, it will cause a new situation & remove this
            // 0verhaul:  If turning and not moving, set the final destination to the current position
            pSoldier->pathing.sFinalDestination = pSoldier->sGridNo;
            SkipCoverCheck = TRUE;

#ifdef DEBUGDECISIONS
            STR tempstr;
            sprintf( tempstr, "ExecuteAction: SkipCoverCheck ON\n" );
            DebugAI (tempstr);
#endif
            SendSoldierSetDesiredDirectionEvent( pSoldier, pSoldier->aiData.usActionData );
            // now we'll have to wait for the turning to finish; no need to call TurnSoldier here
            break;

        case AI_ACTION_PICKUP_ITEM:					 // grab something!
            SoldierPickupItem( pSoldier, pSoldier->aiData.uiPendingActionData1, pSoldier->aiData.usActionData, 0 );
            break;

        case AI_ACTION_DROP_ITEM:					 // drop item in hand
            //CHRISL: If we have a weapon in both hands, we need to drop the weapon that isn't usable
            if(pSoldier->inv[HANDPOS].fFlags & OBJECT_AI_UNUSABLE)
            {
                SoldierDropItem( pSoldier, &(pSoldier->inv[HANDPOS]) );
                DeleteObj( &(pSoldier->inv[HANDPOS]) );
            }
            if(pSoldier->inv[SECONDHANDPOS].exists() == true && Item[pSoldier->inv[SECONDHANDPOS].usItem].usItemClass == IC_GUN && pSoldier->inv[SECONDHANDPOS].fFlags & OBJECT_AI_UNUSABLE)
            {
                SoldierDropItem( pSoldier, &(pSoldier->inv[SECONDHANDPOS]) );
                DeleteObj( &(pSoldier->inv[SECONDHANDPOS]) );
            }
            // 0verhaul:  Moved into PickDropAnimation because when something is dropped while crouched there's nothing to wait for
            // pSoldier->aiData.bAction = AI_ACTION_PENDING_ACTION;
            break;

            // fall through
        case AI_ACTION_RANDOM_PATROL:         // move towards a particular location
        case AI_ACTION_SEEK_FRIEND:           // move towards friend in trouble
        case AI_ACTION_SEEK_OPPONENT:         // move towards a reported opponent
        case AI_ACTION_TAKE_COVER:            // run for nearest cover from threat
        case AI_ACTION_GET_CLOSER:            // move closer to a strategic location

        case AI_ACTION_POINT_PATROL:          // move towards next patrol point
        case AI_ACTION_LEAVE_WATER_GAS:       // seek nearest spot of ungassed land
        case AI_ACTION_SEEK_NOISE:            // seek most important noise heard
        case AI_ACTION_RUN_AWAY:              // run away from nearby opponent(s)

			if (!is_networked)
			{
				// SANDRO - ENEMY TAUNTS
				if (gGameSettings.fOptions[TOPTION_ALLOW_TAUNTS] == TRUE && 
					( ( pSoldier->bTeam == ENEMY_TEAM && SOLDIER_CLASS_ENEMY( pSoldier->ubSoldierClass ) && pSoldier->bVisible != -1 ) ||
					( pSoldier->bTeam == MILITIA_TEAM && SOLDIER_CLASS_MILITIA( pSoldier->ubSoldierClass ) && pSoldier->bVisible != -1 ) ) )
				{
					if (pSoldier->aiData.bAction == AI_ACTION_SEEK_NOISE )
						PossiblyStartEnemyTaunt( pSoldier, TAUNT_SEEK_NOISE );
					else if (pSoldier->aiData.bAction == AI_ACTION_RUN_AWAY )
						PossiblyStartEnemyTaunt( pSoldier, TAUNT_RUN_AWAY );

					if ( !Random( 5 ) && pSoldier->IsZombie( ) )
					{
						// Madd:  Zombies randomly moan...
						pSoldier->DoMercBattleSound( (INT8)( BATTLE_SOUND_LAUGH1 ) );
					}
				}
			}
        case AI_ACTION_APPROACH_MERC:				 // walk up to someone to talk
        case AI_ACTION_TRACK:								 // track by ground scent
        case AI_ACTION_EAT:									 // monster approaching corpse
        case AI_ACTION_SCHEDULE_MOVE:
        case AI_ACTION_WALK:
        case AI_ACTION_WITHDRAW:
        case AI_ACTION_FLANK_LEFT:
        case AI_ACTION_FLANK_RIGHT:
        case AI_ACTION_RUN:
        case AI_ACTION_MOVE_TO_CLIMB:
        {
            if ( pSoldier->aiData.bAction == AI_ACTION_MOVE_TO_CLIMB )
            {
                DebugMsg (TOPIC_JA2,DBG_LEVEL_3,"Executing: AI_ACTION_MOVE_TO_CLIMB");
                DebugMsg (TOPIC_JA2,DBG_LEVEL_3,String("Soldier GridNo = %d, action data = %d ", pSoldier->sGridNo , pSoldier->aiData.usActionData));
            }

            if ( gfTurnBasedAI && pSoldier->aiData.bAlertStatus <= STATUS_BLACK )
            {			
                if (TileIsOutOfBounds(pSoldier->sLastTwoLocations[0]))
                {
                    pSoldier->sLastTwoLocations[0] = pSoldier->sGridNo;
                }			
                else if (TileIsOutOfBounds(pSoldier->sLastTwoLocations[1]))
                {
                    pSoldier->sLastTwoLocations[1] = pSoldier->sGridNo;
                }
                // check for loop
                else if ( pSoldier->aiData.usActionData == pSoldier->sLastTwoLocations[1] && pSoldier->sGridNo == pSoldier->sLastTwoLocations[0] )
                {
                    DebugAI( String( "%d in movement loop, aborting turn", pSoldier->ubID.i ) );

                    // loop found!
                    ActionDone( pSoldier );
                    EndAIGuysTurn( pSoldier );
                }
                else
                {
                    pSoldier->sLastTwoLocations[0] = pSoldier->sLastTwoLocations[1];
                    pSoldier->sLastTwoLocations[1] = pSoldier->sGridNo;
                }
            }

            // Randomly do growl...
            if ( pSoldier->ubBodyType == BLOODCAT )
            {
                if ( ( gTacticalStatus.uiFlags & INCOMBAT ) )
                {
                    if ( Random( 2 ) == 0 )
                    {
                        PlaySoldierJA2Sample( pSoldier->ubID, ( BLOODCAT_GROWL_1 + Random( 4 ) ), RATE_11025, SoundVolume( HIGHVOLUME, pSoldier->sGridNo ), 1, SoundDir( pSoldier->sGridNo ), TRUE );
                    }
                }
            }

            // on YELLOW/GREEN status, NPCs keep the actions from turn to turn
            // (newSituation is intentionally NOT set in NewSelectedNPC()), so the
            // possibility exists that NOW the actionData is no longer a valid
            // NPC->pathing.sDestination (path got blocked, someone is now standing at that
            // gridno, etc.)  So we gotta check again that the->pathing.sDestination's legal!

            // Taro: use the first safe leg for enemy seek and flank movement.
            const bool climbApproach = pSoldier->aiData.bAction == AI_ACTION_MOVE_TO_CLIMB;
            if ((climbApproach || pSoldier->aiData.bAction == AI_ACTION_TAKE_COVER) &&
                pSoldier->ubID.i < TOTAL_SOLDIERS)
            {
                const auto stop = safeMovementStops[pSoldier->ubID.i];
                if (stop.protectedCover && stop.action == pSoldier->aiData.bAction &&
                    stop.grid == pSoldier->aiData.usActionData)
                {
                    const INT32 origin = pSoldier->sGridNo;
                    const auto leg = FindProtectedCoverPath(pSoldier, stop.grid, stop.stance, stop.shotAP, climbApproach);
                    const bool started = StartProtectedCoverPath(pSoldier, stop, leg);
                    TraceAIDecision(pSoldier, climbApproach ? "ROOF_APPROACH" : "BLACK_COVER_PATH", "stop=%d status=%s mode=%u",
                        stop.grid, started ? "applied" : "blocked", static_cast<unsigned>(pSoldier->usUIMovementMode));
                    if (started)
                    {
                        if (!climbApproach && pSoldier->aiData.bAlertStatus == STATUS_BLACK)
                            lastCoverMoves[pSoldier->ubID.i] = {{stop.grid, enemyMovementTurn,
                                gWorldSectorX, gWorldSectorY, gbWorldSectorZ}, origin};
                        pSoldier->pathing.sBlackList = NOWHERE;
                        break;
                    }
                    CancelAIAction(pSoldier, FORCE);
                    EndAIGuysTurn(pSoldier);
                    return FALSE;
                }
            }

            // Taro: red-alert Hide normally enters dispatch with a stock cover tile.
            // Try the same posture-aware path to it before falling back to the engine route.
            if (pSoldier->aiData.bAction == AI_ACTION_TAKE_COVER && gfTurnBasedAI && !is_networked &&
                pSoldier->bTeam == ENEMY_TEAM && pSoldier->aiData.bAlertStatus == STATUS_RED &&
                IS_MERC_BODY_TYPE(pSoldier) && !pSoldier->IsZombie() && !pSoldier->MercInWater() &&
                pSoldier->ubID.i < TOTAL_SOLDIERS && !pSoldier->ubQuoteActionID &&
                TileIsOutOfBounds(pSoldier->sAbsoluteFinalDestination) &&
                pSoldier->aiData.bNextAction == AI_ACTION_NONE && !GetRouteVisibility(pSoldier).contacts.empty())
            {
                const SafeMovementStop stop{pSoldier->aiData.usActionData, AI_ACTION_TAKE_COVER, ANIM_CROUCH, false};
                const auto leg = FindProtectedCoverPath(pSoldier, stop.grid, stop.stance, 0);
                if (!leg.tiles.empty())
                {
                    auto& pending = safeMovementStops[pSoldier->ubID.i];
                    pending = stop;
                    if (StartProtectedCoverPath(pSoldier, stop, leg))
                    {
                        TraceAIDecision(pSoldier, "HIDE_COVER_PATH", "stop=%d mode=%u movementAP=%d exposedSteps=%d",
                            stop.grid, static_cast<unsigned>(leg.movementMode), leg.movementAP, leg.exposedSteps);
                        pSoldier->pathing.sBlackList = NOWHERE;
                        break;
                    }
                    pending = {};
                }
            }

            const int routeStartingAP = pSoldier->bActionPoints;
            const UINT16 routeStartingAnimation = pSoldier->usAnimState;
            // Taro: a newly chosen flank starts a fresh leg after an interrupted move.
            if (gfTurnBasedAI && !is_networked && pSoldier->bTeam == ENEMY_TEAM &&
                IS_MERC_BODY_TYPE(pSoldier) && pSoldier->pathing.bLevel == 0 &&
                pSoldier->bActionPoints > 0 && pSoldier->flags.fNoAPToFinishMove &&
                (pSoldier->aiData.bAction == AI_ACTION_FLANK_LEFT || pSoldier->aiData.bAction == AI_ACTION_FLANK_RIGHT ||
                    (pSoldier->aiData.bAction == AI_ACTION_SEEK_OPPONENT && pSoldier->ubID.i < TOTAL_SOLDIERS &&
                        (routeTraceThreats[pSoldier->ubID.i].advanceToContact ||
                            (pSoldier->aiData.fAIFlags & AI_CAUTIOUS)))))
                pSoldier->AdjustNoAPToFinishMove(FALSE);
            const bool safeLeg = DispatchSafeGroundLeg(pSoldier);
            if (safeLeg || DispatchBudgetedFallback(pSoldier))
            {
                if (pSoldier->aiData.bAction == AI_ACTION_NONE)
                    return FALSE;
                TraceAIRouteVisibility(pSoldier, routeStartingAP, routeStartingAnimation, safeLeg ? "safe_leg" : "budgeted_fallback");
                pSoldier->pathing.sBlackList = NOWHERE;
                break;
            }

            // optimization - Ian (if up-to-date path is known, do not check again)
            if (!pSoldier->pathing.bPathStored)
            {			
                if ( (!TileIsOutOfBounds(pSoldier->sAbsoluteFinalDestination) || gTacticalStatus.fAutoBandageMode) && !(gTacticalStatus.uiFlags & INCOMBAT) )
                {
                    // NPC system move, allow path through
                    if (LegalNPCDestination(pSoldier,pSoldier->aiData.usActionData,ENSURE_PATH,WATEROK, PATH_THROUGH_PEOPLE ))
                    {
                        // optimization - Ian: prevent another path call in SetNewCourse()
                        pSoldier->pathing.bPathStored = TRUE;
                    }
                }
                else
                {
                    if (LegalNPCDestination(pSoldier,pSoldier->aiData.usActionData,ENSURE_PATH,WATEROK, 0))
                    {
                        // optimization - Ian: prevent another path call in SetNewCourse()
                        pSoldier->pathing.bPathStored = TRUE;
                    }
                }

                // if we STILL don't have a path
                if ( !pSoldier->pathing.bPathStored )
                {
                    // Check if we were told to move by NPC stuff				
                    if ( !TileIsOutOfBounds(pSoldier->sAbsoluteFinalDestination) && !(gTacticalStatus.uiFlags & INCOMBAT) )
                    {
                        //ScreenMsg( FONT_MCOLOR_LTYELLOW, MSG_ERROR, L"AI %s failed to get path for dialogue-related move!", pSoldier->name );

                        // Are we close enough?
                        if ( !ACTING_ON_SCHEDULE( pSoldier ) && SpacesAway( pSoldier->sGridNo, pSoldier->sAbsoluteFinalDestination ) < 4 )
                        {
                            // This is close enough...
                            ReplaceLocationInNPCDataFromProfileID( pSoldier->ubProfile, pSoldier->sAbsoluteFinalDestination, pSoldier->sGridNo );
                            NPCGotoGridNo( pSoldier->ubProfile, pSoldier->sGridNo, (UINT8) (pSoldier->ubQuoteRecord - 1) );
                        }
                        else
                        {
                            // This is important, so try taking a path through people (and bumping them aside)
                            if (LegalNPCDestination(pSoldier,pSoldier->aiData.usActionData,ENSURE_PATH,WATEROK, PATH_THROUGH_PEOPLE))
                            {
                                // optimization - Ian: prevent another path call in SetNewCourse()
                                pSoldier->pathing.bPathStored = TRUE;
                            }
                            else
                            {
                                // Have buddy wait a while...
                                pSoldier->aiData.bNextAction = AI_ACTION_WAIT;
                                pSoldier->aiData.usNextActionData = (UINT16)REALTIME_AI_DELAY;
                            }
                        }

                        if (!pSoldier->pathing.bPathStored)
                        {
							DebugAI(AI_MSG_INFO, pSoldier, String("CancelAIAction: no path stored, could not find path"));
                            CancelAIAction(pSoldier,FORCE);
                            return(FALSE);         // nothing is in progress
                        }
                    }
                    else
                    {
						DebugAI(AI_MSG_INFO, pSoldier, String("CancelAIAction: no path stored"));
                        CancelAIAction(pSoldier,FORCE);
                        return(FALSE);         // nothing is in progress
                    }
                }
            }

            // add on anything necessary to traverse off map edge
            switch( pSoldier->ubQuoteActionID )
            {
            case QUOTE_ACTION_ID_TRAVERSE_EAST:
                pSoldier->sOffWorldGridNo = pSoldier->aiData.usActionData;
                AdjustSoldierPathToGoOffEdge( pSoldier, pSoldier->aiData.usActionData, EAST );
                break;
            case QUOTE_ACTION_ID_TRAVERSE_SOUTH:
                pSoldier->sOffWorldGridNo = pSoldier->aiData.usActionData;
                AdjustSoldierPathToGoOffEdge( pSoldier, pSoldier->aiData.usActionData, SOUTH );
                break;
            case QUOTE_ACTION_ID_TRAVERSE_WEST:
                pSoldier->sOffWorldGridNo = pSoldier->aiData.usActionData;
                AdjustSoldierPathToGoOffEdge( pSoldier, pSoldier->aiData.usActionData, WEST );
                break;
            case QUOTE_ACTION_ID_TRAVERSE_NORTH:
                pSoldier->sOffWorldGridNo = pSoldier->aiData.usActionData;
                AdjustSoldierPathToGoOffEdge( pSoldier, pSoldier->aiData.usActionData, NORTH );
                break;
            default:
                break;
            }

            {
                // Taro: use the same visibility penalty if execution needs to plot the route again.
                const ScopedAIPathExposure exposure(pSoldier, pSoldier->aiData.bAction);
                NewDest(pSoldier,pSoldier->aiData.usActionData);    // set new->pathing.sDestination to actionData
            }

            // make sure it worked (check that pSoldier->pathing.sDestination == pSoldier->aiData.usActionData)
            if (pSoldier->pathing.sFinalDestination != pSoldier->aiData.usActionData)
            {
#ifdef BETAVERSION
                // this should NEVER happen, indicates AI picked an illegal spot!
                sprintf(tempstr,"ExecuteAction: ERROR - %s tried MOVE to gridno %d, NewDest failed, action %d CANCELED",
                    pSoldier->name,pSoldier->aiData.usActionData,pSoldier->aiData.bAction);

#ifdef RECORDNET
                fprintf(NetDebugFile,"\n%s\n\n",tempstr);
#endif

                PopMessage(tempstr);

                sprintf(tempstr,"BLACK-LISTING gridno %d for %s",pSoldier->aiData.usActionData,pSoldier->name);
                PopMessage(tempstr);

                SaveGame(ERROR_SAVE);
#endif
                // temporarily black list this gridno to stop enemy from going there
                pSoldier->pathing.sBlackList = (INT16) pSoldier->aiData.usActionData;

                DebugAI( String( "Setting blacklist for %d to %d", pSoldier->ubID.i, pSoldier->pathing.sBlackList ) );
				DebugAI(AI_MSG_INFO, pSoldier, String("CancelAIAction: sFinalDestination != usActionData"));

                CancelAIAction(pSoldier,FORCE);
                return(FALSE);         // nothing is in progress
            }

            // Taro: log visibility along the route that the engine accepted.
            TraceAIRouteVisibility(pSoldier, routeStartingAP, routeStartingAnimation, "stock");

            // cancel any old black-listed gridno, got a valid new->pathing.sDestination
            pSoldier->pathing.sBlackList = NOWHERE;
            break;
        }

        case AI_ACTION_ESCORTED_MOVE:         // go where told to by escortPlayer
            // since this is a delayed move, gotta make sure that it hasn't become
            // illegal since escort orders were issued (->pathing.sDestination/route blocked).
            // So treat it like a CONTINUE movement, and handle errors that way
            if (!TryToResumeMovement(pSoldier,pSoldier->aiData.usActionData))
            {
                // don't black-list anything here, and action already got canceled
                return(FALSE);         // nothing is in progress
            }

            // cancel any old black-listed gridno, got a valid new->pathing.sDestination
            pSoldier->pathing.sBlackList = NOWHERE;
            break;

        case AI_ACTION_TOSS_PROJECTILE:       // throw grenade at/near opponent(s)
            LoadWeaponIfNeeded(pSoldier);
            // drop through here...
			PossiblyStartEnemyTaunt( pSoldier, TAUNT_THROW_GRENADE );


        case AI_ACTION_KNIFE_MOVE:            // preparing to stab opponent
            if (pSoldier->aiData.bAction == AI_ACTION_KNIFE_MOVE) // if statement because toss falls through
            {
                pSoldier->usUIMovementMode = DetermineMovementMode( pSoldier, AI_ACTION_KNIFE_MOVE );
            }

            // fall through
        case AI_ACTION_FIRE_GUN:              // shoot at nearby opponent
		case AI_ACTION_THROW_KNIFE:						// throw knife at nearby opponent
			// randomly decide whether to say civ quote
		{
			UINT16 usItem = pSoldier->inv[HANDPOS].usItem;
			if (Item[usItem].usItemClass == IC_GUN)
				PossiblyStartEnemyTaunt(pSoldier, TAUNT_FIRE_GUN, pSoldier->ubOppNum);
			else if (ItemIsGrenadeLauncher(usItem) || ItemIsMortar(usItem) || ItemIsRocketLauncher(usItem))
				PossiblyStartEnemyTaunt(pSoldier, TAUNT_FIRE_LAUNCHER, pSoldier->ubOppNum);
			else if (pSoldier->aiData.bAction == AI_ACTION_TOSS_PROJECTILE && Item[usItem].usItemClass == IC_THROWN && !ItemIsFlare(usItem))
				PossiblyStartEnemyTaunt(pSoldier, TAUNT_THROW_KNIFE, pSoldier->ubOppNum);
			else if (pSoldier->aiData.bAction == AI_ACTION_KNIFE_MOVE)
			{
				if (Item[usItem].usItemClass == IC_BLADE)
					PossiblyStartEnemyTaunt(pSoldier, TAUNT_CHARGE_BLADE);
				else if (Item[usItem].usItemClass == IC_PUNCH)
					PossiblyStartEnemyTaunt(pSoldier, TAUNT_CHARGE_HTH);
			}
		}
            // CC, ATE here - I put in some TEMP randomness...
			if (!is_networked)
			{
				if ( Random( 50 ) == 0 && gGameSettings.fOptions[TOPTION_ALLOW_TAUNTS] == FALSE &&
						IS_MERC_BODY_TYPE( pSoldier ) && pSoldier->ubProfile == NO_PROFILE && pSoldier->bVisible != -1)
				{
					StartCivQuote( pSoldier );
				}
			}
#ifdef RECORDNET
            fprintf(NetDebugFile,"\tExecuteAction: %d calling HandleItem(), inHand %d, actionData %d, anitype %d, oldani %d\n",
                pSoldier->ubID,pSoldier->inv[HANDPOS].item,pSoldier->aiData.usActionData,pSoldier->anitype[pSoldier->anim],pSoldier->oldani);
#endif

#ifdef TESTVERSION
            if (pSoldier->aiData.bAction == AI_ACTION_KNIFE_MOVE)
            {
                sprintf(tempstr,"TEST MSG: %s is about to go stab %s. MAKE SURE HE DOES!",
                    pSoldier->name,
                    ExtMen[WhoIsThere(pSoldier->aiData.usActionData)].name);

                SimulMessage(tempstr,3000,NODECRYPT);
            }
#endif

            if ( pSoldier->aiData.bAction == AI_ACTION_TOSS_PROJECTILE && IsGrenadeLauncherAttached(&pSoldier->inv[HANDPOS]) )
                usHandItem = GetAttachedGrenadeLauncher(&pSoldier->inv[HANDPOS]);

            iRetCode = HandleItem( pSoldier, pSoldier->aiData.usActionData, pSoldier->bTargetLevel, usHandItem, FALSE );
            if ( iRetCode != ITEM_HANDLE_OK)
            {
                if ( iRetCode != ITEM_HANDLE_BROKEN ) // if the item broke, this is 'legal' and doesn't need reporting
                {
                    DebugAI( String( "AI %d got error code %d from HandleItem, doing action %d, has %d APs... aborting deadlock!", pSoldier->ubID.i, iRetCode, pSoldier->aiData.bAction, pSoldier->bActionPoints ) );
                    ScreenMsg( FONT_MCOLOR_LTYELLOW, MSG_BETAVERSION, L"AI %d got error code %ld from HandleItem, doing action %d... aborting deadlock!", pSoldier->ubID, iRetCode, pSoldier->aiData.bAction );
                }
				DebugAI(AI_MSG_INFO, pSoldier, String("CancelAIAction: !ITEM_HANDLE_OK"));
                CancelAIAction( pSoldier, FORCE);
#ifdef TESTAICONTROL
                if (gfTurnBasedAI)
                {
                    DebugAI( String("Ending turn for %d because of error from HandleItem", pSoldier->ubID.i ) );
                }
#endif
                EndAIGuysTurn( pSoldier );
            }
            break;

        case AI_ACTION_PULL_TRIGGER:          // activate an adjacent panic trigger

            // turn to face trigger first
            if ( FindStructure( pSoldier->sGridNo + DirectionInc( NORTH ), STRUCTURE_SWITCH ) )
            {
                SendSoldierSetDesiredDirectionEvent( pSoldier, NORTH );
            }
            else
            {
                SendSoldierSetDesiredDirectionEvent( pSoldier, WEST );
            }

            pSoldier->EVENT_InitNewSoldierAnim( AI_PULL_SWITCH, 0 , FALSE );

            DeductPoints( pSoldier, APBPConstants[AP_PULL_TRIGGER], 0 );

            //gTacticalStatus.fPanicFlags					= 0; // turn all flags off
            gTacticalStatus.ubTheChosenOne			= NOBODY;
            break;

        case AI_ACTION_USE_DETONATOR:
            //gTacticalStatus.fPanicFlags					= 0; // turn all flags off
            gTacticalStatus.ubTheChosenOne			= NOBODY;
            //gTacticalStatus.sPanicTriggerGridno	= NOWHERE;

            // grab detonator and set off bomb(s)
            DeductPoints( pSoldier, APBPConstants[AP_USE_REMOTE], APBPConstants[BP_USE_DETONATOR]);// pay for it!
            //SetOffPanicBombs(1000,COMMUNICATE);    // BOOOOOOOOOOOOOOOOOOOOM!!!!!
            SetOffPanicBombs( pSoldier->ubID, 0 );

            // action completed immediately, cancel it right away
            pSoldier->aiData.usActionData = NOWHERE;
            pSoldier->aiData.bLastAction = pSoldier->aiData.bAction;
            pSoldier->aiData.bAction = AI_ACTION_NONE;
            return(FALSE);           // no longer in progress

            break;

        case AI_ACTION_RED_ALERT:             // tell friends opponent(s) seen
            // if a computer merc, and up to now they didn't know you're here
            if (!(pSoldier->flags.uiStatusFlags & SOLDIER_PC) && ( !(gTacticalStatus.Team[pSoldier->bTeam].bAwareOfOpposition) || ( ( gTacticalStatus.fPanicFlags & PANIC_TRIGGERS_HERE ) && gTacticalStatus.ubTheChosenOne == NOBODY ) ) )
            {
                HandleInitialRedAlert(pSoldier->bTeam, TRUE);

				pSoldier->usSoldierFlagMask |= SOLDIER_RAISED_REDALERT;

				// SANDRO - ENEMY TAUNTS
				PossiblyStartEnemyTaunt( pSoldier, TAUNT_ALERT );
            }
			else
			{
				// sevenfm: if it's not initial RED ALERT and we are informing others
				PossiblyStartEnemyTaunt( pSoldier, TAUNT_INFORM_ABOUT );
			}
            
            //ScreenMsg( FONT_MCOLOR_LTYELLOW, MSG_BETAVERSION, L"Debug: AI radios your position!" );
            // DROP THROUGH HERE!
        case AI_ACTION_YELLOW_ALERT:          // tell friends opponent(s) heard
            //ScreenMsg( FONT_MCOLOR_LTYELLOW, MSG_BETAVERSION, L"Debug: AI radios about a noise!" );
            /*
            NetSend.msgType = NET_RADIO_SIGHTINGS;
            NetSend.ubID  = pSoldier->ubID;

            SendNetData(ALL_NODES);
            */
            DeductPoints(pSoldier,APBPConstants[AP_RADIO],APBPConstants[BP_RADIO], AFTERACTION_INTERRUPT); // pay for it!
            
            RadioSightings(pSoldier,EVERYBODY,pSoldier->bTeam);      // about everybody
            // action completed immediately, cancel it right away

            // ATE: Change to an animation!
            AIDecideRadioAnimation( pSoldier );

			// SANDRO - ENEMY TAUNTS
			if (pSoldier->aiData.bAction == AI_ACTION_YELLOW_ALERT )
				PossiblyStartEnemyTaunt( pSoldier, TAUNT_SUSPICIOUS );				

            break;

        case AI_ACTION_CREATURE_CALL:									// creature calling to others

            DeductPoints(pSoldier,APBPConstants[AP_RADIO],APBPConstants[BP_RADIO], AFTERACTION_INTERRUPT); // pay for it!
            CreatureCall( pSoldier );

            break;

        case AI_ACTION_CHANGE_STANCE:                // crouch
            if ( gAnimControl[ pSoldier->usAnimState ].ubHeight == pSoldier->aiData.usActionData )
            {
                // abort!
                ActionDone( pSoldier );
                return( FALSE );
            }

            SkipCoverCheck = TRUE;

#ifdef DEBUGDECISIONS
            sprintf( tempstr, "ExecuteAction: SkipCoverCheck ON\n" );
            DebugAI (tempstr);
#endif
            SendChangeSoldierStanceEvent( pSoldier, (UINT8) pSoldier->aiData.usActionData );
            break;

        case AI_ACTION_COWER:
            // make sure action data is set right
            if ( pSoldier->flags.uiStatusFlags & SOLDIER_COWERING )
            {
                // nothing to do!
                ActionDone( pSoldier );
                return( FALSE );
            }
            else
            {
                pSoldier->aiData.usActionData = ANIM_CROUCH;
                pSoldier->SetSoldierCowerState( TRUE );
            }
            break;

        case AI_ACTION_STOP_COWERING:
			if (pSoldier->flags.uiStatusFlags & SOLDIER_COWERING)
			{
				// stop cowering for civilians
				pSoldier->aiData.usActionData = ANIM_STAND;
				pSoldier->SetSoldierCowerState(FALSE);
			}
			else if (SoldierAI(pSoldier) && (pSoldier->usAnimState == COWERING || pSoldier->usAnimState == COWERING_PRONE))
			{
				// sevenfm: stop cowering for soldiers
				if (pSoldier->usAnimState == COWERING)
				{
					if (gAnimControl[pSoldier->usAnimState].ubEndHeight == ANIM_STAND)
					{
						pSoldier->ubDesiredHeight = ANIM_STAND;
						pSoldier->EVENT_InitNewSoldierAnim(END_COWER, 0, FALSE);
					}
					else if (gAnimControl[pSoldier->usAnimState].ubEndHeight == ANIM_CROUCH)
					{
						pSoldier->ubDesiredHeight = ANIM_CROUCH;
						pSoldier->EVENT_InitNewSoldierAnim(END_COWER_CROUCHED, 0, FALSE);
					}
				}
				else if (pSoldier->usAnimState == COWERING_PRONE)
				{
					if (gAnimControl[pSoldier->usAnimState].ubEndHeight == ANIM_PRONE)
					{
						pSoldier->ubDesiredHeight = ANIM_PRONE;
						pSoldier->EVENT_InitNewSoldierAnim(END_COWER_PRONE, 0, FALSE);
					}
				}
				// clear cowering flag
				pSoldier->flags.uiStatusFlags &= (~SOLDIER_COWERING);
				ActionDone(pSoldier);
			}
			else
			{
				// nothing to do!
				ActionDone(pSoldier);
				return(FALSE);
			}
            break;

        case AI_ACTION_GIVE_AID:              // help injured/dying friend
            //pSoldier->usUIMovementMode = RUNNING;
            iRetCode = HandleItem( pSoldier, pSoldier->aiData.usActionData, 0, pSoldier->inv[HANDPOS].usItem, FALSE );
            if ( iRetCode != ITEM_HANDLE_OK)
            {
				DebugAI(AI_MSG_INFO, pSoldier, String("CancelAIAction: AI_ACTION_GIVE_AID: !ITEM_HANDLE_OK"));
#ifdef JA2BETAVERSION
                ScreenMsg( FONT_MCOLOR_LTYELLOW, MSG_ERROR, L"AI %d got error code %ld from HandleItem, doing action %d... aborting deadlock!", pSoldier->ubID, iRetCode, pSoldier->aiData.bAction );
#endif
                CancelAIAction( pSoldier, FORCE);
#ifdef TESTAICONTROL
                if (gfTurnBasedAI)
                {
                    DebugAI( String("Ending turn for %d because of error from HandleItem", pSoldier->ubID.i ) );
                }
#endif
                EndAIGuysTurn( pSoldier );
            }
            break;

        case AI_ACTION_OPEN_OR_CLOSE_DOOR:
        case AI_ACTION_UNLOCK_DOOR:
        case AI_ACTION_LOCK_DOOR:
            {
                STRUCTURE *		pStructure;
                UINT8					ubDirection;
                    INT32					sDoorGridNo;

                ubDirection = GetDirectionFromGridNo( pSoldier->aiData.usActionData, pSoldier );
                if (ubDirection == EAST || ubDirection == SOUTH)
                {
                    sDoorGridNo = pSoldier->sGridNo;
                }
                else
                {
                    sDoorGridNo = pSoldier->sGridNo + DirectionInc( ubDirection );
                }

                pStructure = FindStructure( sDoorGridNo, STRUCTURE_ANYDOOR );
                if (pStructure == NULL)
                {
#ifdef JA2TESTVERSION
                    ScreenMsg( FONT_MCOLOR_LTYELLOW, MSG_ERROR, L"AI %d tried to open door it could not then find in %d", pSoldier->ubID, sDoorGridNo );
#endif
					DebugAI(AI_MSG_INFO, pSoldier, String("CancelAIAction: door: cannot find structure"));
                    CancelAIAction( pSoldier, FORCE);
#ifdef TESTAICONTROL
                    if (gfTurnBasedAI)
                    {
                        DebugAI( String("Ending turn for %d because of error opening door", pSoldier->ubID.i ) );
                    }
#endif
                    EndAIGuysTurn( pSoldier );
                }

                StartInteractiveObject( sDoorGridNo, pStructure->usStructureID, pSoldier, ubDirection );
                InteractWithInteractiveObject( pSoldier, pStructure, ubDirection );
            }
            break;

        case AI_ACTION_LOWER_GUN:
            // for now, just do "action done"
            pSoldier->InternalSoldierReadyWeapon(pSoldier->ubDirection,TRUE,FALSE);
            HandleSight(pSoldier, SIGHT_LOOK );
            ActionDone( pSoldier );
            break;

        case AI_ACTION_RAISE_GUN: //Madd: action added for snipers to ready weapon and use vision range bonuses
            pSoldier->SoldierReadyWeapon();
            HandleSight(pSoldier, SIGHT_LOOK | SIGHT_RADIO);

            //AXP 23.03.2007: Sniper deadlock fix
            //if ( pSoldier->aiData.bOrders == SNIPER && pSoldier->aiData.bLastAction == AI_ACTION_RAISE_GUN)
            if ( pSoldier->aiData.bLastAction == AI_ACTION_RAISE_GUN)
            {
				DebugAI(AI_MSG_INFO, pSoldier, String("sniper deadlock fix !!! repeated AI_ACTION_RAISE_GUN, set next action to AI_ACTION_END_TURN"));
                pSoldier->aiData.bNextAction = AI_ACTION_END_TURN;
            }

            ActionDone( pSoldier );
            break;

        case AI_ACTION_CLIMB_ROOF:
            DebugMsg (TOPIC_JA2,DBG_LEVEL_3,"Executing: AI_ACTION_CLIMB_ROOF");

            if (pSoldier->pathing.bLevel == 0)
            {
                pSoldier->BeginSoldierClimbUpRoof( );
            }
            else
            {
                pSoldier->BeginSoldierClimbDownRoof( );
            }
            break;

        case AI_ACTION_END_TURN:
            ActionDone( pSoldier );
            if (gfTurnBasedAI)
            {
                EndAIGuysTurn( pSoldier );
            }
            return( FALSE );         // nothing is in progress

        case AI_ACTION_TRAVERSE_DOWN:
            if (gfTurnBasedAI)
            {
                EndAIGuysTurn( pSoldier );
            }
            if ( pSoldier->ubProfile != NO_PROFILE )
            {
                gMercProfiles[ pSoldier->ubProfile ].bSectorZ++;
                gMercProfiles[ pSoldier->ubProfile ].fUseProfileInsertionInfo = FALSE;
            }
            TacticalRemoveSoldier( pSoldier->ubID );
            CheckForEndOfBattle( TRUE );

            return( FALSE );         // nothing is in progress

        case AI_ACTION_OFFER_SURRENDER:
            // start the offer of surrender!
            StartCivQuote( pSoldier );
            break;
        /////////////////////////////////////////////////////////////
        // SANDRO - added a possibility for enemies to try to steal your gun
        case AI_ACTION_STEAL_MOVE:            // preparing to steal opponents weapon
            
            pSoldier->aiData.ubPendingAction		= NO_PENDING_ACTION;
            pSoldier->usUIMovementMode = DetermineMovementMode( pSoldier, AI_ACTION_KNIFE_MOVE );
            usSoldierIndex = WhoIsThere2( pSoldier->aiData.usActionData, pSoldier->bTargetLevel);
            if ( usSoldierIndex != NOBODY )
			{
                MercStealFromMerc( pSoldier, usSoldierIndex );
				PossiblyStartEnemyTaunt( pSoldier, TAUNT_STEAL, usSoldierIndex );
			}

            break;
        /////////////////////////////////////////////////////////////

        case AI_ACTION_RELOAD_GUN:
            bSlot = FindAmmoToReload( pSoldier, pSoldier->aiData.usActionData, NO_SLOT );
            if(bSlot != NO_SLOT)
            {
                ReloadGun( pSoldier, &(pSoldier->inv[pSoldier->aiData.usActionData]), &(pSoldier->inv[bSlot]) );
				if (Chance(gGameExternalOptions.iChanceSayAnnoyingPhrase) || GetMagSize(&(pSoldier->inv[pSoldier->aiData.usActionData])) > 4)
					PossiblyStartEnemyTaunt( pSoldier, TAUNT_RELOAD );
                ActionDone( pSoldier );
            }
            break;

        case AI_ACTION_JUMP_WINDOW:
            {
                pSoldier->BeginSoldierClimbWindow();
				ActionDone( pSoldier );
            }
            break;

		case AI_ACTION_FREE_PRISONER:
			{
				pSoldier->FreePrisoner();
				ActionDone( pSoldier );
			}
			break;

		case AI_ACTION_USE_SKILL:
			{
				SoldierID ubID = WhoIsThere2( pSoldier->aiData.usActionData, 0 );

				BOOLEAN result = pSoldier->UseSkill(pSoldier->usAISkillUse, pSoldier->aiData.usActionData, ubID);

				// additional dialogue
				AdditionalTacticalCharacterDialogue_CallsLua( pSoldier, ADE_SKILL_RESULT, pSoldier->usAISkillUse, result );

				ActionDone( pSoldier );
			}
			break;

		case AI_ACTION_DOCTOR:
			{
				pSoldier->AIDoctorFriend();
				ActionDone( pSoldier );
			}
			break;

		case AI_ACTION_DOCTOR_SELF:
			{
				pSoldier->AIDoctorSelf();
				ActionDone( pSoldier );
			}
			break;

		case AI_ACTION_STOP_MEDIC:
			if (pSoldier->stats.bLife >= OKLIFE &&
				pSoldier->bBreath > 0 &&
				!pSoldier->bCollapsed &&
				pSoldier->IsGivingAid())
			{
				if (gAnimControl[pSoldier->usAnimState].ubEndHeight == ANIM_PRONE)
					pSoldier->ChangeSoldierState(END_AID_PRN, 0, 0);
				else
					pSoldier->ChangeSoldierState(END_AID, 0, 0);
			}
			pSoldier->ubServiceCount = 0;
			pSoldier->ubServicePartner = NOBODY;
			pSoldier->fDoingSurgery = FALSE;
			ActionDone(pSoldier);
			break;

		case AI_ACTION_SELFDETONATE:
			{
				pSoldier->SelfDetonate( );
				ActionDone( pSoldier );
			}
			break;

        default:
#ifdef BETAVERSION
            NumMessage("ExecuteAction - Illegal action type = ",pSoldier->aiData.bAction);
#endif
            return(FALSE);
    }

	// return status indicating execution of action was properly started
	return(TRUE);
}

void CheckForChangingOrders(SOLDIERTYPE *pSoldier)
{
	switch( pSoldier->aiData.bAlertStatus )
	{
	case STATUS_GREEN:
		if ( !CREATURE_OR_BLOODCAT( pSoldier ) )
		{			
			if ( pSoldier->bTeam == CIV_TEAM && pSoldier->ubProfile != NO_PROFILE && pSoldier->aiData.bNeutral && !TileIsOutOfBounds(gMercProfiles[ pSoldier->ubProfile ].sPreCombatGridNo) && pSoldier->ubCivilianGroup != QUEENS_CIV_GROUP )
			{
				// must make them uncower first, then return to start location
				pSoldier->aiData.bNextAction = AI_ACTION_END_COWER_AND_MOVE;
				pSoldier->aiData.usNextActionData = gMercProfiles[ pSoldier->ubProfile ].sPreCombatGridNo;
				gMercProfiles[ pSoldier->ubProfile ].sPreCombatGridNo = NOWHERE;
			}
			else if ( pSoldier->flags.uiStatusFlags & SOLDIER_COWERING )
			{
				pSoldier->aiData.bNextAction = AI_ACTION_STOP_COWERING;
				pSoldier->aiData.usNextActionData = ANIM_STAND;
			}
			else
			{
				pSoldier->aiData.bNextAction = AI_ACTION_CHANGE_STANCE;
				pSoldier->aiData.usNextActionData = ANIM_STAND;
			}
		}
		break;
	case STATUS_YELLOW:
		break;
	default:
		if ((pSoldier->aiData.bOrders == ONGUARD) || (pSoldier->aiData.bOrders == CLOSEPATROL))
		{
			// crank up ONGUARD to CLOSEPATROL, and CLOSEPATROL to FARPATROL
			pSoldier->aiData.bOrders++;       // increase roaming range by 1 category
		}
		else if ( pSoldier->bTeam == MILITIA_TEAM && pSoldier->aiData.bOrders != STATIONARY )
		{
			// go on alert!
			pSoldier->aiData.bOrders = SEEKENEMY;
		}
		else if ( CREATURE_OR_BLOODCAT( pSoldier ) )
		{
			if (pSoldier->aiData.bOrders != STATIONARY && pSoldier->aiData.bOrders != ONCALL)
			{
				pSoldier->aiData.bOrders = SEEKENEMY;
			}
		}

		if ( pSoldier->ubProfile == WARDEN )
		{
			// Tixa
			MakeClosestEnemyChosenOne();
		}
		break;
	}
}

void ATTACKTYPE::InitAttackType(ATTACKTYPE *pAttack)//dnl ch69 140913
{
	// initialize the given bestAttack structure fields to their default values
	memset(pAttack, 0, sizeof(ATTACKTYPE));
	pAttack->ubOpponent = NOBODY;
	pAttack->sTarget = NOWHERE;
	pAttack->bWeaponIn = NO_SLOT;
	pAttack->ubStance = STANDING;
}

void HandleInitialRedAlert( INT8 bTeam, UINT8 ubCommunicate)
{
	// Flugente radio operator: if the sector is jammed, no radio communication possible
	if ( SectorJammed() )
		return;

	/*
	if (ubCommunicate)
	{
	NetSend.msgType = NET_RED_ALERT;
	SendNetData(ALL_NODES);
	}*/

	if ( gTacticalStatus.Team[bTeam].bAwareOfOpposition == FALSE )
	{
#ifdef JA2TESTVERSION
		ScreenMsg( FONT_MCOLOR_RED, MSG_ERROR, L"Enemies on team %d prompted to go on RED ALERT!", bTeam );
#endif
	}

	// if there is a stealth mission in progress here, and a panic trigger exists
	if ( bTeam == ENEMY_TEAM && (gTacticalStatus.fPanicFlags & PANIC_TRIGGERS_HERE) )
	{
		// they're going to be aware of us now!
		MakeClosestEnemyChosenOne();
	}

	if ( bTeam == ENEMY_TEAM && gWorldSectorX == 3 && gWorldSectorY == MAP_ROW_P && gbWorldSectorZ == 0 )
	{
		// alert Queen and Joe if they are around
		SOLDIERTYPE *			pSoldier;

		pSoldier = FindSoldierByProfileID( QUEEN, FALSE );
		if ( pSoldier )
		{
			pSoldier->aiData.bAlertStatus = STATUS_RED;
		}

		pSoldier = FindSoldierByProfileID( JOE, FALSE );
		if ( pSoldier )
		{
			pSoldier->aiData.bAlertStatus = STATUS_RED;
		}
	}

	// open and close certain doors when this happens
	//AffectDoors(OPENDOORS, MapExt[Status.cur_sector].opendoors);
	//AffectDoors(CLOSEDOORS,MapExt[Status.cur_sector].closedoors);

	// remember enemies are alerted, prevent another red alert from happening
	gTacticalStatus.Team[ bTeam ].bAwareOfOpposition = TRUE;

}

void ManChecksOnFriends(SOLDIERTYPE *pSoldier)
{
	UINT32 uiLoop;
	SOLDIERTYPE *pFriend;

	// THIS ROUTINE SHOULD ONLY BE CALLED FOR SOLDIERS ON STATUS GREEN or YELLOW

	// go through each soldier, looking for "friends" (soldiers on same side)
	for (uiLoop = 0; uiLoop < guiNumMercSlots; uiLoop++)
	{
		pFriend = MercSlots[ uiLoop ];

		if (!pFriend)
		{
			continue;
		}

		// if this man is neutral / NOT on my side, he's not my friend
		if (pFriend->aiData.bNeutral || (pSoldier->bSide != pFriend->bSide))
			continue;  // next merc

		// if this merc is actually ME
		if (pFriend->ubID == pSoldier->ubID)
			continue;  // next merc

		// if we can see far enough to see this friend
		// and can trace a line of sight to his x,y coordinates
		if (SoldierToSoldierLineOfSightTest(pSoldier, pFriend, TRUE, CALC_FROM_ALL_DIRS))
		{
			// if my friend is in battle or something is clearly happening there
			if ((pFriend->aiData.bAlertStatus >= STATUS_RED) || pFriend->aiData.bUnderFire || (pFriend->stats.bLife < OKLIFE))
			{
#ifdef DEBUGDECISIONS
				STR16 tempstr;
				sprintf(tempstr,"%s sees %s on alert, goes to RED ALERT!",pSoldier->name,pFriend->name );
				AIPopMessage(tempstr);
#endif

				pSoldier->aiData.bAlertStatus = STATUS_RED;
				CheckForChangingOrders(pSoldier);
				SetNewSituation( pSoldier );
				break;         // don't bother checking on any other friends
			}
			else
			{
				// if he seems suspicious or acts like he thought he heard something
				// and I'm still on status GREEN
				if ((pFriend->aiData.bAlertStatus == STATUS_YELLOW) &&
					(pSoldier->aiData.bAlertStatus < STATUS_YELLOW))
				{
#ifdef TESTVERSION
					sprintf(tempstr,"TEST MSG: %s sees %s listening, goes to YELLOW ALERT!",pSoldier->name,ExtMen[pFriend->ubID].name);
					PopMessage(tempstr);
#endif
					pSoldier->aiData.bAlertStatus = STATUS_YELLOW;    // also get suspicious
					SetNewSituation( pSoldier );
					pSoldier->aiData.sNoiseGridno = pFriend->sGridNo;  // pretend FRIEND made noise
					pSoldier->aiData.ubNoiseVolume = 3;                // remember this for 3 turns
					// keep check other friends, too, in case any are already on RED
				}
			}
		}
	}
}


void SetNewSituation( SOLDIERTYPE * pSoldier )
{
	if ( pSoldier->bTeam != gbPlayerNum )
	{
		if ( pSoldier->ubQuoteRecord == 0 && !gTacticalStatus.fAutoBandageMode && !(pSoldier->aiData.bNeutral && gTacticalStatus.uiFlags & ENGAGED_IN_CONV) )
		{
            // 0verhaul:  Let's see if we can do without this.
            pSoldier->aiData.bNewSituation = IS_NEW_SITUATION;

			if ( gTacticalStatus.ubAttackBusyCount != 0 )
			{
				DebugMsg( TOPIC_JA2, DBG_LEVEL_3, String("BBBBBB bNewSituation is set for %d when ABC !=0.", pSoldier->ubID ) );
			}

			if ( !(gTacticalStatus.uiFlags & INCOMBAT) || (gTacticalStatus.uiFlags & REALTIME) )
			{
				// reset delay if necessary!
				RESETTIMECOUNTER( pSoldier->timeCounters.AICounter, Random( 1000 ) );
			}
		}
	}
}


void HandleAITacticalTraversal( SOLDIERTYPE * pSoldier )
{
	UINT8 ubQuoteActionID = pSoldier->ubQuoteActionID;

	HandleNPCChangesForTacticalTraversal( pSoldier );

	if ( pSoldier->ubProfile != NO_PROFILE && NPCHasUnusedRecordWithGivenApproach( pSoldier->ubProfile, APPROACH_DONE_TRAVERSAL ) )
	{
		gMercProfiles[ pSoldier->ubProfile ].ubMiscFlags3 |= PROFILE_MISC_FLAG3_HANDLE_DONE_TRAVERSAL;
	}
	else
	{
		pSoldier->ubQuoteActionID = 0;
	}

#ifdef TESTAICONTROL
	if (gfTurnBasedAI)
	{
		DebugAI( String("Ending turn for %d because traversing out", pSoldier->ubID.i ) );
	}
#endif

	// Flugente: VIPs: if a VIP flees, he flees to Meduna (in fact te sodleir doesn't, we simply move the flag to another sector)
	if ( pSoldier->usSoldierFlagMask & SOLDIER_VIP )
	{
		VIPFleesToMeduna();
	}

	EndAIGuysTurn( pSoldier );
	RemoveManAsTarget( pSoldier );
	if (pSoldier->bTeam == CIV_TEAM && pSoldier->aiData.fAIFlags & AI_CHECK_SCHEDULE)
	{
		MoveSoldierFromMercToAwaySlot( pSoldier );
		pSoldier->bInSector = FALSE;
	}
	else
	{
		int iMapX = gWorldSectorX;
		int iMapY = gWorldSectorY;

		switch( ubQuoteActionID )
		{
		case QUOTE_ACTION_ID_TRAVERSE_EAST:
			++iMapX;
			break;
		case QUOTE_ACTION_ID_TRAVERSE_WEST:
			--iMapX;
			break;
		case QUOTE_ACTION_ID_TRAVERSE_SOUTH:
			++iMapY;
			break;
		case QUOTE_ACTION_ID_TRAVERSE_NORTH:
			--iMapY;
			break;
		}

		SECTORINFO *pSectorInfo = &( SectorInfo[ SECTOR( iMapX, iMapY ) ] );

		switch( pSoldier->ubSoldierClass )
		{
		case SOLDIER_CLASS_ELITE:
			++pSectorInfo->ubNumElites;
			break;

		case SOLDIER_CLASS_ARMY:
			++pSectorInfo->ubNumTroops;
			break;

		case SOLDIER_CLASS_ADMINISTRATOR:
			++pSectorInfo->ubNumAdmins;
			break;

		case SOLDIER_CLASS_ROBOT:
			if (ENEMYROBOT(pSoldier))
				++pSectorInfo->ubNumRobots;
			break;

		case SOLDIER_CLASS_TANK:
			if( TANK(pSoldier) )
				++pSectorInfo->ubNumTanks;
			break;

		case SOLDIER_CLASS_JEEP:
			if ( COMBAT_JEEP( pSoldier ) )
				++pSectorInfo->ubNumJeeps;
			break;
		}

		ProcessQueenCmdImplicationsOfDeath( pSoldier );
		TacticalRemoveSoldier( pSoldier->ubID );
	}
	CheckForEndOfBattle( TRUE );
}
