/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

//This file handles most stats tracking and some of the teamplayer stuff. Teamplayer
//is a structure used to record who is playing in a match at the match start, so in
//the event of a disconnection or similar, we can still have full info available.

#include "g_local.h"
#include "g_tdm.h"

#include <openssl/evp.h>

static const int tdmg_weapons[] =
{
    0,
    0,
    ITEM_WEAPON_BLASTER,
    ITEM_WEAPON_SHOTGUN,
    ITEM_WEAPON_SUPERSHOTGUN,
    ITEM_WEAPON_MACHINEGUN,
    ITEM_WEAPON_CHAINGUN,
    ITEM_AMMO_GRENADES,
    ITEM_WEAPON_GRENADELAUNCHER,
    ITEM_WEAPON_ROCKETLAUNCHER,
    ITEM_WEAPON_HYPERBLASTER,
    ITEM_WEAPON_RAILGUN,
    ITEM_WEAPON_BFG,
};

//Looukp table  for meansOfDeath. MUST BE KEPT IN
//SYNC WITH MOD_*!!
static const int meansOfDeathToTDMG[] =
{
    0,
    TDMG_BLASTER,
    TDMG_SHOTGUN,
    TDMG_SSHOTGUN,
    TDMG_MACHINEGUN,
    TDMG_CHAINGUN,
    TDMG_GRENADELAUNCHER,
    TDMG_GRENADELAUNCHER,
    TDMG_ROCKETLAUNCHER,
    TDMG_ROCKETLAUNCHER,
    TDMG_HYPERBLASTER,
    TDMG_RAILGUN,
    TDMG_BFG10K,
    TDMG_BFG10K,
    TDMG_BFG10K,
    TDMG_HANDGRENADE,
    TDMG_HANDGRENADE,
    TDMG_WORLD,
    TDMG_WORLD,
    TDMG_WORLD,
    TDMG_WORLD,
    0,
    TDMG_WORLD,
    0,
    TDMG_HANDGRENADE,
    TDMG_WORLD,
    TDMG_WORLD,
    TDMG_WORLD,
    0,
    TDMG_WORLD,
    TDMG_WORLD,
    TDMG_WORLD,
    TDMG_WORLD,
    TDMG_WORLD,
};

/**
 *
 */
int TDM_PercentageSort(void const *a, void const *b) {
    statsort_t *a1 = (statsort_t*) a;
    statsort_t *b1 = (statsort_t*) b;

    if (a1->percentage > b1->percentage) {
        return -1;
    } else if (a1->percentage < b1->percentage) {
        return 1;
    }
    return 0;
}


/**
 *
 */
int TDM_DamageSort(void const *a, void const *b) {
    intsort_t *a1 = (intsort_t*) a;
    intsort_t *b1 = (intsort_t*) b;

    if (a1->amount > b1->amount) {
        return -1;
    } else if (a1->amount < b1->amount) {
        return 1;
    }
    return 0;
}

/**
 * Client fired a weapon
 */
void TDM_WeaponFired(edict_t *ent) {
    int i;

    // ignore warmup
    if (tdm_match_status < MM_PLAYING || tdm_match_status == MM_SCOREBOARD) {
        return;
    }

    if (!ent->client->resp.teamplayerinfo) {
        TDM_Error(
                "TDM_WeaponFired: Trying to track stats but no teamplayerinfo for client %s",
                ent->client->pers.netname);
    }

    //FIXME optimize this, chaingun can call several times per frame.
    for (i = 0; i < sizeof(tdmg_weapons) / sizeof(tdmg_weapons[0]); i++) {
        if (tdmg_weapons[i] == ITEM_INDEX(ent->client->weapon)) {
            ent->client->resp.teamplayerinfo->shots_fired[i]++;
            break;
        }
    }
}

static qboolean weapon_hit;

/**
 * Begin a sequence of possibly multiple damage, we only want to count one
 * though for the weapon. We are called like so - TDM_BeginDamage ->
 * TDM_Damage(multiple) -> TDM_EndDamage (stop tracking)
 */
void TDM_BeginDamage(void) {
    weapon_hit = false;
}

/**
 *
 */
void TDM_Damage(edict_t *ent, edict_t *victim, edict_t *inflictor, int damage) {
    int weapon;

    //Ignore warmup
    if (tdm_match_status < MM_PLAYING || tdm_match_status == MM_SCOREBOARD) {
        return;
    }

    //Determine what weapon was used
    weapon = meansOfDeathToTDMG[meansOfDeath & ~ MOD_FRIENDLY_FIRE];

    //Not something we care about
    if (!weapon) {
        return;
    }

    //No credit for destroying corpses in progress
    if (victim->deadflag) {
        return;
    }

    //For damage tracking we DO want to count every shot
    if (!victim->client->resp.teamplayerinfo) {
        TDM_Error(
                "TDM_Damage: Trying to track stats but no teamplayerinfo for victim %s, attacker %s",
                victim->client->pers.netname, ent->client->pers.netname);
    }

    if (!ent->client->resp.teamplayerinfo) {
        TDM_Error(
                "TDM_Damage: Trying to track stats but no teamplayerinfo for attacker %s, victim %s",
                ent->client->pers.netname, victim->client->pers.netname);
    }

    //Shooting teammates is not accurate! just count team damage
    if (ent->client->pers.team == victim->client->pers.team && ent != victim) {
        ent->client->resp.teamplayerinfo->team_dealt += damage;
        victim->client->resp.teamplayerinfo->team_recvd += damage;
        return;
    }

    victim->client->resp.teamplayerinfo->damage_received[weapon] += damage;

    //Hitting yourself doesn't count for dealt or accuracy!
    if (ent == victim) {
        return;
    }

    ent->client->resp.teamplayerinfo->damage_dealt[weapon] += damage;

    // count quad damage
    if (ent->client->quad_framenum > level.framenum) {
        ent->client->resp.teamplayerinfo->quad_dealt += damage;
        victim->client->resp.teamplayerinfo->quad_recvd += damage;
    }

    // count pent damage
    if (ent->client->invincible_framenum > level.framenum) {
        ent->client->resp.teamplayerinfo->pent_dealt += damage;
        victim->client->resp.teamplayerinfo->pent_recvd += damage;
    }

    //Only count one hit, eg shotgun or rocket radius damage. apparently railgun should ignore this rule.
    if (weapon_hit && weapon != TDMG_RAILGUN) {
        return;
    }

    //Add stats
    ent->client->resp.teamplayerinfo->shots_hit[weapon]++;

    weapon_hit = true;
}

/**
 *
 */
void TDM_EndDamage(void) {
    //so future TDM_Damages from without a begindamage are ignored
    weapon_hit = true;
}

/**
 * Someone was killed. Track weapon used for stats purposes.
 */
void TDM_Killed(edict_t *attacker, edict_t *victim, int mod) {
    int tdmg;

    //Ignore warmup
    if (tdm_match_status < MM_PLAYING || tdm_match_status == MM_SCOREBOARD) {
        return;
    }

    //safety check, T_Damage is a scary mess of attackers and inflictors and im not
    //100% sure which ones are allowed to be null
    if (!attacker) {
        return;
    }

    //don't count suicides here
    if (attacker == victim) {
        return;
    }

    //ignore non-player weapons
    if (!attacker->client) {
        return;
    }

    //Determine what weapon was used
    tdmg = meansOfDeathToTDMG[mod];

    //Not something we care about
    if (!tdmg) {
        return;
    }

    //FIXME: observed a crash here due to NULL teamplayerinfo on victim
    if (!victim->client->resp.teamplayerinfo) {
        TDM_Error(
                "TDM_Killed: Trying to track stats but no teamplayerinfo for victim %s, attacker %s",
                victim->client->pers.netname, attacker->client->pers.netname);
    }

    if (!attacker->client->resp.teamplayerinfo) {
        TDM_Error(
                "TDM_Killed: Trying to track stats but no teamplayerinfo for attacker %s, victim %s",
                attacker->client->pers.netname, victim->client->pers.netname);
    }

    attacker->client->resp.teamplayerinfo->killweapons[tdmg]++;
    victim->client->resp.teamplayerinfo->deathweapons[tdmg]++;

    // count quad frags/deaths
    if (attacker->client->quad_framenum > level.framenum) {
        attacker->client->resp.teamplayerinfo->quad_kills++;
        victim->client->resp.teamplayerinfo->quad_deaths++;
    }

    // count pent frags/deaths
    if (attacker->client->invincible_framenum > level.framenum) {
        attacker->client->resp.teamplayerinfo->pent_kills++;
        victim->client->resp.teamplayerinfo->pent_deaths++;
    }
}

/**
 * Searches matchinfo for a player matching gi.args
 */
teamplayer_t* TDM_GetInfoForPlayer(edict_t *ent, matchinfo_t *matchinfo) {
    teamplayer_t *victim, *info;
    int count;

    if (!matchinfo->teamplayers) {
        gi.cprintf(ent, PRINT_HIGH, "That information is not available yet.\n");
        return NULL;
    }

    victim = NULL;

    count = matchinfo->num_teamplayers;
    info = matchinfo->teamplayers;

    if (gi.argc() < 2) {
        int i;

        //viewing chasee stats, note we can't just use chase_target->teamplayerinfo since
        //we could be looking up oldstats, so search the matchinfo teamplayers to see if
        //this player still has a link.
        if (ent->client->chase_target) {
            for (i = 0; i < count; i++) {
                if (info[i].client == ent->client->chase_target) {
                    victim = info + i;
                    return victim;
                }
            }
        }

        //checking their own stats
        for (i = 0; i < count; i++) {
            if (info[i].client == ent) {
                victim = info + i;
                return victim;
            }
        }

        //couldn't guess, ask them to specify
        if (!victim) {
            gi.cprintf(ent, PRINT_HIGH, "Usage: %s <name/id>\n", gi.argv(0));
            return victim;
        }
    } else {
        edict_t *client;
        int i;

        //match on existing player who still has a link to their stats
        if (LookupPlayer(gi.args(), &client, NULL)) {
            for (i = 0; i < count; i++) {
                if (info[i].client == client) {
                    victim = info + i;
                    return victim;
                }
            }
        }

        //match on saved names
        if (!victim) {
            for (i = 0; i < count; i++) {
                if (!Q_stricmp(info[i].name, gi.args())) {
                    victim = info + i;
                    return victim;
                }
            }
        }

        //match on partial lowered saved names
        if (!victim) {
            char lowered_player[16];
            char lowered_args[16];

            Q_strncpy(lowered_args, gi.args(), sizeof(lowered_args) - 1);
            Q_strlwr(lowered_args);

            for (i = 0; i < count; i++) {
                strcpy(lowered_player, info[i].name);
                Q_strlwr(lowered_player);

                if (strstr(lowered_player, lowered_args)) {
                    victim = info + i;
                    return victim;
                }
            }
        }

        //well, we tried our best.
        if (!victim) {
            char participants[1024];

            participants[0] = '\0';

            for (i = 0; i < count; i++) {
                if (participants[0]) {
                    strcat(participants, ", ");
                }
                strcat(participants, info[i].name);
            }

            gi.cprintf(ent, PRINT_HIGH,
                    "No match for '%s'. Players in the match: %s\n", gi.args(),
                    participants);
            return victim;
        }
    }

    return victim;
}

/**
 * Searches matchinfo for team of a player, or searches for a team based on gi.args
 */
int TDM_GetTeamFromMatchInfo(edict_t *ent, matchinfo_t *matchinfo) {
    teamplayer_t *victim, *info;
    int count;

    if (!matchinfo->teamplayers) {
        gi.cprintf(ent, PRINT_HIGH, "That information is not available yet.\n");
        return -1;
    }

    victim = NULL;

    count = matchinfo->num_teamplayers;
    info = matchinfo->teamplayers;

    if (gi.argc() < 2) {
        int i;

        //viewing own stats mid-game
        if (ent->client->resp.teamplayerinfo) {
            return ent->client->resp.teamplayerinfo->team;
        }

        //viewing chasee stats - mmmmmonster deref!
        if (ent->client->chase_target
                && ent->client->chase_target->client->resp.teamplayerinfo) {
            return ent->client->chase_target->client->resp.teamplayerinfo->team;
        }

        //finished game, checking own stats
        for (i = 0; i < count; i++) {
            if (info[i].client == ent) {
                victim = info + i;
                return victim->team;
            }
        }

        if (!victim) {
            gi.cprintf(ent, PRINT_HIGH, "Usage: %s <teamname/id>\n",
                    gi.argv(0));
            return -1;
        }
    } else {
        int i;

        //match on a direct numeric team id or name to avoid conflicting with partial player name match below
        i = TDM_GetTeamFromArg(ent, gi.args());

        //ignore spec/invalid response
        if (i == TEAM_A || i == TEAM_B) {
            return i;
        }

        //match on saved names
        if (!victim) {
            for (i = 0; i < count; i++) {
                if (!Q_stricmp(info[i].name, gi.args())) {
                    victim = info + i;
                    return victim->team;
                }
            }
        }

        //match on partial lowered saved names
        if (!victim) {
            char lowered_player[16];
            char lowered_args[16];

            Q_strncpy(lowered_args, gi.args(), sizeof(lowered_args) - 1);
            Q_strlwr(lowered_args);

            for (i = 0; i < count; i++) {
                strcpy(lowered_player, info[i].name);
                Q_strlwr(lowered_player);

                if (strstr(lowered_player, lowered_args)) {
                    victim = info + i;
                    return victim->team;
                }
            }
        }

        gi.cprintf(ent, PRINT_HIGH,
                "Team '%s' not found. Use either the name of a player to look up their team, or use team 1 or 2.\n",
                gi.args());
    }

    return -1;
}

/**
 * Returns true if someone in a match is trying to view stats of the other
 * team. Prints a message to ent if they are doing such.
 */
qboolean TDM_StatCheatCheck(edict_t *ent, matchinfo_t *info, unsigned team) {
    if (info != &old_matchinfo && tdm_match_status >= MM_PLAYING
            && tdm_match_status != MM_SCOREBOARD && ent->client->pers.team
            && ent->client->pers.team != team) {
        gi.cprintf(ent, PRINT_HIGH,
                "You can only see stats for the other team after the match has finished.\n");
        return true;
    }
    return false;
}

/**
 * Builds weapons stats string
 */
char* TDM_BuildWeaponsStatsString(edict_t *ent, matchinfo_t *m_info,
        teamplayer_t *p_info) {
    static char stats[1400];
    unsigned i;
    char frags[6], deaths[6], dealt[6], recvd[6], missed[6], acc[6];
    qboolean basic;

    stats[0] = 0;

    basic =
            (tdm_match_status >= MM_PLAYING && tdm_match_status != MM_SCOREBOARD)
                    && ent->client->pers.team && (m_info == &current_matchinfo);

    // weapon stats
    for (i = TDMG_BLASTER; i < TDMG_MAX; i++) {
        const gitem_t *item;

        //don't draw some stuff
        if (!p_info->shots_fired[i] && !p_info->items_collected[tdmg_weapons[i]]
                && i > TDMG_BLASTER && !p_info->damage_received[i]
                && m_info->game_mode != GAMEMODE_ITDM
                && !p_info->items_collected[tdmg_weapons[i]])
            continue;

        item = GETITEM(tdmg_weapons[i]);

        //don't print missed during the match
        if (basic) {
            sprintf(missed, "   -");
        } else {
            sprintf(missed, "%4d",
                    m_info->item_spawn_count[tdmg_weapons[i]]
                            - p_info->items_collected[tdmg_weapons[i]]);
        }

        // display these stats only for weapons where player fired something
        if (p_info->shots_fired[i]) {
            sprintf(acc, "%3.0f%%",
                    ceil(
                            ((float) p_info->shots_hit[i]
                                    / (float) p_info->shots_fired[i]) * 100));
            sprintf(dealt, "%5d", p_info->damage_dealt[i]);
            sprintf(frags, "%5d", p_info->killweapons[i]);
        }
        // else display '-' instead of 0%
        else {
            sprintf(acc, "   -");
            sprintf(dealt, "    -");
            sprintf(frags, "    -");
        }

        // display these stats only for weapons where we got hurt
        if (p_info->damage_received[i]) {
            sprintf(recvd, "%5d", p_info->damage_received[i]);
            sprintf(deaths, "%5d", p_info->deathweapons[i]);
        } else {
            sprintf(recvd, "    -");
            sprintf(deaths, "    -");
        }

        strcat(stats,
                va("%16.16s | %s %s  %s %s %s %4d %s\n", item->pickup_name, acc,
                        frags, deaths, dealt, recvd,
                        p_info->items_collected[tdmg_weapons[i]], missed));
    }

    return stats;
}

/**
 * Builds team weapons stats string
 */
char* TDM_BuildTeamWeaponsStatsString(edict_t *ent, matchinfo_t *m_info,
        unsigned team) {
    static char stats[1400];
    unsigned i, j;
    int frags_i, deaths_i, dealt_i, recvd_i, picked_i, total_hit_i,
            total_shots_i;
    char frags[6], deaths[6], dealt[6], recvd[6], missed[6], acc[6];
    teamplayer_t *p_info;
    qboolean basic;
    qboolean skip;

    stats[0] = 0;

    basic =
            (tdm_match_status >= MM_PLAYING && tdm_match_status != MM_SCOREBOARD)
                    && ent->client->pers.team && (m_info == &current_matchinfo);

    // weapon stats
    for (i = TDMG_BLASTER; i < TDMG_MAX; i++) {
        const gitem_t *item;

        frags_i = deaths_i = dealt_i = recvd_i = picked_i = total_hit_i =
                total_shots_i = 0;
        skip = true;

        for (j = 0; j < m_info->num_teamplayers; j++) {
            p_info = &(m_info->teamplayers[j]);
            if (p_info->team == team) {
                //don't draw some stuff
                if (!p_info->shots_fired[i]
                        && !p_info->items_collected[tdmg_weapons[i]]
                        && i > TDMG_BLASTER && !p_info->damage_received[i]
                        && m_info->game_mode != GAMEMODE_ITDM
                        && !p_info->items_collected[tdmg_weapons[i]]) {
                    continue;
                }
                skip = false;
                total_shots_i += p_info->shots_fired[i];
                total_hit_i += p_info->shots_hit[i];
                picked_i += p_info->items_collected[tdmg_weapons[i]];
                frags_i += p_info->killweapons[i];
                deaths_i += p_info->deathweapons[i];
                dealt_i += p_info->damage_dealt[i];
                recvd_i += p_info->damage_received[i];
            }
        }

        // we don't need to draw this item
        if (skip) {
            continue;
        }

        item = GETITEM(tdmg_weapons[i]);

        //don't print missed during the match
        if (basic) {
            sprintf(missed, "   -");
        } else {
            sprintf(missed, "%4d",
                    m_info->item_spawn_count[tdmg_weapons[i]] - picked_i);
        }

        // display these stats only for weapons where player fired something
        if (total_shots_i) {
            sprintf(acc, "%3.0f%%",
                    ceil(((float) total_hit_i / (float) total_shots_i) * 100));
            sprintf(dealt, "%5d", dealt_i);
            sprintf(frags, "%5d", frags_i);
        }
        // else display '-' instead of 0%
        else {
            sprintf(acc, "   -");
            sprintf(dealt, "    -");
            sprintf(frags, "    -");
        }

        // display these stats only for weapons where we got hurt
        if (recvd_i) {
            sprintf(recvd, "%5d", recvd_i);
            sprintf(deaths, "%5d", deaths_i);
        } else {
            sprintf(recvd, "    -");
            sprintf(deaths, "    -");
        }

        strcat(stats,
                va("%16.16s | %s %s  %s %s %s %4d %s\n", item->pickup_name, acc,
                        frags, deaths, dealt, recvd, picked_i, missed));
    }

    return stats;
}

/**
 * Builds items stats string
 */
char* TDM_BuildItemsStatsString(edict_t *ent, matchinfo_t *m_info,
        teamplayer_t *p_info) {
    static char stats[1400];
    unsigned i;
    char frags[6], deaths[6], dealt[6], recvd[6], missed[6];
    qboolean basic;

    stats[0] = 0;

    basic =
            (tdm_match_status >= MM_PLAYING && tdm_match_status != MM_SCOREBOARD)
                    && ent->client->pers.team && (m_info == &current_matchinfo);

    // items stats
    for (i = 1; i < game.num_items; i++) {
        const gitem_t *item;

        //skip weapons
        if ((i >= ITEM_WEAPON_BLASTER && i <= ITEM_AMMO_SLUGS)
                || !p_info->items_collected[i]) {
            continue;
        }

        item = GETITEM(i);

        // display damage / frags / deaths stats for quad
        if (i == ITEM_ITEM_QUAD) {
            sprintf(dealt, "%5d", p_info->quad_dealt);
            sprintf(recvd, "%5d", p_info->quad_recvd);
            sprintf(frags, "%5d", p_info->quad_kills);
            sprintf(deaths, "%5d", p_info->quad_deaths);
        }
        // or display damage / frags / deaths stats for invulnerability
        else if (i == ITEM_ITEM_INVULNERABILITY) {
            sprintf(dealt, "%5d", p_info->pent_dealt);
            sprintf(recvd, "%5d", p_info->pent_recvd);
            sprintf(frags, "%5d", p_info->pent_kills);
            sprintf(deaths, "%5d", p_info->pent_deaths);
        }
        // or don't display anything
        else {
            sprintf(dealt, "    -");
            sprintf(recvd, "    -");
            sprintf(frags, "    -");
            sprintf(deaths, "    -");
        }

        //don't print missed during the match
        if (basic) {
            sprintf(missed, "   -");
        } else {
            sprintf(missed, "%4d",
                    m_info->item_spawn_count[i] - p_info->items_collected[i]);
        }

        strcat(stats,
                va("%16.16s |    - %s  %s %s %s %4d %s\n",
                        ((i == ITEM_ITEM_HEALTH) ?
                                va("MegaHealth") : item->pickup_name), frags,
                        deaths, dealt, recvd, p_info->items_collected[i],
                        missed));
    }

    return stats;
}

/**
 * Builds team items stats string
 */
char* TDM_BuildTeamItemsStatsString(edict_t *ent, matchinfo_t *m_info,
        unsigned team) {
    static char stats[1400];
    unsigned i, j;
    int frags_i, deaths_i, dealt_i, recvd_i, picked_i;
    char frags[6], deaths[6], dealt[6], recvd[6], missed[6];
    teamplayer_t *p_info;
    qboolean skip;
    qboolean basic;

    stats[0] = 0;

    basic =
            (tdm_match_status >= MM_PLAYING && tdm_match_status != MM_SCOREBOARD)
                    && ent->client->pers.team && (m_info == &current_matchinfo);

    // items stats
    for (i = 1; i < game.num_items; i++) {
        const gitem_t *item;

        frags_i = deaths_i = dealt_i = recvd_i = picked_i = 0;
        skip = true;

        for (j = 0; j < m_info->num_teamplayers; j++) {
            p_info = &(m_info->teamplayers[j]);
            if (p_info->team == team) {
                if ((i >= ITEM_WEAPON_BLASTER && i <= ITEM_AMMO_SLUGS)
                        || !p_info->items_collected[i])
                    continue;

                skip = false;

                if (i == ITEM_ITEM_QUAD) {
                    dealt_i += p_info->quad_dealt;
                    recvd_i += p_info->quad_recvd;
                    frags_i += p_info->quad_kills;
                    deaths_i += p_info->quad_deaths;
                } else if (i == ITEM_ITEM_INVULNERABILITY) {
                    dealt_i += p_info->pent_dealt;
                    recvd_i += p_info->pent_recvd;
                    frags_i += p_info->pent_kills;
                    deaths_i += p_info->pent_deaths;
                }

                picked_i += p_info->items_collected[i];
            }
        }

        if (skip) {
            continue;
        }

        item = GETITEM(i);

        // display damage / frags / deaths stats for quad or invulnerability
        if (i == ITEM_ITEM_QUAD || i == ITEM_ITEM_INVULNERABILITY) {
            sprintf(dealt, "%5d", dealt_i);
            sprintf(recvd, "%5d", recvd_i);
            sprintf(frags, "%5d", frags_i);
            sprintf(deaths, "%5d", deaths_i);
        }
        // or don't display anything
        else {
            sprintf(dealt, "    -");
            sprintf(recvd, "    -");
            sprintf(frags, "    -");
            sprintf(deaths, "    -");
        }

        //don't print missed during the match
        if (basic) {
            sprintf(missed, "   -");
        } else {
            sprintf(missed, "%4d", m_info->item_spawn_count[i] - picked_i);
        }

        strcat(stats,
                va("%16.16s |    - %s  %s %s %s %4d %s\n",
                        ((i == ITEM_ITEM_HEALTH) ?
                                va("MegaHealth") : item->pickup_name), frags,
                        deaths, dealt, recvd, picked_i, missed));
    }

    return stats;
}

/**
 * Show items stats
 */
void TDM_ItemsStats_f(edict_t *ent, matchinfo_t *m_info, teamplayer_t *p_info) {
    char *extra;
    static char stats[1024];

    stats[0] = 0;

    strcat(stats, va("Stats for %s:\n\n", p_info->name));
    strcat(stats, va("            %s | ", TDM_SetColorText(va("Item"))));
    strcat(stats,
            va("%s\n",
                    TDM_SetColorText(
                            va("Acc. Kills Deaths Dealt Recvd Pick Miss"))));
    strcat(stats,
            va("-----------------+----------------------------------------\n"));

    extra = TDM_BuildWeaponsStatsString(ent, m_info, p_info);

    //need to flush?
    if (strlen(stats) + 1 + strlen(extra) >= sizeof(stats) - 1) {
        gi.cprintf(ent, PRINT_HIGH, "%s", stats);
        stats[0] = 0;
    }
    strcat(stats, extra);
    extra = TDM_BuildItemsStatsString(ent, m_info, p_info);
    //need to flush?
    if (strlen(stats) + 1 + strlen(extra) >= sizeof(stats) - 1) {
        gi.cprintf(ent, PRINT_HIGH, "%s", stats);
        stats[0] = 0;
    }
    strcat(stats, extra);
    gi.cprintf(ent, PRINT_HIGH, "%s", stats);
    // send one to the server console as well (to include in server demos)
    gi.cprintf(NULL, PRINT_HIGH, "%s", stats);
}

/**
 * Show items info
 */
void TDM_TeamItemsStats_f(edict_t *ent, matchinfo_t *m_info, int team) {
    char *extra;
    static char stats[1024];

    stats[0] = 0;

    strcat(stats, va("Team '%s':\n\n", m_info->teamnames[team]));
    strcat(stats, va("            %s | ", TDM_SetColorText(va("Item"))));
    strcat(stats,
            va("%s\n",
                    TDM_SetColorText(
                            va("Acc. Kills Deaths Dealt Recvd Pick Miss"))));
    strcat(stats,
            va("-----------------+----------------------------------------\n"));

    extra = TDM_BuildTeamWeaponsStatsString(ent, m_info, team);

    //need to flush?
    if (strlen(stats) + 1 + strlen(extra) >= sizeof(stats) - 1) {
        gi.cprintf(ent, PRINT_HIGH, "%s", stats);
        stats[0] = 0;
    }
    strcat(stats, extra);
    extra = TDM_BuildTeamItemsStatsString(ent, m_info, team);
    //need to flush?
    if (strlen(stats) + 1 + strlen(extra) >= sizeof(stats) - 1) {
        gi.cprintf(ent, PRINT_HIGH, "%s", stats);
        stats[0] = 0;
    }
    strcat(stats, extra);
    gi.cprintf(ent, PRINT_HIGH, "%s", stats);
    // send one to the server console as well (to include in server demos)
    gi.cprintf(NULL, PRINT_HIGH, "%s", stats);
}

/**
 * Display general stats for player
 */
void TDM_GeneralStats_f(edict_t *ent, matchinfo_t *m_info, teamplayer_t *p_info,
        unsigned team) {
    static char stats[1024];
    int i, j, p_recvd, p_dealt;
    int team_kills, team_deaths, team_suicides, team_team_kills;
    int team_telefrags, team_dealt, team_recvd, team_t_dealt, team_t_recvd;

    team_kills = team_deaths = team_suicides = team_team_kills =
            team_telefrags = 0;
    team_dealt = team_recvd = team_t_dealt = team_t_recvd = p_recvd = p_dealt =
            0;
    stats[0] = 0;

    strcat(stats, va("\n"));
    strcat(stats, TDM_SetColorText(va("Total")));
    strcat(stats,
            va("  | %s\n",
                    TDM_SetColorText(
                            va(
                                    "Kills Dths Sui TKs Tele Dealt Recvd TDealt TRecvd"))));
    strcat(stats,
            va("-------+--------------------------------------------------\n"));

    if (p_info) {
        for (i = TDMG_BLASTER; i < TDMG_MAX; i++) {
            p_dealt += p_info->damage_dealt[i];
            p_recvd += p_info->damage_received[i];
        }

        strcat(stats,
                va("Player | %5d %4d %3d %3d %4d %5d %5d %6d %6d\n",
                        p_info->enemy_kills, p_info->deaths, p_info->suicides,
                        p_info->team_kills, p_info->telefrags, p_dealt, p_recvd,
                        p_info->team_dealt, p_info->team_recvd));
    }

    if (!m_info->is1v1) {
        for (j = 0; j < m_info->num_teamplayers; j++) {
            p_info = &(m_info->teamplayers[j]);

            if (p_info->team != team) {
                continue;
            }

            team_kills += p_info->enemy_kills;
            team_deaths += p_info->deaths;
            team_suicides += p_info->suicides;
            team_team_kills += p_info->team_kills;
            team_telefrags += p_info->telefrags;
            team_t_dealt += p_info->team_dealt;
            team_t_recvd += p_info->team_recvd;

            for (i = TDMG_BLASTER; i < TDMG_MAX; i++) {
                team_dealt += p_info->damage_dealt[i];
                team_recvd += p_info->damage_received[i];
            }
        }

        strcat(stats,
                va("Team   | %5d %4d %3d %3d %4d %5d %5d %6d %6d\n", team_kills,
                        team_deaths, team_suicides, team_team_kills,
                        team_telefrags, team_dealt, team_recvd, team_t_dealt,
                        team_t_recvd));
    }
    strcat(stats, va("\n"));
    gi.cprintf(ent, PRINT_HIGH, "%s", stats);
    // send one to the server console as well (to include in server demos)
    gi.cprintf(NULL, PRINT_HIGH, "%s", stats);
}

/**
 * Shows shitloads of useless information.
 *
 * Note it isn't hard to overflow the 1024 byte cprintf limit, which is why
 * this is split into multiple cprints. On non-R1Q2 servers, this will probably
 * cause overflows!
 */
void TDM_Stats_f(edict_t *ent, matchinfo_t *m_info) {
    int i;
    teamplayer_t *p_info = NULL;

    // after match stats.. don't guess the player, just pick the ent
    if (tdm_match_status == MM_SCOREBOARD) {
        for (i = 0; i < m_info->num_teamplayers; i++) {
            if (m_info->teamplayers[i].client == ent) {
                p_info = &(m_info->teamplayers[i]);
            }
        }

    }
    // find a player for stats
    else {
        if (tdm_match_status == MM_WARMUP) {
            m_info = &old_matchinfo;
        }
        p_info = TDM_GetInfoForPlayer(ent, m_info);
        if (!p_info) {
            return;
        }
        if (TDM_StatCheatCheck(ent, m_info, p_info->team)) {
            return;
        }
    }

    TDM_ItemsStats_f(ent, m_info, p_info);
    TDM_GeneralStats_f(ent, m_info, p_info, p_info->team);
}

/**
 * Shows team statistics
 */
void TDM_TeamStats_f(edict_t *ent, matchinfo_t *m_info) {
    if (m_info->is1v1) {
        TDM_Stats_f(ent, m_info);
    } else {
        int team;

        if (tdm_match_status == MM_WARMUP) {
            m_info = &old_matchinfo;
        }
        team = TDM_GetTeamFromMatchInfo(ent, m_info);
        if (team == -1) {
            return;
        }
        if (TDM_StatCheatCheck(ent, m_info, team)) {
            return;
        }
        TDM_TeamItemsStats_f(ent, m_info, team);
        TDM_GeneralStats_f(ent, m_info, NULL, team);
    }

}

/**
 * A player just disconnected, so remove the pointer to their edict
 * from the stats info to avoid new clients taking the same ent and
 * messing things up.
 */
void TDM_RemoveStatsLink(edict_t *ent) {
    int i;

    if (current_matchinfo.teamplayers) {
        for (i = 0; i < current_matchinfo.num_teamplayers; i++) {
            if (current_matchinfo.teamplayers[i].client == ent) {
                current_matchinfo.teamplayers[i].client = NULL;
            }
        }
    }
    if (old_matchinfo.teamplayers) {
        for (i = 0; i < old_matchinfo.num_teamplayers; i++) {
            if (old_matchinfo.teamplayers[i].client == ent) {
                old_matchinfo.teamplayers[i].client = NULL;
            }
        }
    }
}

/**
 * Builds the string for top/bottom shots
 */
char* TDM_BuildTopBottomShotsString(edict_t *ent, int team, qboolean top_shots) {
    static char stats[1400];
    unsigned i, j;
    float accuracy;
    int frags, deaths, hits, shots;
    char player[16];
    matchinfo_t *m_info;
    teamplayer_t *p_info;
    qboolean skip;

    m_info = &old_matchinfo;
    stats[0] = 0;

    if (!m_info->teamplayers) {
        gi.cprintf(ent, PRINT_HIGH, "That information is not available yet.\n");
        return stats;
    }

    if (team == -1) {
        strcat(stats,
                va("Total %sshots:\n\n", ((top_shots) ? "top" : "bottom")));
    } else {
        strcat(stats,
                va("Team '%s' %sshots:\n\n", old_matchinfo.teamnames[team],
                        ((top_shots) ? "top" : "bottom")));
    }
    strcat(stats, va("          %s | ", TDM_SetColorText(va("Weapon"))));
    strcat(stats,
            va("  %s\n",
                    TDM_SetColorText(va("Acc. Hits Shots Kills Deaths Name"))));
    strcat(stats,
            va("-----------------+--------------------------------------\n"));

    for (i = TDMG_BLASTER; i < TDMG_MAX; i++) {
        const gitem_t *item;

        frags = deaths = hits = shots = 0;
        skip = true;

        if (top_shots) {
            accuracy = 0.0f;
        } else {
            accuracy = 100.0f;
        }

        for (j = 0; j < m_info->num_teamplayers; j++) {
            p_info = &(m_info->teamplayers[j]);

            if ((int) p_info->team == team || team == -1) {
                //don't count where we didn't hit anything
                if (!p_info->shots_hit[i]) {
                    continue;
                }

                //this player has lower/higher accuracy.. skip him
                //check also for minimun shots fired which doesn't apply on bfg
                if ((top_shots
                        && accuracy
                                > (float) p_info->shots_hit[i]
                                        / (float) p_info->shots_fired[i])
                        || (!top_shots
                                && accuracy
                                        < (float) p_info->shots_hit[i]
                                                / (float) p_info->shots_fired[i])
                        || shots > 10 * p_info->shots_fired[i]
                        || (p_info->shots_fired[i] < 10 && i != TDMG_BFG10K)) {
                    continue;
                }

                skip = false;

                shots = p_info->shots_fired[i];
                hits = p_info->shots_hit[i];
                frags = p_info->killweapons[i];
                deaths = p_info->deathweapons[i];

                //already shouldn't be more than 15!
                strcpy(player, p_info->name);
                accuracy = (float) hits / (float) shots;
            }
        }

        // we don't need to draw this weapon
        if (skip) {
            continue;
        }

        item = GETITEM(tdmg_weapons[i]);

        strcat(stats,
                va("%16.16s | %5.1f%% %4d %5d %5d %6d %s\n", item->pickup_name,
                        accuracy * 100, hits, shots, frags, deaths, player));
    }

    return stats;
}

/**
 * Show Top/Bottom Shots info. Only available after the match
 */
void TDM_TopBottomShots_f(edict_t *ent, qboolean team_stats, qboolean top_shots) {
    const char *stats;
    int team = -1;

    if (team_stats) {
        team = TDM_GetTeamFromMatchInfo(ent, &old_matchinfo);
        if (team == -1)
            return;
    }

    stats = TDM_BuildTopBottomShotsString(ent, team, top_shots);

    if (stats[0]) {
        gi.cprintf(ent, PRINT_HIGH, "%s", stats);
    }
}

/**
 * Get teamplayer info for a join code.
 */
teamplayer_t* TDM_FindTeamplayerForJoinCode(unsigned code) {
    int i;

    for (i = 0; i < current_matchinfo.num_teamplayers; i++) {
        if (current_matchinfo.teamplayers[i].joincode == code) {
            return current_matchinfo.teamplayers + i;
        }
    }
    return NULL;
}

/**
 *
 */
/**
 * A running match's stats entry of ent, NULL if there is none.
 */
static teamplayer_t *TDM_MatchTeamplayer(edict_t *ent) {
    if (tdm_match_status < MM_PLAYING || tdm_match_status == MM_SCOREBOARD
            || !ent->client || !ent->client->pers.team) {
        return NULL;
    }
    return ent->client->resp.teamplayerinfo;
}

/**
 * ent is about to leave their team during the match, how for the stats. The
 * first reason given wins: a kick is a kick, not the disconnect it causes.
 */
void TDM_LeavingMatch(edict_t *ent, const char *how) {
    teamplayer_t *t = TDM_MatchTeamplayer(ent);

    if (t && !t->left_by) {
        t->left_by = how;
    }
}

/**
 * ent just got on a team during the match, picked or invited by picker
 * (NULL: on their own, a joincode).
 */
void TDM_JoinedMatch(edict_t *ent, edict_t *picker) {
    teamplayer_t *t = TDM_MatchTeamplayer(ent);

    if (!t) {
        return;
    }
    t->left_by = NULL;
    if (picker && picker->inuse) {
        TDM_GetStatsId(picker, t->picked_by, sizeof(t->picked_by));
    }
}

void TDM_SetupTeamInfoForPlayer(edict_t *ent, teamplayer_t *info) {
    const char *code;

    //clear old link
    if (ent->client->resp.teamplayerinfo) {
        ent->client->resp.teamplayerinfo->client = NULL;
    }

    strcpy(info->name, ent->client->pers.netname);
    TDM_GetStatsId(ent, info->stats_id, sizeof(info->stats_id));

    info->client = ent;
    info->ping = ent->client->ping;
    info->team = ent->client->pers.team;
    info->matchinfo = &current_matchinfo;
    info->started = true;   // TDM_AddPlayerToMatchinfo clears it for late joiners

    //user has a preferred joincode they want to always use
    code = Info_ValueForKey(ent->client->pers.userinfo, "joincode");
    if (code[0]) {
        unsigned value;

        value = strtoul(code, NULL, 10);
        if (!value || TDM_FindTeamplayerForJoinCode(value)) {
            gi.cprintf(ent, PRINT_HIGH,
                    "Your preferred join code could not be set.\n");
        } else {
            info->joincode = value;
        }
    }

    if (!info->joincode) {
        unsigned joincode;

        //no prefered code, they get random
        do {
            joincode = genrand_uniform(9999) + 1;
        } while (TDM_FindTeamplayerForJoinCode(joincode));

        info->joincode = joincode;
    }

    G_StuffCmd(ent, "set joincode \"%u\" u\n", info->joincode);
    gi.cprintf(ent, PRINT_HIGH, "Your join code for this match is %s\n",
            TDM_SetColorText(va("%u", info->joincode)));

    ent->client->resp.teamplayerinfo = info;
}

/**
 * Record who is in this match for stats / scores tracking in the event a player
 * disconnects mid-match or something.
 */
void TDM_SetupMatchInfoAndTeamPlayers(void) {
    int i;
    edict_t *ent;

    current_matchinfo.game_mode = g_gamemode->value;
    current_matchinfo.timelimit = g_match_time->value / 60;
    strcpy(current_matchinfo.mapname, level.mapname);
    strcpy(current_matchinfo.teamnames[TEAM_A], teaminfo[TEAM_A].name);
    strcpy(current_matchinfo.teamnames[TEAM_B], teaminfo[TEAM_B].name);
    current_matchinfo.num_teamplayers = teaminfo[TEAM_A].players
            + teaminfo[TEAM_B].players;
    current_matchinfo.teamplayers = gi.TagMalloc(
            current_matchinfo.num_teamplayers * sizeof(teamplayer_t), TAG_GAME);
    current_matchinfo.is1v1 = TDM_Is1V1();

    for (i = 0, ent = g_edicts + 1; ent <= g_edicts + game.maxclients; ent++) {
        //for old servers, we may need to detect and cleanup any stale clients from map changes. we do this here
        //since we don't want to prematurely kill someone who may be taking a long time to connect (eg, map download)
        if (!ent->inuse) {
            if (ent->client->pers.connected) {
                if (!(game.server_features & GMF_WANT_ALL_DISCONNECTS)) {
                    gi.dprintf(
                            "TDM_SetupMatchInfoAndTeamPlayers: Unclean disconnect of client %d.\n",
                            (int) (ent - g_edicts - 1));
                    memset(&ent->client->pers, 0, sizeof(ent->client->pers));
                    ent->solid = SOLID_NOT;
                    ent->s.modelindex = ent->s.effects = ent->s.sound = 0;
                    gi.unlinkentity(ent);
                } else {
                    //the server guarantees they are still connected,
                    //just remove them from any team to prevent rejoining mid-game
                    ent->client->pers.team = TEAM_SPEC;
                }
            }
            continue;
        }

        if (ent->client->resp.teamplayerinfo) {
            TDM_Error(
                    "TDM_SetupMatchInfoAndTeamPlayers: should not have teamplayerinfo");
        }
        if (ent->client->pers.team) {
            TDM_SetupTeamInfoForPlayer(ent, current_matchinfo.teamplayers + i);
            i++;
        }

        // reset timeout counter
        ent->client->pers.timeout_count = 0;
    }

    if (teaminfo[TEAM_A].captain) {
        current_matchinfo.captains[TEAM_A] =
                teaminfo[TEAM_A].captain->client->resp.teamplayerinfo;
    }

    if (teaminfo[TEAM_B].captain) {
        current_matchinfo.captains[TEAM_B] =
                teaminfo[TEAM_B].captain->client->resp.teamplayerinfo;
    }

    if (teaminfo[TEAM_A].players > teaminfo[TEAM_B].players) {
        current_matchinfo.max_players_per_team = teaminfo[TEAM_A].players;
    } else {
        current_matchinfo.max_players_per_team = teaminfo[TEAM_B].players;
    }

    current_matchinfo.lineup[TEAM_A] = teaminfo[TEAM_A].players;
    current_matchinfo.lineup[TEAM_B] = teaminfo[TEAM_B].players;
}

/**
 * Returns true for items we want to keep track of for stats
 */
qboolean TDM_IsTrackableItem(edict_t *ent) {
    if (!ent->item) {
        TDM_Error("TDM_IsTrackableItem: Got entity %d with no item",
                (int) (ent - g_edicts));
    }

    //we don't track stuff during warmup
    if (tdm_match_status < MM_PLAYING || tdm_match_status == MM_SCOREBOARD) {
        return false;
    }

    //its health, but not megahealth
    if (ent->item == GETITEM(ITEM_ITEM_HEALTH) && !(ent->style & HEALTH_TIMED)) {
        return false;
    }

    //useless counting this
    if (ent->item->flags & IT_AMMO) {
        return false;
    }

    //ignore tossed / dropped weapons
    if (ent->spawnflags & (DROPPED_ITEM | DROPPED_PLAYER_ITEM)) {
        return false;
    }

    //ignore weapons if weapon stay is enabled
    if ((ent->item->flags & IT_WEAPON)
            && ((int) dmflags->value & DF_WEAPONS_STAY)) {
        return false;
    }

    //armor shards aren't worth tracking
    if (ent->item->tag == ARMOR_SHARD) {
        return false;
    }

    //by now we should have everything else - armor, weapons, powerups and mh
    return true;
}

/**
 * An item (re)spawned, track count for stats
 */
void TDM_ItemSpawned(edict_t *ent) {
    // as per players requests, only items that are grabbed count towards the
    // total
    return;

}

/**
 * Someone grabbed an item, do stuff for stats if needed.
 */
void TDM_ItemGrabbed(edict_t *ent, edict_t *player) {
    //do we want to track it?
    if (!TDM_IsTrackableItem(ent)) {
        return;
    }

    //as per players requests, only items that are grabbed count towards the total
    current_matchinfo.item_spawn_count[ITEM_INDEX(ent->item)]++;

    //something bad happened if this is hit!
    if (!player->client->resp.teamplayerinfo) {
        TDM_Error("TDM_ItemGrabbed: No teamplayerinfo for client %d",
                (int) (player - g_edicts - 1));
    }

    //add it
    player->client->resp.teamplayerinfo->items_collected[ITEM_INDEX(ent->item)]++;
}

/**
 * Identify a client for external stats: their stats_id userinfo if set,
 * otherwise an MD5 hash (hex) of their IP address, or of their name if they
 * have no IP address. Always produces a value.
 */
void TDM_GetStatsId(edict_t *ent, char *out, size_t size) {
    const char *stats_id;
    const char *key;
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int mdlen, i;
    size_t len;

    out[0] = '\0';

    stats_id = Info_ValueForKey(ent->client->pers.userinfo, "stats_id");
    if (stats_id[0]) {
        Q_strncpy(out, stats_id, size - 1);
        return;
    }

    // no usable address (eg a loopback client), hash their name instead
    if (ent->client->pers.address.type == NA_IP
            || ent->client->pers.address.type == NA_IP6) {
        key = IP(&ent->client->pers.address);
    } else {
        key = ent->client->pers.netname;
    }

    if (!EVP_Digest(key, strlen(key), md, &mdlen, EVP_md5(), NULL)) {
        gi.dprintf("TDM_GetStatsId: MD5 failed, using the plain value for %s\n",
                ent->client->pers.netname);
        Q_strncpy(out, key, size - 1);
        return;
    }

    len = 0;
    for (i = 0; i < mdlen && len + 3 <= size; i++) {
        len += sprintf(out + len, "%02x", md[i]);
    }
}

/**
 * Growable buffer used to build the stats JSON. Uses malloc since ownership
 * is handed to the HTTP layer, which frees it when the request completes.
 */
typedef struct {
    char *data;
    size_t len;
    size_t size;
    qboolean failed;
} jsonbuf_t;

/**
 * printf-style append to a jsonbuf_t, growing it as needed.
 */
static void JSON_Append(jsonbuf_t *b, const char *fmt, ...) {
    va_list argptr;
    int needed;
    char *tmp;

    if (b->failed) {
        return;
    }

    va_start(argptr, fmt);
    needed = vsnprintf(b->data + b->len, b->size - b->len, fmt, argptr);
    va_end(argptr);

    if (needed < 0) {
        b->failed = true;
        return;
    }

    if (b->len + needed >= b->size) {
        size_t newsize = b->size;

        while (b->len + needed >= newsize) {
            newsize *= 2;
        }

        tmp = realloc(b->data, newsize);
        if (!tmp) {
            b->failed = true;
            return;
        }
        b->data = tmp;
        b->size = newsize;

        va_start(argptr, fmt);
        vsnprintf(b->data + b->len, b->size - b->len, fmt, argptr);
        va_end(argptr);
    }

    b->len += needed;
}

/**
 * Append a quoted JSON string, or null for NULL/empty. Quake 2 text uses the
 * high bit for colored characters which isn't valid UTF-8, so it's stripped.
 */
static void JSON_AppendString(jsonbuf_t *b, const char *s) {
    unsigned char c;

    if (!s || !s[0]) {
        JSON_Append(b, "null");
        return;
    }

    JSON_Append(b, "\"");
    for (; *s; s++) {
        c = (unsigned char) *s & 0x7f;

        if (c == '"' || c == '\\') {
            JSON_Append(b, "\\%c", c);
        } else if (c < 0x20 || c == 0x7f) {
            JSON_Append(b, "\\u%04x", c);
        } else {
            JSON_Append(b, "%c", c);
        }
    }
    JSON_Append(b, "\"");
}

/**
 * The "winner" of the stats: home, away, tie, or none for a canceled match
 * or one that stopped without an end. A canceled match has TEAM_SPEC like a
 * tie, its status tells them apart.
 */
static const char *TDM_WinnerName(const matchinfo_t *m_info) {
    if (m_info->winning_team < 0
            || (m_info->status && !strcmp(m_info->status, "canceled"))) {
        return "none";
    }
    if (m_info->winning_team == TEAM_A) {
        return "home";
    }
    if (m_info->winning_team == TEAM_B) {
        return "away";
    }
    return "tie";
}

/**
 * Append one entry of a player's "items" array. Non-weapons pass tdmg 0 and
 * report zero kills/deaths/damage and no accuracy.
 */
static void JSON_AppendItemStats(jsonbuf_t *b, matchinfo_t *m_info,
        teamplayer_t *p, int item_index, int tdmg) {
    const gitem_t *item;
    unsigned missed;

    item = GETITEM(item_index);

    // only items that someone grabbed are counted, see TDM_ItemGrabbed
    if (m_info->item_spawn_count[item_index] > p->items_collected[item_index]) {
        missed = m_info->item_spawn_count[item_index]
                - p->items_collected[item_index];
    } else {
        missed = 0;
    }

    JSON_Append(b, "{\"name\":");
    JSON_AppendString(b,
            (item_index == ITEM_ITEM_HEALTH) ? "MegaHealth" : item->pickup_name);
    JSON_Append(b, ",\"classname\":");
    JSON_AppendString(b, item->classname);

    if (tdmg && p->shots_fired[tdmg]) {
        JSON_Append(b, ",\"accuracy\":%.1f",
                (float) p->shots_hit[tdmg] / (float) p->shots_fired[tdmg]
                        * 100.0f);
    } else {
        JSON_Append(b, ",\"accuracy\":null");
    }

    JSON_Append(b, ",\"shots\":%u,\"hits\":%u,\"kills\":%u,\"deaths\":%u"
            ",\"damage_dealt\":%u,\"damage_received\":%u"
            ",\"pickups\":%u,\"missed\":%u}",
            tdmg ? p->shots_fired[tdmg] : 0, tdmg ? p->shots_hit[tdmg] : 0,
            tdmg ? p->killweapons[tdmg] : 0, tdmg ? p->deathweapons[tdmg] : 0,
            tdmg ? p->damage_dealt[tdmg] : 0,
            tdmg ? p->damage_received[tdmg] : 0,
            p->items_collected[item_index], missed);
}

/**
 * Append one entry of the "players" array.
 */
static void JSON_AppendPlayerStats(jsonbuf_t *b, matchinfo_t *m_info,
        teamplayer_t *p) {
    unsigned dealt, recvd;
    int i, ping;
    qboolean first;

    // same as the scoreboard: live ping if still connected, else the one
    // recorded when they joined the match
    if (p->client) {
        ping = TDM_PingHandicap(p->client->client->ping);
    } else {
        ping = p->ping;
    }

    dealt = recvd = 0;
    for (i = TDMG_BLASTER; i < TDMG_MAX; i++) {
        dealt += p->damage_dealt[i];
        recvd += p->damage_received[i];
    }

    JSON_Append(b, "{\"name\":");
    JSON_AppendString(b, p->name);
    JSON_Append(b, ",\"stats_id\":");
    JSON_AppendString(b, p->stats_id);
    JSON_Append(b, ",\"team\":\"%s\"", (p->team == TEAM_A) ? "home" : "away");
    JSON_Append(b, ",\"ping\":%d", ping);
    JSON_Append(b, ",\"kills\":%u,\"deaths\":%u,\"suicides\":%u"
            ",\"team_kills\":%u,\"telefrags\":%u"
            ",\"damage_dealt\":%u,\"damage_received\":%u"
            ",\"team_damage_dealt\":%u,\"team_damage_received\":%u",
            p->enemy_kills, p->deaths, p->suicides, p->team_kills,
            p->telefrags, dealt, recvd, p->team_dealt, p->team_recvd);

    // started: in the match from its start; finished: still on their team
    // at the end; played_secs: on their team while the match was played
    JSON_Append(b, ",\"started\":%s,\"finished\":%s,\"played_secs\":%d",
            p->started ? "true" : "false",
            (p->client && p->client->inuse
                    && p->client->client->pers.team == p->team)
                    ? "true" : "false",
            FRAMES_TO_SECS(p->played_frames));

    // left_by: how they left their team, null if they didn't; picked_by:
    // stats_id of who picked or invited them during the match
    JSON_Append(b, ",\"left_by\":");
    JSON_AppendString(b, p->left_by);
    JSON_Append(b, ",\"picked_by\":");
    JSON_AppendString(b, p->picked_by);

    JSON_Append(b, ",\"quad_kills\":%u,\"quad_deaths\":%u"
            ",\"quad_damage_dealt\":%u,\"quad_damage_received\":%u"
            ",\"pent_kills\":%u,\"pent_deaths\":%u"
            ",\"pent_damage_dealt\":%u,\"pent_damage_received\":%u",
            p->quad_kills, p->quad_deaths, p->quad_dealt, p->quad_recvd,
            p->pent_kills, p->pent_deaths, p->pent_dealt, p->pent_recvd);

    // every weapon, then any non-weapon item that was picked up this match
    JSON_Append(b, ",\"items\":[");
    first = true;
    for (i = TDMG_BLASTER; i < TDMG_MAX; i++) {
        if (!first) {
            JSON_Append(b, ",");
        }
        JSON_AppendItemStats(b, m_info, p, tdmg_weapons[i], i);
        first = false;
    }

    for (i = 1; i < game.num_items; i++) {
        if (i >= ITEM_WEAPON_BLASTER && i <= ITEM_AMMO_SLUGS) {
            continue;
        }

        if (!p->items_collected[i] && !m_info->item_spawn_count[i]) {
            continue;
        }

        JSON_Append(b, ",");
        JSON_AppendItemStats(b, m_info, p, i, 0);
    }
    JSON_Append(b, "]}");
}

/**
 * Build the JSON document describing the match that just ended. Returns a
 * malloc'd string (length in *len) or NULL on failure.
 */
static char* TDM_BuildMatchStatsJSON(size_t *len) {
    jsonbuf_t b;
    char timestr[32];
    time_t t;
    cvar_t *demohostname;
    edict_t *ent;
    char stats_id[MAX_INFO_VALUE];
    int i;
    qboolean first;

    b.size = 16384;
    b.len = 0;
    b.failed = false;
    b.data = malloc(b.size);
    if (!b.data) {
        return NULL;
    }
    b.data[0] = '\0';

    t = time(NULL);
    strftime(timestr, sizeof(timestr), "%Y-%m-%dT%H:%M:%SZ", gmtime(&t));

    JSON_Append(&b, "{\"time\":\"%s\",\"map\":", timestr);
    JSON_AppendString(&b, current_matchinfo.mapname);

    // still recording here, the file gets this name when the MVD is stopped
    JSON_Append(&b, ",\"demo\":");
    if (game.mvd.recording) {
        JSON_AppendString(&b, va("%s.mvd2%s", game.mvd.filename,
                game.mvd.compressed ? ".gz" : ""));
    } else {
        JSON_Append(&b, "null");
    }

    demohostname = gi.cvar("g_demo_hostname", NULL, 0);
    JSON_Append(&b, ",\"demo_hostname\":");
    JSON_AppendString(&b, demohostname ? demohostname->string : NULL);

    JSON_Append(&b, ",\"home_team\":");
    JSON_AppendString(&b, teaminfo[TEAM_A].name);
    JSON_Append(&b, ",\"home_score\":%d,\"away_team\":", teaminfo[TEAM_A].score);
    JSON_AppendString(&b, teaminfo[TEAM_B].name);
    JSON_Append(&b, ",\"away_score\":%d", teaminfo[TEAM_B].score);

    // how it ended and who the game announced as the winner. An aborted match
    // still announces one, its status tells it wasn't played out.
    JSON_Append(&b, ",\"status\":");
    JSON_AppendString(&b, current_matchinfo.status);
    JSON_Append(&b, ",\"winner\":\"%s\"", TDM_WinnerName(&current_matchinfo));

    // g_gamemode (0 TDM, 1 ITDM, 2 1v1), timelimit in minutes, players per
    // team when the match started
    JSON_Append(&b, ",\"mode\":%d,\"timelimit\":%d"
            ",\"home_lineup\":%d,\"away_lineup\":%d",
            current_matchinfo.game_mode, current_matchinfo.timelimit,
            current_matchinfo.lineup[TEAM_A], current_matchinfo.lineup[TEAM_B]);

    // includes players who disconnected before the end
    JSON_Append(&b, ",\"players\":[");
    first = true;
    for (i = 0; i < current_matchinfo.num_teamplayers; i++) {
        teamplayer_t *p = &current_matchinfo.teamplayers[i];

        if (p->team != TEAM_A && p->team != TEAM_B) {
            continue;
        }

        if (!first) {
            JSON_Append(&b, ",");
        }
        JSON_AppendPlayerStats(&b, &current_matchinfo, p);
        first = false;
    }

    JSON_Append(&b, "],\"spectators\":[");
    first = true;
    FOREACH_CLIENT(ent) {
        if (!ent->inuse || ent->client->pers.team != TEAM_SPEC
                || ent->client->pers.mvdclient) {
            continue;
        }

        TDM_GetStatsId(ent, stats_id, sizeof(stats_id));

        if (!first) {
            JSON_Append(&b, ",");
        }
        JSON_Append(&b, "{\"name\":");
        JSON_AppendString(&b, ent->client->pers.netname);
        JSON_Append(&b, ",\"stats_id\":");
        JSON_AppendString(&b, stats_id);
        JSON_Append(&b, "}");
        first = false;
    }
    JSON_Append(&b, "]}");

    if (b.failed) {
        free(b.data);
        return NULL;
    }

    *len = b.len;
    return b.data;
}

/**
 * The match just ended, POST its stats to g_stats_url if enabled.
 */
void TDM_SendMatchStats(void) {
    char *json;
    size_t len;

    if (!g_send_stats->value || !g_stats_url->string[0]) {
        return;
    }

    if (!current_matchinfo.teamplayers) {
        return;
    }

    json = TDM_BuildMatchStatsJSON(&len);
    if (!json) {
        gi.dprintf("TDM_SendMatchStats: failed to build stats JSON\n");
        return;
    }

    HTTP_PostJSON(g_stats_url->string, g_stats_token->string, json, len);
}
