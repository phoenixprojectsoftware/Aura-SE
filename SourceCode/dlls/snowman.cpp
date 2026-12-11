#ifdef XMAS
#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "monsters.h"
#include "schedule.h"
#include "animation.h"
#include "squadmonster.h"
#include "weapons.h"
#include "soundent.h"
#include "effects.h"
#include "gamerules.h"
#include "aggamerules.h"

//=========================================================
// Snowman configuration
//=========================================================

#define SNOWMAN_HEALTH_MULTIPLIER   4
#define SNOWMAN_ATTACK_RANGE       2048.0f
#define SNOWMAN_MELEE_RANGE        64.0f

#define SNOWMAN_PROVOKE_DAMAGE 1

//=========================================================
// Animation events
//=========================================================

#define SNOWMAN_AE_SHOVE           3
#define SNOWMAN_AE_BURST1          4
#define SNOWMAN_AE_BURST2          5
#define SNOWMAN_AE_BURST3          6

//=========================================================
// CSnowman
//=========================================================

class CSnowman : public CSquadMonster
{
public:
    void Spawn(void);
    void Precache(void);
    void SetYawSpeed(void);
    void SetActivity(Activity NewActivity);

    int Classify(void);
    int ISoundMask(void);
    int IRelationship(CBaseEntity* pTarget);

    BOOL CheckRangeAttack1(float flDot, float flDist);
    BOOL CheckRangeAttack2(float flDot, float flDist);
    BOOL CheckMeleeAttack1(float flDot, float flDist);
    BOOL CheckMeleeAttack2(float flDot, float flDist);

    void CheckAmmo(void);
    void HandleAnimEvent(MonsterEvent_t* pEvent);

    Vector GetGunPosition(void);

    void Shoot(void);
    void Shove(void);

    int TakeDamage(entvars_t* pevInflictor, entvars_t* pevAttacker, float flDamage, int bitsDamageType) override;

    void RespawnFirefightMonster();

private:
    int m_iBrassShell;
    float m_flPlayerDamage;
    BOOL m_fProvoked;
};

LINK_ENTITY_TO_CLASS(monster_snowman, CSnowman);

//=========================================================
// Spawn
//=========================================================

void CSnowman::Spawn(void)
{
    Precache();

    SET_MODEL(ENT(pev), "models/Snowman_armed.mdl");

    UTIL_SetSize(
        pev,
        VEC_HUMAN_HULL_MIN,
        VEC_HUMAN_HULL_MAX
    );

    pev->solid = SOLID_SLIDEBOX;
    pev->movetype = MOVETYPE_STEP;
    pev->effects = 0;

    pev->health =
        gSkillData.hgruntHealth * SNOWMAN_HEALTH_MULTIPLIER;

    pev->body = 0;
    pev->skin = 0;
    pev->weapons = 0;

    m_bloodColor = BLOOD_COLOR_RED;
    m_flFieldOfView = 0.2f;
    m_MonsterState = MONSTERSTATE_NONE;

    m_afCapability = bits_CAP_DOORS_GROUP;

    m_HackedGunPos = Vector(0, 0, 55);

    m_flPlayerDamage = 0.0f;
    m_fProvoked = FALSE;

    MonsterInit();

    // The shooting sequence has no ACT_RANGE_ATTACK1
    // assignment in the model.
    SetBits(m_afCapability, bits_CAP_RANGE_ATTACK1);

    // Explicitly enable the shove attack.
    SetBits(m_afCapability, bits_CAP_MELEE_ATTACK1);

    ClearBits(m_afCapability,
        bits_CAP_RANGE_ATTACK2 |
        bits_CAP_MELEE_ATTACK2);
}

//=========================================================
// Precache
//=========================================================

void CSnowman::Precache(void)
{
    PRECACHE_MODEL("models/Snowman_armed.mdl");

    PRECACHE_SOUND("hgrunt/gr_mgun1.wav");
    PRECACHE_SOUND("hgrunt/gr_mgun2.wav");
    PRECACHE_SOUND("hgrunt/gr_kick.wav");

    m_iBrassShell = PRECACHE_MODEL("models/shell.mdl");
}

//=========================================================
// Classification
//=========================================================

int CSnowman::Classify(void)
{
    if (m_fProvoked)
        return CLASS_HUMAN_MILITARY;
    
    return CLASS_PLAYER_ALLY;
}

//=========================================================
// Relationships
//=========================================================

int CSnowman::IRelationship(CBaseEntity* pTarget)
{
    if (!pTarget)
    {
        return R_NO;
    }

    if ((FIREFIGHT == AgGametype() || FIESTAFIGHT == AgGametype()) && g_pGameRules && g_pGameRules->m_Firefight.IsFirefightMonster(this))
    {
        if (pTarget->IsPlayer() && pTarget->IsAlive() && !FBitSet(pTarget->pev->flags, FL_NOTARGET))
        {
            return R_HT;
        }

        return R_NO;
    }

    if (pTarget->IsPlayer())
    {
        if (FBitSet(pTarget->pev->flags, FL_NOTARGET))
            return R_NO;

        if (m_fProvoked)
            return R_HT;

        return R_AL;
    }

    if (FClassnameIs(pTarget->pev, "monster_snowman"))
        return R_AL;

    return CSquadMonster::IRelationship(pTarget);
}

int CSnowman::TakeDamage(entvars_t* pevInflictor, entvars_t* pevAttacker, float flDamage, int bitsDamageType)
{
    BOOL fFirefightMonster = (FIREFIGHT == AgGametype() || FIESTAFIGHT == AgGametype()) && g_pGameRules && g_pGameRules->m_Firefight.IsFirefightMonster(this);

    if (!fFirefightMonster && !m_fProvoked && pevAttacker && IsAlive() && flDamage > 0)
    {
        CBaseEntity* pAttacker = CBaseEntity::Instance(pevAttacker);

        if (pAttacker && pAttacker->IsPlayer() && !FBitSet(pAttacker->pev->flags, FL_NOTARGET))
        {
            m_flPlayerDamage = flDamage;

            if (m_flPlayerDamage >= SNOWMAN_PROVOKE_DAMAGE)
            {
                m_fProvoked = TRUE;

                m_hEnemy = pAttacker;
                m_vecEnemyLKP = pAttacker->pev->origin;

                m_IdealMonsterState = MONSTERSTATE_COMBAT;

                SetConditions(bits_COND_NEW_ENEMY);

                Forget(bits_MEMORY_INCOVER);

                ClearSchedule();

                ALERT(at_console, "Snowman provoked by %s (%.1f damage)\n", STRING(pAttacker->pev->netname), m_flPlayerDamage);
            }
        }
    }

    return CSquadMonster::TakeDamage(pevInflictor, pevAttacker, flDamage, bitsDamageType);
}

//=========================================================
// Sound mask
//=========================================================

int CSnowman::ISoundMask(void)
{
    return bits_SOUND_WORLD |
        bits_SOUND_COMBAT |
        bits_SOUND_PLAYER |
        bits_SOUND_DANGER;
}

//=========================================================
// Turning speed
//=========================================================

void CSnowman::SetYawSpeed(void)
{
    switch (m_Activity)
    {
    case ACT_IDLE:
    case ACT_RUN:
        pev->yaw_speed = 150;
        break;

    case ACT_WALK:
    case ACT_TURN_LEFT:
    case ACT_TURN_RIGHT:
        pev->yaw_speed = 180;
        break;

    case ACT_RANGE_ATTACK1:
    case ACT_MELEE_ATTACK1:
        pev->yaw_speed = 120;
        break;

    default:
        pev->yaw_speed = 90;
        break;
    }
}

//=========================================================
// Activity selection
//=========================================================

void CSnowman::SetActivity(Activity NewActivity)
{
    int iSequence = -1;

    switch (NewActivity)
    {
    case ACT_RANGE_ATTACK1:
        iSequence = LookupSequence("shoot");
        break;

    case ACT_MELEE_ATTACK1:
        iSequence = LookupSequence("shove");
        break;

    case ACT_IDLE:
        if (m_MonsterState == MONSTERSTATE_COMBAT)
            iSequence = LookupSequence("combatidle");
        break;

    case ACT_DIESIMPLE:
        iSequence = RANDOM_LONG(6, 10);
        break;

    default:
        break;
    }

    if (iSequence < 0)
    {
        CSquadMonster::SetActivity(NewActivity);
        return;
    }

    if (pev->sequence != iSequence ||
        !m_fSequenceLoops)
    {
        pev->frame = 0;
    }

    pev->sequence = iSequence;
    m_Activity = NewActivity;

    ResetSequenceInfo();
    SetYawSpeed();

    // Treat each shooting animation as one complete burst.
    if (NewActivity == ACT_RANGE_ATTACK1)
        m_fSequenceLoops = FALSE;
}

//=========================================================
// Ranged attack
//=========================================================

BOOL CSnowman::CheckRangeAttack1(float flDot, float flDist)
{
    if (m_hEnemy == NULL)
        return FALSE;

    if (HasConditions(bits_COND_ENEMY_OCCLUDED))
        return FALSE;

    if (flDist > SNOWMAN_ATTACK_RANGE || flDot < 0.5f)
        return FALSE;

    // Prefer shoving enemies within melee range.
    if (CheckMeleeAttack1(flDot, flDist))
        return FALSE;

    if (!NoFriendlyFire())
        return FALSE;

    Vector vecSrc = GetGunPosition();

    TraceResult tr;

    UTIL_TraceLine(
        vecSrc,
        m_hEnemy->BodyTarget(vecSrc),
        ignore_monsters,
        ignore_glass,
        ENT(pev),
        &tr
    );

    return tr.flFraction == 1.0f;
}

//=========================================================
// Melee attack
//=========================================================

BOOL CSnowman::CheckMeleeAttack1(float flDot, float flDist)
{
    if (m_hEnemy == NULL)
        return FALSE;

    if (HasConditions(bits_COND_ENEMY_OCCLUDED))
        return FALSE;

    return flDist <= SNOWMAN_MELEE_RANGE &&
        flDot >= 0.7f;
}

//=========================================================
// Unsupported attacks
//=========================================================

BOOL CSnowman::CheckRangeAttack2(float flDot, float flDist)
{
    return FALSE;
}

BOOL CSnowman::CheckMeleeAttack2(float flDot, float flDist)
{
    return FALSE;
}

//=========================================================
// Unlimited ammunition
//=========================================================

void CSnowman::CheckAmmo(void)
{
    ClearConditions(bits_COND_NO_AMMO_LOADED);
}

//=========================================================
// Gun position
//=========================================================

Vector CSnowman::GetGunPosition(void)
{
    return pev->origin + m_HackedGunPos;
}

//=========================================================
// Shoot
//=========================================================

void CSnowman::Shoot(void)
{
    if (m_hEnemy == NULL || !m_hEnemy->IsAlive())
        return;

    if (!NoFriendlyFire())
        return;

    Vector vecShootOrigin = GetGunPosition();
    Vector vecShootDir = ShootAtEnemy(vecShootOrigin);

    UTIL_MakeVectors(pev->angles);

    Vector vecShellVelocity =
        gpGlobals->v_right * RANDOM_FLOAT(40, 90) +
        gpGlobals->v_up * RANDOM_FLOAT(75, 200) +
        gpGlobals->v_forward * RANDOM_FLOAT(-40, 40);

    EjectBrass(
        vecShootOrigin - vecShootDir * 24,
        vecShellVelocity,
        pev->angles.y,
        m_iBrassShell,
        TE_BOUNCE_SHELL
    );

    FireBullets(
        1,
        vecShootOrigin,
        vecShootDir,
        VECTOR_CONE_10DEGREES,
        SNOWMAN_ATTACK_RANGE,
        BULLET_MONSTER_MP5
    );

    pev->effects |= EF_MUZZLEFLASH;
}

//=========================================================
// Shove
//=========================================================

void CSnowman::Shove(void)
{
    UTIL_MakeVectors(pev->angles);

    Vector vecStart = pev->origin;
    vecStart.z += pev->size.z * 0.5f;

    Vector vecEnd =
        vecStart + gpGlobals->v_forward * 70;

    TraceResult tr;

    UTIL_TraceHull(
        vecStart,
        vecEnd,
        dont_ignore_monsters,
        head_hull,
        ENT(pev),
        &tr
    );

    if (!tr.pHit)
        return;

    CBaseEntity* pTarget =
        CBaseEntity::Instance(tr.pHit);

    if (!pTarget || pTarget == this)
        return;

    if (!pTarget->IsAlive() ||
        IRelationship(pTarget) <= R_NO)
    {
        return;
    }

    EMIT_SOUND(
        ENT(pev),
        CHAN_WEAPON,
        "hgrunt/gr_kick.wav",
        1,
        ATTN_NORM
    );

    pTarget->pev->punchangle.x = 15;

    pTarget->pev->velocity =
        pTarget->pev->velocity +
        gpGlobals->v_forward * 100 +
        gpGlobals->v_up * 50;

    pTarget->TakeDamage(
        pev,
        pev,
        gSkillData.hgruntDmgKick,
        DMG_CLUB
    );
}

//=========================================================
// Animation events
//=========================================================

void CSnowman::HandleAnimEvent(MonsterEvent_t* pEvent)
{
    switch (pEvent->event)
    {
    case SNOWMAN_AE_BURST1:
    {
        if (m_hEnemy == NULL || !m_hEnemy->IsAlive())
            break;

        if (!NoFriendlyFire())
            break;

        Shoot();

        const char* pszSound =
            RANDOM_LONG(0, 1)
            ? "hgrunt/gr_mgun1.wav"
            : "hgrunt/gr_mgun2.wav";

        EMIT_SOUND(
            ENT(pev),
            CHAN_WEAPON,
            pszSound,
            1,
            ATTN_NORM
        );

        CSoundEnt::InsertSound(
            bits_SOUND_COMBAT,
            pev->origin,
            384,
            0.3f
        );

        break;
    }

    case SNOWMAN_AE_BURST2:
    case SNOWMAN_AE_BURST3:
        Shoot();
        break;

    case SNOWMAN_AE_SHOVE:
        Shove();
        break;

    default:
        CSquadMonster::HandleAnimEvent(pEvent);
        break;
    }
}

//=========================================================
// Firefight respawning
//=========================================================

void CSnowman::RespawnFirefightMonster()
{
    pev->origin = m_vecInitialPos;
    pev->health = pev->max_health;
    pev->deadflag = DEAD_NO;
    pev->takedamage = DAMAGE_AIM;

    Spawn();
}
#endif
