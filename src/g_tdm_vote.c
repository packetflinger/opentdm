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

//The voting file! Here is all the voting stuff, including web config
//download setup and parsing of configs, applying votes and all that.

#include "g_local.h"
#include "g_tdm.h"

//the ordering of weapons must match ITEM_ defines too!
const weaponinfo_t	weaponvotes[WEAPON_MAX] = 
{
    {{"shot",  "sg"},  WEAPON_SHOTGUN,         ITEM_WEAPON_SHOTGUN},
    {{"sup",   "ssg"}, WEAPON_SSHOTGUN,        ITEM_WEAPON_SUPERSHOTGUN},
    {{"mac",   "mg"},  WEAPON_MACHINEGUN,      ITEM_WEAPON_MACHINEGUN},
    {{"cha",   "cg"},  WEAPON_CHAINGUN,        ITEM_WEAPON_CHAINGUN},
    {{"han",   "hg"},  WEAPON_GRENADES,        ITEM_AMMO_GRENADES},
    {{"gre",   "gl"},  WEAPON_GRENADELAUNCHER, ITEM_WEAPON_GRENADELAUNCHER},
    {{"roc",   "rl"},  WEAPON_ROCKETLAUNCHER,  ITEM_WEAPON_ROCKETLAUNCHER},
    {{"hyper", "hb"},  WEAPON_HYPERBLASTER,    ITEM_WEAPON_HYPERBLASTER},
    {{"rail",  "rg"},  WEAPON_RAILGUN,         ITEM_WEAPON_RAILGUN},
    {{"bfg",   "10k"}, WEAPON_BFG10K,          ITEM_WEAPON_BFG},
};

const powerupinfo_t	powerupvotes[POWERUP_MAX] = 
{
    {{"quad"},         POWERUP_QUAD,           ITEM_ITEM_QUAD},
    {{"invul"},        POWERUP_INVULN,         ITEM_ITEM_INVULNERABILITY,},
    {{"ps"},           POWERUP_POWERSHIELD,    ITEM_ITEM_POWER_SHIELD},
    {{"powerscreen"},  POWERUP_POWERSCREEN,    ITEM_ITEM_POWER_SCREEN},
    {{"silencer"},     POWERUP_SILENCER,       ITEM_ITEM_SILENCER},
    {{"rebreather"},   POWERUP_REBREATHER,     ITEM_ITEM_BREATHER},
    {{"envirosuit"},   POWERUP_ENVIROSUIT,     ITEM_ITEM_ENVIRO},
};

const armorinfo_t armorvotes[ARMOR_MAX] =
{
    {{"jacket", "ga"}, ITEM_ARMOR_JACKET,      ITEM_ITEM_ARMOR_JACKET},
    {{"combat", "ya"}, ITEM_ARMOR_COMBAT,      ITEM_ITEM_ARMOR_COMBAT},
    {{"body",   "ra"}, ITEM_ARMOR_BODY,        ITEM_ITEM_ARMOR_BODY},
    {{"shard",  "sh"}, ITEM_ARMOR_SHARD,       ITEM_ITEM_ARMOR_SHARD},
};

//current vote
vote_t          vote;

//cached configs
tdm_config_t    tdm_configs;

//settings non-default?
qboolean        tdm_settings_not_default;

//config list
char            **tdm_configlist;
char            tdm_configlist_string[900];

tdm_download_t  tdm_vote_download;

void EndDMLevel (void);

/*
 * Apply a vote
 */
void TDM_ApplyVote(void) {
    char value[16];
    vote.applying = true;
    //only some flags cause settings change, restart, kick, abort, etc don't.
    if (vote.flags
            & (
            VOTE_TIMELIMIT | VOTE_WEAPONS | VOTE_POWERUPS | VOTE_GAMEMODE
                    | VOTE_TELEMODE | VOTE_TIEMODE |
                    VOTE_SWITCHMODE | VOTE_OVERTIME | VOTE_CONFIG
                    | VOTE_WEBCONFIG | VOTE_CHAT | VOTE_BUGS |
                    VOTE_TDM_SPAWNMODE | VOTE_1V1_SPAWNMODE))
        tdm_settings_not_default = true;

    if (vote.flags & VOTE_CONFIG) {
        gi.bprintf(PRINT_CHAT, "New config: %s\n", vote.configname);
        gi.AddCommandString(
                va("exec configs/%s\nsv applysettings\n", vote.configname));
    } else if (vote.flags & VOTE_WEBCONFIG) {
        gi.bprintf(PRINT_CHAT, "New web config: %s\n", vote.configname);
    }

    if (vote.flags & VOTE_TIMELIMIT) {
        sprintf(value, "%d", vote.newtimelimit * 60);
        g_match_time = gi.cvar_set("g_match_time", value);

        if (!(vote.flags & (VOTE_CONFIG | VOTE_WEBCONFIG))) {
            gi.bprintf(PRINT_CHAT, "New timelimit: %d minute%s\n",
                    (int) vote.newtimelimit, vote.newtimelimit == 1 ? "" : "s");
        }

        //update matchinfo, since this can be voted mid-game
        if (tdm_match_status >= MM_PLAYING
                && tdm_match_status < MM_SCOREBOARD) {
            current_matchinfo.timelimit = g_match_time->value / 60;
            level.match_end_framenum = level.match_start_framenum
                    + SECS_TO_FRAMES(g_match_time->value);

            //end immediately if timelimit was reduced
            if (level.match_end_framenum < level.framenum) {
                level.match_end_framenum = level.framenum;
            }

            //tl was extended during OT, remove OT
            if (level.match_end_framenum > level.framenum
                    && (tdm_match_status == MM_OVERTIME
                            || tdm_match_status == MM_SUDDEN_DEATH)) {
                gi.bprintf(PRINT_HIGH, "Timelimit extended, %s canceled!\n",
                        tdm_match_status == MM_OVERTIME ?
                                "overtime" : "sudden death");
                tdm_match_status = MM_PLAYING;
            }
        }
    }

    if (vote.flags & VOTE_KICK) {
        TDM_LeavingMatch(vote.victim, "kick");
        gi.AddCommandString(
                va("kick %d\n", (int) (vote.victim - g_edicts - 1)));
    }

    if (vote.flags & VOTE_WEAPONS) {
        sprintf(value, "%d", vote.newweaponflags);
        g_itemflags = gi.cvar_set("g_itemflags", value);
    }

    if (vote.flags & VOTE_POWERUPS) {
        sprintf(value, "%d", vote.newpowerupflags);
        g_powerupflags = gi.cvar_set("g_powerupflags", value);
    }

    if (vote.flags & (VOTE_WEAPONS | VOTE_POWERUPS))
        TDM_ResetLevel();

    if (vote.flags & VOTE_GAMEMODE) {
        if (vote.gamemode == GAMEMODE_ITDM) {
            dmflags = gi.cvar_set("dmflags", g_itdmflags->string);
        } else if (vote.gamemode == GAMEMODE_TDM) {
            dmflags = gi.cvar_set("dmflags", g_tdmflags->string);
        } else if (vote.gamemode == GAMEMODE_1V1) {
            dmflags = gi.cvar_set("dmflags", g_1v1flags->string);
        }

        //we force it here since we're in warmup and we know what we're doing.
        //g_gamemode is latched otherwise to prevent server op from changing it
        //via rcon / console mid game and ruining things.
        gi.cvar_forceset("g_gamemode", va("%d", vote.gamemode));

        //0000129: Possible to start 1v1 with more than 2 players
        if (vote.gamemode == GAMEMODE_1V1) {
            edict_t *ent;
            int i;

            for (i = 1; i <= game.maxclients; i++) {
                ent = g_edicts + i;

                if (!ent->inuse) {
                    continue;
                }

                if (ent->client->pers.team
                        && teaminfo[ent->client->pers.team].captain != ent) {
                    TDM_LeftTeam(ent, false);
                    respawn(ent);
                }
            }
        }

        TDM_ResetGameState();
        TDM_UpdateConfigStrings(true);
    }

    if (vote.flags & VOTE_TIEMODE) {
        sprintf(value, "%d", vote.tiemode);
        g_tie_mode = gi.cvar_set("g_tie_mode", value);
    }

    if (vote.flags & VOTE_SWITCHMODE) {
        sprintf(value, "%d", vote.switchmode);
        g_fast_weap_switch = gi.cvar_set("g_fast_weap_switch", value);
    }

    if (vote.flags & VOTE_TELEMODE) {
        sprintf(value, "%d", vote.telemode);
        g_teleporter_nofreeze = gi.cvar_set("g_teleporter_nofreeze", value);
    }

    if (vote.flags & VOTE_CHAT) {
        sprintf(value, "%d", vote.newchatmode);
        g_chat_mode = gi.cvar_set("g_chat_mode", value);
    }

    if (vote.flags & VOTE_OVERTIME) {
        sprintf(value, "%d", vote.overtimemins * 60);
        g_overtime = gi.cvar_set("g_overtime", value);

        if (!(vote.flags & (VOTE_CONFIG | VOTE_WEBCONFIG))) {
            gi.bprintf(PRINT_CHAT, "New overtime: %d minute%s\n",
                    (int) vote.overtimemins, vote.overtimemins == 1 ? "" : "s");
        }
    }

    // let's have this in the end, so it doesn't mess up with other votes like gamemode
    if (vote.flags & VOTE_MAP) {
        strcpy(level.nextmap, vote.newmap);
        if (!(vote.flags & (VOTE_CONFIG | VOTE_WEBCONFIG))) {
            gi.bprintf(PRINT_CHAT, "New map: %s\n", vote.newmap);
        }
        EndDMLevel();
    }

    if (vote.flags & VOTE_RESTART) {
        edict_t *ent;

        //abort the match instead of restarting if either team has no players
        if (!teaminfo[TEAM_A].players || !teaminfo[TEAM_B].players) {
            goto abort;
        }

        gi.bprintf(PRINT_CHAT, "Restarting the match...\n");

        //send the stats of the match being thrown away
        TDM_ReportUnfinished("restarted");

        //ugly, but we need to free dynamic memory since the match start allocs a new array
        gi.TagFree(current_matchinfo.teamplayers);
        current_matchinfo.teamplayers = NULL;

        //clear stale teamplayerinfo pointers
        FOREACH_CLIENT(ent) {
            if (ent->inuse) {
                ent->client->resp.teamplayerinfo = NULL;
                ent->client->resp.score = 0;
            }
        }

        TDM_BeginCountdown();
    }

    if (vote.flags & VOTE_SHUFFLE) {
        gi.bprintf(PRINT_HIGH, "Teams have been randomly shuffled.\n");
        TDM_RandomizeTeams();
    }

    if (vote.flags & VOTE_ARMOR_TIMER) {
        sprintf(value, "%d", vote.armor_timer);
        g_armor_timer = gi.cvar_set("g_armor_timer", value);
    }

    if (vote.flags & VOTE_WEAPON_TIMER) {
        sprintf(value, "%d", vote.weapon_timer);
        g_weapon_timer = gi.cvar_set("g_weapon_timer", value);
    }

    if (vote.flags & VOTE_TIMEOUT_LIMIT) {
        sprintf(value, "%d", vote.timeoutlimit);
        g_timeout_limit = gi.cvar_set("g_timeout_limit",
                va("%d", vote.timeoutlimit));
        gi.bprintf(PRINT_HIGH, "Per-player timeout limit set to %d\n",
                vote.timeoutlimit);
    }

    if (vote.flags & VOTE_TIMEOUT_CAPTAIN) {
        sprintf(value, "%d", vote.timeoutcaptain);
        g_timeout_captain = gi.cvar_set("g_timeout_captain",
                va("%d", vote.timeoutcaptain));
        gi.bprintf(PRINT_HIGH, "%s\n",
                (vote.timeoutcaptain) ?
                        "Captains only can call timeout" :
                        "Any player can call timeout");
    }

    if (vote.flags & VOTE_ABORT) {
        abort: gi.bprintf(PRINT_CHAT, "Match aborted.\n");
        TDM_AbortMatch();
    }

    if (vote.flags & VOTE_BUGS) {
        sprintf(value, "%d", vote.bugs);
        g_bugs = gi.cvar_set("g_bugs", value);
    }

    if (vote.flags & VOTE_TDM_SPAWNMODE) {
        sprintf(value, "%d", vote.spawn_mode);
        g_tdm_spawn_mode = gi.cvar_set("g_tdm_spawn_mode", value);
    }

    if (vote.flags & VOTE_1V1_SPAWNMODE) {
        sprintf(value, "%d", vote.spawn_mode);
        g_1v1_spawn_mode = gi.cvar_set("g_1v1_spawn_mode", value);
    }

    if (vote.flags & VOTE_SWAPPLAYERS) {
        gi.bprintf(PRINT_HIGH, "Swapping players\n");
        TDM_SwapPlayers(vote.swap1, vote.swap2);
    }

    vote.applying = false;
}

/**
 * Display the vote on the screen during active vote.
 */
void TDM_UpdateVoteConfigString(void) {
    int vote_time = 0;
    int vote_total = 0;
    int vote_hold = 0;
    int vote_yes = 0;
    int vote_no = 0;
    edict_t *ent;
    char vote_string[1024];

    *vote_string = 0;

    if (vote.active) {
        FOREACH_CLIENT(ent) {
            if (!ent->inuse) {
                continue;
            }

            if (!ent->client->pers.team) {
                continue;
            }

            if (ent->client->resp.vote == VOTE_YES) {
                vote_yes++;
            } else if (ent->client->resp.vote == VOTE_NO) {
                vote_no++;
            } else if (ent->client->resp.vote == VOTE_HOLD) {
                vote_hold++;
            }

            vote_total++;
        }

        if (vote_total % 2 == 0) {
            vote_total = vote_total / 2 + 1;
        } else {
            vote_total = ceil((float) vote_total / 2.0f);
        }

        vote_time = FRAMES_TO_SECS(vote.end_frame - level.framenum);
        sprintf(vote_string, "Vote: %s. Yes: %d (%d) No: %d [%02d]",
                vote.vote_string, vote_yes, vote_total, vote_no, vote_time);

        if (strlen(vote_string) > 63) {
            sprintf(vote_string,
                    "Vote: type 'vote' to see changes. Yes: %d (%d) No: %d [%02d]",
                    vote_yes, vote_total, vote_no, vote_time);
        }
    }

    gi.configstring(CS_TDM_VOTE_STRING, vote_string);
}

/**
 * Announce vote to other players. should be on screen vote
 */
static void TDM_AnnounceVote(void) {
    char message[1024];
    static char what[1024];

    message[0] = 0;
    what[0] = 0;

    strcpy(message, vote.initiator->client->pers.netname);
    strcat(message, " started a vote: ");

    if (vote.flags & VOTE_CONFIG) {
        sprintf(what, "config %s", vote.configname);
    } else if (vote.flags & VOTE_WEBCONFIG) {
        sprintf(what, "webconfig %s (", vote.configname);
    }

    if (vote.flags & VOTE_TIMELIMIT) {
        strcat(what, va("timelimit %d", vote.newtimelimit));
    }

    if (vote.flags & VOTE_MAP) {
        if (what[0]) {
            strcat(what, ", ");
        }
        strcat(what, va("map %s", vote.newmap));
    }

    if (vote.flags & VOTE_WEAPONS) {
        int j;

        if (what[0]) {
            strcat(what, ", ");
        }

        strcat(what, va("weapons"));
        for (j = 0; j < sizeof(weaponvotes) / sizeof(weaponvotes[1]); j++) {
            if ((vote.newweaponflags & weaponvotes[j].value)
                    && !((int) g_itemflags->value & weaponvotes[j].value)) {
                strcat(what, va(" -%s", weaponvotes[j].names[1]));
            } else if (!(vote.newweaponflags & weaponvotes[j].value)
                    && ((int) g_itemflags->value & weaponvotes[j].value)) {
                strcat(what, va(" +%s", weaponvotes[j].names[1]));
            }
        }
    }

    //FIXME: should this really be able to be snuck in with all the other flags? :)
    if (vote.flags & VOTE_KICK) {
        if (what[0]) {
            strcat(what, ", ");
        }
        strcat(what, va("kick %s", vote.victim->client->pers.netname));
    }

    if (vote.flags & VOTE_POWERUPS) {
        int j;

        if (what[0]) {
            strcat(what, ", ");
        }

        strcat(what, va("powerups"));
        for (j = 0; j < sizeof(powerupvotes) / sizeof(powerupvotes[1]); j++) {
            if ((vote.newpowerupflags & powerupvotes[j].value)
                    && !((int) g_powerupflags->value & powerupvotes[j].value)) {
                strcat(what, va(" -%s", powerupvotes[j].names[0]));
            } else if (!(vote.newpowerupflags & powerupvotes[j].value)
                    && ((int) g_powerupflags->value & powerupvotes[j].value)) {
                strcat(what, va(" +%s", powerupvotes[j].names[0]));
            }
        }
    }

    if (vote.flags & VOTE_GAMEMODE) {
        if (what[0]) {
            strcat(what, ", ");
        }

        if (vote.gamemode == GAMEMODE_TDM) {
            strcat(what, "mode TDM");
        } else if (vote.gamemode == GAMEMODE_ITDM) {
            strcat(what, "mode ITDM");
        } else if (vote.gamemode == GAMEMODE_1V1) {
            strcat(what, "mode 1v1");
        }
    }

    if (vote.flags & VOTE_TIEMODE) {
        if (what[0]) {
            strcat(what, ", ");
        }

        if (vote.tiemode == 0) {
            strcat(what, "no overtime");
        } else if (vote.tiemode == 1) {
            strcat(what, "overtime enabled");
        } else if (vote.tiemode == 2) {
            strcat(what, "sudden death enabled");
        }
    }

    if (vote.flags & VOTE_SWITCHMODE) {
        if (what[0]) {
            strcat(what, ", ");
        }

        if (vote.switchmode == 0) {
            strcat(what, "normal weapon switch");
        } else if (vote.switchmode == 1) {
            strcat(what, "faster weapon switch");
        } else if (vote.switchmode == 2) {
            strcat(what, "instant weapon switch");
        } else if (vote.switchmode == 3) {
            strcat(what, "insane weapon switch");
        } else if (vote.switchmode == 4) {
            strcat(what, "extreme weapon switch");
        }
    }

    if (vote.flags & VOTE_TELEMODE) {
        if (what[0]) {
            strcat(what, ", ");
        }

        if (vote.telemode == 0) {
            strcat(what, "normal teleporter mode");
        } else if (vote.telemode == 1) {
            strcat(what, "no freeze teleporter mode");
        }
    }

    if (vote.flags & VOTE_OVERTIME) {
        if (what[0]) {
            strcat(what, ", ");
        }

        strcat(what, va("overtime %d", vote.overtimemins));
    }

    if (vote.flags & VOTE_CHAT) {
        if (what[0]) {
            strcat(what, ", ");
        }

        //note, 2 is not votable by clients
        if (vote.newchatmode == 2) {
            strcat(what, "no spectator chat");
        } else if (vote.newchatmode == 1) {
            strcat(what, "no global spectator chat");
        } else {
            strcat(what, "allow all chat");
        }
    }

    if (vote.flags & VOTE_RESTART) {
        strcat(what, "restart the match");
    }

    if (vote.flags & VOTE_ABORT) {
        strcat(what, "abort the match");
    }

    if (vote.flags & VOTE_BUGS) {
        if (what[0]) {
            strcat(what, ", ");
        }

        if (vote.bugs == 0) {
            strcat(what, "all q2 gameplay bugs fixed");
        } else if (vote.bugs == 1) {
            strcat(what, "serious q2 gameplay bugs fixed");
        } else if (vote.bugs == 2) {
            strcat(what, "no q2 gameplay bugs fixed");
        }
    }

    if (vote.flags & (VOTE_1V1_SPAWNMODE | VOTE_TDM_SPAWNMODE)) {
        int spawn_mode;

        if (what[0]) {
            strcat(what, ", ");
        }

        spawn_mode = vote.spawn_mode & ~SPAWN_RANDOM_ON_SMALL_MAPS;

        if (spawn_mode == 0) {
            strcat(what, "respawn avoid closest");
        } else if (spawn_mode == 1) {
            strcat(what, "respawn avoid closest (fixed)");
        } else if (spawn_mode == 2) {
            strcat(what, "respawn random");
        }
    }

    if (vote.flags & (VOTE_WEBCONFIG)) {
        strcat(what, ")");
    }

    if (vote.flags & VOTE_SHUFFLE) {
        if (what[0]) {
            strcat(what, ", ");
        }
        strcat(what, "shuffle team players");
    }

    if (vote.flags & VOTE_ARMOR_TIMER) {
        if (what[0]) {
            strcat(what, ", ");
        }

        if (vote.armor_timer) {
            strcat(what, "enable armor timer");
        } else {
            strcat(what, "disable armor timer");
        }
    }

    if (vote.flags & VOTE_WEAPON_TIMER) {
        if (what[0]) {
            strcat(what, ", ");
        }

        if (vote.weapon_timer) {
            strcat(what, "enable weapon timer");
        } else {
            strcat(what, "disable weapon timer");
        }
    }

    if (vote.flags & VOTE_TIMEOUT_CAPTAIN) {
        if (what[0]) {
            strcat(what, ", ");
        }

        if (vote.timeoutcaptain) {
            strcat(what, "only captains can timeout");
        } else {
            strcat(what, "players can timeout");
        }
    }

    if (vote.flags & VOTE_TIMEOUT_LIMIT) {
        if (what[0]) {
            strcat(what, ", ");
        }

        if (vote.timeoutlimit) {
            strcat(what, va("timeout limit %d", vote.timeoutlimit));
        } else {
            strcat(what, "disable timeout limit");
        }
    }

    if (vote.flags & VOTE_SWAPPLAYERS) {
        if (what[0]) {
            strcat(what, ", ");
        }
        strcat(what, va("swap teams for %s and %s", NAME(vote.swap1), NAME(vote.swap2)));
    }

    vote.vote_string = what;
    gi.bprintf(PRINT_HIGH, "%s%s\n", message, what);
    if (g_vote_attention->value) {
        gi.sound(world, 0, gi.soundindex(g_vote_attention_sound->string), 1,
                ATTN_NONE, 0);
    }
}

/**
 * Reset vote and all players' votes.
 */
void TDM_RemoveVote(void) {
    edict_t *ent;
    edict_t *initiator;

    //only track failed votes for anti-spam
    if (vote.success != VOTE_SUCCESS) {
        initiator = vote.initiator;
    } else {
        initiator = NULL;
    }

    memset(&vote, 0, sizeof(vote));

    vote.last_initiator = initiator;
    vote.last_vote_end_frame = level.framenum;

    FOREACH_CLIENT(ent) {
        if (!ent->inuse) {
            continue;
        }
        ent->client->resp.vote = VOTE_HOLD;
    }

    TDM_UpdateVoteConfigString();
}

/**
 * Vote to change the timelimit.
 */
qboolean TDM_VoteTimeLimit(edict_t *ent) {
    const char *value;
    unsigned limit;

    if (!((int) g_vote_mask->value & VOTE_TIMELIMIT)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for timelimit is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);
    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote %s <mins>\n", gi.argv(0));
        return false;
    }

    limit = strtoul(value, NULL, 10);

    //one day should be sufficient.. :)
    if (limit < 1 || limit > 1440) {
        gi.cprintf(ent, PRINT_HIGH, "Invalid timelimit value.\n");
        return false;
    }

    //check current timelimit
    if (g_match_time->value == limit * 60) {
        gi.cprintf(ent, PRINT_HIGH, "Timelimit is already at %d minute%s.\n",
                limit, limit == 1 ? "" : "s");
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_TIMELIMIT) && limit == vote.newtimelimit) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for that timelimit.\n");
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    vote.flags |= VOTE_TIMELIMIT;
    vote.newtimelimit = limit;

    return true;
}

/**
 * Vote to change the map. Causes an intermission for reasons unknown
 */
qboolean TDM_VoteMap(edict_t *ent) {
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_MAP) && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for map is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        if (tdm_maplist != NULL) {
            TDM_WriteMaplist(ent);
        }

        gi.cprintf(ent, PRINT_HIGH, "Usage: vote map <mapname>\n");
        return false;
    }

    if (!TDM_Checkmap(ent, value)) {
        return false;
    }

    if (!strcmp(level.mapname, value)) {
        gi.cprintf(ent, PRINT_HIGH, "You're already playing on %s!\n", value);
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_MAP) && !strcmp(vote.newmap, value)) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for %s.\n", value);
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    strcpy(vote.newmap, value);
    vote.flags |= VOTE_MAP;

    return true;
}

/**
 * Vote to set which weapons are allowed
 */

qboolean TDM_VoteWeapons(edict_t *ent) {
    char modifier;
    unsigned flags;
    int i, j;
    qboolean found;
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_WEAPONS)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for weapons is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote weapons <+/-><rg,cg,rl,..>\n");
        return false;
    }

    //example weapons string, -ssg -bfg +rl
    //special string "all" sets all, eg -all +rg
    flags = (unsigned) g_itemflags->value;

    for (i = 2; i < gi.argc(); i++) {
        value = gi.argv(i);

        if (!value[0]) {
            break;
        }

        modifier = value[0];
        if (modifier == '+' || modifier == '-') {
            value++;
        } else {
            modifier = '+';
        }

        found = false;

        for (j = 0; j < sizeof(weaponvotes) / sizeof(weaponvotes[0]); j++) {
            if (!Q_stricmp(value, weaponvotes[j].names[0])
                    || !Q_stricmp(value, weaponvotes[j].names[1])) {
                if (modifier == '-') {
                    flags |= weaponvotes[j].value;
                } else if (modifier == '+') {
                    flags &= ~weaponvotes[j].value;
                }

                found = true;
                break;
            }
        }

        if (!found) {
            if (!Q_stricmp(value, "all")) {
                if (modifier == '-') {
                    flags = 0xFFFFFFFFU;
                } else {
                    flags = 0;
                }
            } else {
                gi.cprintf(ent, PRINT_HIGH, "Unknown weapon '%s'\n", value);
                return false;
            }
        }
    }

    if ((flags & WEAPON_SHOTGUN) && (flags & WEAPON_SSHOTGUN)) {
        flags |= AMMO_SHELLS;
    } else {
        flags &= ~AMMO_SHELLS;
    }

    if ((flags & WEAPON_MACHINEGUN) && (flags & WEAPON_CHAINGUN)) {
        flags |= AMMO_BULLETS;
    } else {
        flags &= ~AMMO_BULLETS;
    }

    if ((flags & WEAPON_GRENADES) && (flags & WEAPON_GRENADELAUNCHER)) {
        flags |= AMMO_GRENADES;
    } else {
        flags &= ~AMMO_GRENADES;
    }

    if (flags & WEAPON_ROCKETLAUNCHER) {
        flags |= AMMO_ROCKETS;
    } else {
        flags &= ~AMMO_ROCKETS;
    }

    if (flags & WEAPON_RAILGUN) {
        flags |= AMMO_SLUGS;
    } else {
        flags &= ~AMMO_SLUGS;
    }

    if ((flags & WEAPON_BFG10K) && (flags & WEAPON_HYPERBLASTER)
            && ((unsigned) g_powerupflags->value & POWERUP_POWERSCREEN)
            && ((unsigned) g_powerupflags->value & POWERUP_POWERSHIELD)) {
        flags |= AMMO_CELLS;
    } else {
        flags &= ~AMMO_CELLS;
    }

    if (flags == (unsigned) g_itemflags->value) {
        gi.cprintf(ent, PRINT_HIGH, "That weapon config is already set!\n");
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_WEAPONS) && flags == vote.newweaponflags) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for that weapon config.\n");
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    vote.newweaponflags = flags;
    vote.flags |= VOTE_WEAPONS;

    return true;
}

/**
 * Vote to kick someone from the server.
 */
qboolean TDM_VoteKick(edict_t *ent) {
    edict_t *victim;
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_KICK) && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for player kick is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote kick <name/id>\n");
        TDM_PrintPlayers(ent);
        return false;
    }

    if (LookupPlayer(gi.argv(2), &victim, ent)) {
        if (victim->client->pers.admin) {
            gi.cprintf(ent, PRINT_HIGH, "You can't kick an admin!\n");
            return false;
        }

        if (victim == ent) {
            gi.cprintf(ent, PRINT_HIGH, "You can't kick yourself!\n");
            return false;
        }

        if (vote.active) {
            if ((vote.flags & VOTE_KICK) && victim == vote.victim) {
                gi.cprintf(ent, PRINT_HIGH,
                        "You've already started a vote to kick %s.\n",
                        vote.victim->client->pers.netname);
                return false;
            }

            if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
                return false;
            }

            gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
            TDM_RemoveVote();
        }

        vote.victim = victim;
        vote.flags |= VOTE_KICK;

        return true;
    }

    return false;
}

/**
 * Vote to change the allowed powerups
 */
qboolean TDM_VotePowerups(edict_t *ent) {
    char modifier;
    unsigned flags;
    int i, j;
    qboolean found;
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_POWERUPS)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for powerups is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH,
                "Usage: vote powerups <+/-><quad,invul,ps,..>\n");
        return false;
    }

    flags = (unsigned) g_powerupflags->value;

    //example powerups string, -quad -invul +silencer
    //special string "all" sets all, eg -all +quad

    for (i = 2; i < gi.argc(); i++) {
        value = gi.argv(i);

        if (!value[0]) {
            break;
        }

        // consider 1 as +all and 0 as -all
        if (!Q_stricmp(value, "1")) {
            value = "+all";
        } else if (!Q_stricmp(value, "0")) {
            value = "-all";
        }

        modifier = value[0];
        if (modifier == '+' || modifier == '-') {
            value++;
        } else {
            modifier = '+';
        }

        found = false;

        for (j = 0; j < sizeof(powerupvotes) / sizeof(powerupvotes[0]); j++) {
            if (!Q_stricmp(value, powerupvotes[j].names[0])) {
                if (modifier == '-') {
                    flags |= powerupvotes[j].value;
                } else if (modifier == '+') {
                    flags &= ~powerupvotes[j].value;
                }

                found = true;
                break;
            }
        }

        if (!found) {
            if (!Q_stricmp(value, "all")) {
                if (modifier == '-') {
                    flags = 0xFFFFFFFFU;
                } else {
                    flags = 0;
                }
            } else {
                gi.cprintf(ent, PRINT_HIGH, "Unknown powerup '%s'\n", value);
                return false;
            }
        }
    }

    if ((unsigned) g_powerupflags->value == flags) {
        gi.cprintf(ent, PRINT_HIGH, "That powerup config is already set!\n");
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_POWERUPS) && flags == vote.newpowerupflags) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for that powerup config.\n");
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    vote.newpowerupflags = flags;
    vote.flags |= VOTE_POWERUPS;

    return true;
}

/**
 * Vote to change the game mode. Game mode is overall 'style' of the mod and a
 * change of this will cause a dump of all clients back to spectator mode and
 * menu.
 */
qboolean TDM_VoteGameMode(edict_t *ent) {
    int gamemode;
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_GAMEMODE)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for game mode is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote %s <tdm/itdm/1v1>\n",
                gi.argv(1));
        return false;
    }

    if (!Q_stricmp(value, "tdm")) {
        gamemode = GAMEMODE_TDM;
    } else if (!Q_stricmp(value, "itdm")) {
        gamemode = GAMEMODE_ITDM;
    } else if (!Q_stricmp(value, "1v1") || !Q_stricmp(value, "duel")) {
        gamemode = GAMEMODE_1V1;
    } else {
        gi.cprintf(ent, PRINT_HIGH, "Unknown game mode: %s\n", value);
        return false;
    }

    if ((int) g_gamemode->value == gamemode) {
        gi.cprintf(ent, PRINT_HIGH, "That game mode is already set!\n");
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_GAMEMODE) && vote.gamemode == gamemode) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for that game mode.\n");
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    vote.flags |= VOTE_GAMEMODE;
    vote.gamemode = gamemode;

    return true;
}

/**
 * Vote how ties are decided
 */
qboolean TDM_VoteTieMode(edict_t *ent) {
    int tiemode;
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_TIEMODE)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for tie mode is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH,
                "Usage: vote tiemode <none/ot/sd>\n  none: game ties after timelimit\n  ot: overtime added until a winner\n  sd: sudden death, first frag wins\n");
        return false;
    }

    if (!Q_stricmp(value, "ot") || !Q_stricmp(value, "overtime")) {
        tiemode = 1;
    } else if (!Q_stricmp(value, "sd") || !Q_stricmp(value, "sudden death")) {
        tiemode = 2;
    } else if (!Q_stricmp(value, "none") || !Q_stricmp(value, "tie")
            || !Q_stricmp(value, "normal")) {
        tiemode = 0;
    } else {
        gi.cprintf(ent, PRINT_HIGH, "Unknown mode: %s\n", value);
        return false;
    }

    if (g_tie_mode->value == tiemode) {
        gi.cprintf(ent, PRINT_HIGH, "That tie mode is already set!\n");
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_TIEMODE) && tiemode == vote.tiemode) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for that tie mode.\n");
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    vote.flags |= VOTE_TIEMODE;
    vote.tiemode = tiemode;

    return true;
}

/**
 * Vote how teleporter freezing is handled.
 */
qboolean TDM_VoteTeleMode(edict_t *ent) {
    int telemode;
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_TELEMODE)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for teleporter mode is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH,
                "Usage: vote telemode <normal/nofreeze>\n  normal: teleporters act like regular Q2, you freeze briefly on exit\n  nofreeze: teleporters act like Q3, your velocity is maintained on exit\n");
        return false;
    }

    if (!Q_stricmp(value, "normal") || !Q_stricmp(value, "freeze")
            || !Q_stricmp(value, "q2")) {
        telemode = 0;
    } else if (!Q_stricmp(value, "nofreeze") || !Q_stricmp(value, "q3")) {
        telemode = 1;
    } else {
        gi.cprintf(ent, PRINT_HIGH, "Unknown mode: %s\n", value);
        return false;
    }

    if (g_teleporter_nofreeze->value == telemode) {
        gi.cprintf(ent, PRINT_HIGH, "That teleporter mode is already set!\n");
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_TELEMODE) && telemode == vote.telemode) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for that teleporter mode.\n");
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    vote.flags |= VOTE_TELEMODE;
    vote.telemode = telemode;

    return true;
}

/**
 * Vote how weapon switch is handled.
 */
qboolean TDM_VoteSwitchMode(edict_t *ent) {
    int switchmode;
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_SWITCHMODE)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for weapon switch mode is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH,
                "Usage: vote switchmode <normal/fast/instant/insane/extreme>\n  normal: regular Q2 weapon switch speed\n  fast: weapon dropping animation is skipped\n  instant: weapon dropping / ready animations are skipped\n  insane: all non-firing animations are skipped\n  extreme: same as insane, but allow switch during firing\n");
        return false;
    }

    if (!Q_stricmp(value, "fast") || !Q_stricmp(value, "faster")) {
        switchmode = 1;
    } else if (!Q_stricmp(value, "instant")) {
        switchmode = 2;
    } else if (!Q_stricmp(value, "insane")) {
        switchmode = 3;
    } else if (!Q_stricmp(value, "extreme")) {
        switchmode = 4;
    } else if (!Q_stricmp(value, "normal") || !Q_stricmp(value, "slow")
            || !Q_stricmp(value, "default") || !Q_stricmp(value, "q2")) {
        switchmode = 0;
    } else {
        gi.cprintf(ent, PRINT_HIGH, "Unknown switch mode: %s\n", value);
        return false;
    }

    if (g_fast_weap_switch->value == switchmode) {
        gi.cprintf(ent, PRINT_HIGH,
                "That weapon switch mode is already set!\n");
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_SWITCHMODE) && switchmode == vote.switchmode) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for that weapon switch mode.\n");
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    vote.switchmode = switchmode;
    vote.flags |= VOTE_SWITCHMODE;

    return true;
}

/**
 * Vote how many minutes overtime mode adds
 */
qboolean TDM_VoteOverTimeLimit(edict_t *ent) {
    unsigned limit;
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_OVERTIME)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for overtime is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);
    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote %s <mins>\n", gi.argv(1));
        return false;
    }

    limit = atoi(value);
    if (limit < 1 || limit > 1440) {
        gi.cprintf(ent, PRINT_HIGH, "Invalid value.\n");
        return false;
    }

    //check current timelimit
    if (g_overtime->value == limit * 60) {
        gi.cprintf(ent, PRINT_HIGH, "Overtime is already at %d minute%s.\n",
                limit, limit == 1 ? "" : "s");
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_OVERTIME) && limit == vote.overtimemins) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for that overtime limit.\n");
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    vote.flags |= VOTE_OVERTIME;
    vote.overtimemins = limit;

    return true;
}

/**
 * Read available configs
 */
void TDM_CreateConfiglist(void) {
    int i, j = 0;
    int len;
    int entries_num = 100;
    cvar_t *gamedir;
    qboolean valid;
    char path[MAX_QPATH + 1];
    const char *filename;
    const char *configname;

    if (tdm_configlist) {
        gi.TagFree(tdm_configlist);
        tdm_configlist = NULL;
    }

    tdm_configlist = gi.TagMalloc(sizeof(char*) * entries_num, TAG_GAME);

    gamedir = gi.cvar("gamedir", NULL, 0);

    snprintf(path, sizeof(path) - 1, "./%s/configs/*.cfg", gamedir->string);
    path[sizeof(path) - 1] = '\0';

    // Sys_FindNext must run on every iteration, including skipped files
    for (filename = Sys_FindFirst(path); filename;
            filename = Sys_FindNext()) {
        valid = true;

        configname = strrchr(filename, '/');
        if (!configname) {
            configname = filename;
        } else {
            configname++;
        }

        len = strlen(configname);

        if (len < 4 || Q_stricmp(configname + len - 4, ".cfg")) {
            continue;
        }

        for (i = 0; i < len; i++) {
            if (!isalnum((unsigned char) configname[i]) && configname[i] != '_'
                    && configname[i] != '-' && configname[i] != '.') {
                valid = false;
                break;
            }
        }

        if (!valid) {
            continue;
        }

        tdm_configlist[j] = gi.TagMalloc(strlen(configname) + 1, TAG_GAME);
        strcpy(tdm_configlist[j], configname);
        j++;

        // realloc
        if (j % entries_num == 0) {
            char **tmp;

            tmp = gi.TagMalloc(sizeof(char*) * (j + entries_num), TAG_GAME);
            memcpy(tmp, tdm_configlist, j * sizeof(char*));

            gi.TagFree(tdm_configlist);
            tdm_configlist = tmp;
        }
    }

    // close before return
    Sys_FindClose();

    // no valid configs, no config list!
    if (j == 0) {
        gi.TagFree(tdm_configlist);
        tdm_configlist = NULL;
    } else {
        tdm_configlist[j] = NULL;

        //now generate static string
        tdm_configlist_string[0] = '\0';
        j = 0;

        for (i = 0; tdm_configlist[i] != NULL; i++) {
            if (strlen(tdm_configlist[i]) + j
                    >= sizeof(tdm_configlist_string) - 16) {
                strcat(tdm_configlist_string, "  ...\n");
                return;
            }
            sprintf(tdm_configlist_string + j, "  %s\n", tdm_configlist[i]);
            j = strlen(tdm_configlist_string);
        }
    }
}

/**
 * Vote a config file. A config file is essentially a set of votables set to
 * certain values that all get applied at once.
 */
qboolean TDM_VoteConfig(edict_t *ent) {
    char *value;
    char path[MAX_QPATH];
    char configname[MAX_QPATH];
    size_t len;
    size_t i;
    FILE *confFile;

    // FIXME: remove this?
    if (!g_allow_vote_config->value) {
        gi.cprintf(ent, PRINT_HIGH, "Voting config is disabled.\n");
        return false;
    }

    if (!((int) g_vote_mask->value & VOTE_CONFIG) && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for config is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);
    if (!value[0]) {
        if (tdm_configlist) {
            gi.cprintf(ent, PRINT_HIGH, "Available configs:\n"
                    "------------------\n"
                    "%s\n"
                    "Usage: vote config <configname>\n", tdm_configlist_string);
        } else {
            gi.cprintf(ent, PRINT_HIGH, "No configs are available.\n");
        }

        return false;
    }

    len = strlen(value);

    if (len >= MAX_QPATH - 16) {
        gi.cprintf(ent, PRINT_HIGH, "Invalid config name.\n");
        return false;
    }

    //strip .cfg before sanitizing
    if (!Q_stricmp(value + len - 4, ".cfg")) {
        len -= 4;
        *(value + len) = '\0';
    }

    for (i = 0; i < len; i++) {
        if (!isalnum(value[i]) && value[i] != '_' && value[i] != '-') {
            gi.cprintf(ent, PRINT_HIGH, "Invalid config name.\n");
            return false;
        }
    }

    Com_sprintf(configname, sizeof(configname), "%s.cfg", value);

    Com_sprintf(path, sizeof(path), "./%s/configs/%s", game.gamedir,
            configname);

    confFile = fopen(path, "rb");
    if (!confFile) {
        gi.cprintf(ent, PRINT_HIGH, "Config '%s' not found on server.\n",
                configname);
        return false;
    }

    fclose(confFile);

    strcpy(vote.configname, configname);
    vote.flags |= VOTE_CONFIG;

    return true;
}

/**
 * Start a web config download. Web configs are configs stored on opentdm.org
 * that are downloaded via libcurl, allowing a single player / tournament
 * config to be used by every OpenTDM server.
 */
qboolean TDM_VoteWebConfig(edict_t *ent) {
    const char *value;
    size_t len;
    size_t i;
    tdm_config_t *t, *last;
    unsigned current_time;

    if (!((int) g_vote_mask->value & VOTE_WEBCONFIG)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for web config is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote webconfig <configname>\n");
        return false;
    }

    len = strlen(value);

    if (len >= MAX_QPATH - 16) {
        gi.cprintf(ent, PRINT_HIGH, "Invalid config name.\n");
        return false;
    }

    for (i = 0; i < len; i++) {
        if (!isalnum(value[i]) && value[i] != '_' && value[i] != '-') {
            gi.cprintf(ent, PRINT_HIGH, "Invalid config name.\n");
            return false;
        }
    }

    //check config cache
    t = last = &tdm_configs;

    current_time = time(NULL);

    while (t->next) {
        t = t->next;

        //found it!
        if (!Q_stricmp(t->name, value)) {
            //check freshness (6 hours max)
            if (current_time - t->last_downloaded > (3600 * 6)) {
                //too old, have to redownload
                last->next = t->next;
                gi.TagFree(t);
                t = last;
            } else {
                //it's fresh, use it immediately
                vote = t->settings;

                strcpy(vote.configname, t->name);
                vote.flags |= VOTE_WEBCONFIG;

                return true;
            }
        }

        last = t;
    }

    //prevent new player from overwriting old request
    if (tdm_vote_download.inuse) {
        gi.cprintf(ent, PRINT_HIGH,
                "Another config download is pending, please try again later.\n");
        return false;
    }

    Com_sprintf(tdm_vote_download.path, sizeof(tdm_vote_download.path),
            "%s.cfg", value);
    tdm_vote_download.initiator = ent;
    tdm_vote_download.type = DL_CONFIG;
    Q_strncpy(tdm_vote_download.name, value,
            sizeof(tdm_vote_download.name) - 1);
    tdm_vote_download.onFinish = TDM_ConfigDownloaded;
    tdm_vote_download.inuse = true;
    tdm_vote_download.unique_id = ent->client->pers.uniqueid;

    if (HTTP_QueueDownload(&tdm_vote_download)) {
        gi.cprintf(ent, PRINT_HIGH,
                "Fetching web config '%s', please wait...\n", value);
    } else {
        // not queued, onFinish will never run to release the handle
        tdm_vote_download.inuse = false;
    }

    // we never legitimately start a vote yet, it's handled when the config is
    // actually downloaded
    return false;
}

/**
 * A web config finished downloading. Be very careful here as the game or
 * player state may have changed between when the config was requested and when
 * we get called! Note, the download core checks if the player disconnected, so
 * we don't need to worry about things like that - only game state.
 */
void TDM_VoteWebConfigResult(edict_t *ent, int code, tdm_config_t *config) {
    //client disconnected
    if (!ent) {
        return;
    }

    if (code == 404) {
        gi.cprintf(ent, PRINT_HIGH,
                "Web config '%s' was not found. Visit opentdm.org for more information on web configs.\n",
                tdm_vote_download.name);
        return;
    } else if (code == 600) {
        gi.cprintf(ent, PRINT_HIGH,
                "Unable to parse the config file. It may be corrupt.\n");
        return;
    }

    if (!config) {
        gi.cprintf(ent, PRINT_HIGH,
                "The OpenTDM web config service is unavailable at the moment.\n");
        return;
    }

    if (tdm_match_status != MM_WARMUP) {
        gi.cprintf(ent, PRINT_HIGH,
                "Web config '%s' was found, but it is too late to propose settings now.\n",
                tdm_vote_download.name);
        return;
    }

    if (!ent->client->pers.team && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Web config '%s' was found, but you are no longer on a team!\n",
                tdm_vote_download.name);
        return;
    }

    if (vote.active) {
        gi.cprintf(ent, PRINT_HIGH,
                "Web config '%s' was found, but another vote has already started.\n",
                tdm_vote_download.name);
        return;
    }

    vote = config->settings;

    strcpy(vote.configname, config->name);
    vote.flags |= VOTE_WEBCONFIG;

    TDM_SetupVote(ent);
    TDM_AnnounceVote();
    TDM_CheckVote();
}

/**
 * Vote how chat is allowed.
 */
qboolean TDM_VoteChat(edict_t *ent) {
    int chatmode;
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_CHAT) && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for chat mode is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote chat <all/players>\n");
        return false;
    }

    if (!Q_stricmp(value, "players") || !Q_stricmp(value, "team")
            || !Q_stricmp(value, "nospec") || !Q_stricmp(value, "whisper")
            || !Q_stricmp(value, "1")) {
        chatmode = 1;
    } else if (!Q_stricmp(value, "all") || !Q_stricmp(value, "everyone")
            || !Q_stricmp(value, "speak") || !Q_stricmp(value, "0")) {
        chatmode = 0;
    } else {
        gi.cprintf(ent, PRINT_HIGH, "Unknown chat mode: %s\n", value);
        return false;
    }

    if (g_chat_mode->value == chatmode) {
        gi.cprintf(ent, PRINT_HIGH, "That chat mode is already set!\n");
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_CHAT) && chatmode == vote.newchatmode) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for that chat mode.\n");
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    vote.newchatmode = chatmode;
    vote.flags |= VOTE_CHAT;

    return true;
}

/**
 * Vote to restart the match
 */
qboolean TDM_VoteRestart(edict_t *ent) {
    if (!((int) g_vote_mask->value & VOTE_RESTART)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for match restart is not allowed on this server.\n");
        return false;
    }

    if (tdm_match_status < MM_PLAYING || tdm_match_status >= MM_SCOREBOARD) {
        gi.cprintf(ent, PRINT_HIGH, "No match to restart!\n");
        return false;
    }

    if (!ent->client->pers.team && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Only players in the match can vote for a restart.\n");
        return false;
    }

    if (tdm_match_status == MM_TIMEOUT && TDM_Is1V1()
            && level.tdm_timeout_caller && !level.tdm_timeout_caller->client) {
        gi.cprintf(ent, PRINT_HIGH,
                "You can't restart a 1v1 match without your opponent present. If you don't wish to wait, type \"win\" in the console to force the match to end.\n");
        return false;
    }

    vote.flags |= VOTE_RESTART;

    return true;
}

/**
 * Vote to abort the match
 */
qboolean TDM_VoteAbort(edict_t *ent) {
    if (!((int) g_vote_mask->value & VOTE_ABORT) && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for match abort is not allowed on this server.\n");
        return false;
    }

    if (tdm_match_status < MM_PLAYING || tdm_match_status >= MM_SCOREBOARD) {
        gi.cprintf(ent, PRINT_HIGH, "No match to abort!\n");
        return false;
    }

    if (!ent->client->pers.team && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Only players in the match can vote for an abort.\n");
        return false;
    }

    vote.flags |= VOTE_ABORT;

    return true;
}

/**
 * Vote to change g_bugs settings
 */
qboolean TDM_VoteBugs(edict_t *ent) {
    int bugs;
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_BUGS) && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for gameplay bugs is not allowed on this server.\n");
        return false;
    }

    value = gi.argv(2);
    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote %s <0/1/2>\n", gi.argv(1));
        return false;
    }

    if (!Q_stricmp(value, "0")) {
        bugs = 0;
    } else if (!Q_stricmp(value, "1")) {
        bugs = 1;
    } else if (!Q_stricmp(value, "2")) {
        bugs = 2;
    } else {
        gi.cprintf(ent, PRINT_HIGH, "Unknown gameplay bugs settings: %s\n",
                value);
        return false;
    }

    if ((int) g_bugs->value == bugs) {
        gi.cprintf(ent, PRINT_HIGH,
                "That gameplay bugs settings is already set!\n");
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_BUGS) && vote.bugs == bugs) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for that gameplay bugs settings.\n");
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    vote.flags |= VOTE_BUGS;
    vote.bugs = bugs;

    return true;
}

/**
 * Vote yes or no
 */
void TDM_Vote_X(edict_t *ent, player_vote_t x, const char *whatisit) {
    if (!vote.active) {
        gi.cprintf(ent, PRINT_HIGH, "No vote in progress.\n");
        return;
    }

    if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
        return;
    }

    if (ent->client->resp.vote == VOTE_HOLD) {
        ent->client->resp.vote = x;
        gi.bprintf(PRINT_HIGH, "%s voted %s.\n", ent->client->pers.netname,
                whatisit);
    } else if (ent->client->resp.vote == x) {
        gi.cprintf(ent, PRINT_HIGH, "You have already voted %s.\n", whatisit);
    } else if (ent->client->resp.vote != x) {
        ent->client->resp.vote = x;
        gi.bprintf(PRINT_HIGH, "%s changed his vote to %s.\n",
                ent->client->pers.netname, whatisit);
    }
}

/**
 * A player started a vote, set up common vote stuff
 */
void TDM_SetupVote(edict_t *ent) {
    vote.initiator = ent;
    vote.end_frame = level.framenum + SECS_TO_FRAMES(g_vote_time->value);
    vote.active = true;
    ent->client->resp.vote = VOTE_YES;
}

/**
 * Randomize (shuffle) team players
 */
qboolean TDM_VoteShuffle(edict_t *ent) {
    if (!((int) g_vote_mask->value & VOTE_SHUFFLE)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for player shuffling is not allowed on this server.\n");
        return false;
    }

    if (tdm_match_status != MM_WARMUP) {
        gi.cprintf(ent, PRINT_HIGH,
                "You can't shuffle players while a match is in progress\n");
        return false;
    }

    if (!ent->client->pers.team && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Only team players can vote for a shuffle.\n");
        return false;
    }
    vote.flags |= VOTE_SHUFFLE;
    return true;
}

/**
 *
 */
qboolean TDM_VoteArmorTimer(edict_t *ent) {
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_ARMOR_TIMER)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting armor timer is not allowed in server config\n");
        return false;
    }

    value = gi.argv(2);
    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote %s <0/1>\n", gi.argv(1));
        return false;
    }

    if (!Q_stricmp(value, "1") || !Q_stricmp(value, "yes")) {
        vote.armor_timer = 1;
    } else {
        vote.armor_timer = 0;
    }

    vote.flags |= VOTE_ARMOR_TIMER;
    return true;
}

/**
 *
 */
qboolean TDM_VoteWeaponTimer(edict_t *ent) {
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_WEAPON_TIMER)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting weapon timer is not allowed in server config\n");
        return false;
    }

    value = gi.argv(2);
    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote %s <0/1>\n", gi.argv(1));
        return false;
    }

    if (!Q_stricmp(value, "1") || !Q_stricmp(value, "yes")) {
        vote.weapon_timer = 1;
    } else {
        vote.weapon_timer = 0;
    }

    vote.flags |= VOTE_WEAPON_TIMER;
    return true;
}

/**
 *
 */
qboolean TDM_VoteTimeoutCaptain(edict_t *ent) {
    const char *value;

    if (!((int) g_vote_mask->value & VOTE_TIMEOUT_CAPTAIN)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting timeout behavior is not allowed in server config\n");
        return false;
    }

    value = gi.argv(2);
    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH,
                "Usage: vote %s <0/1>\n  (0=everyone allowed, 1=captains only)\n",
                gi.argv(1));
        return false;
    }

    if (!Q_stricmp(value, "1") || !Q_stricmp(value, "yes")) {
        vote.timeoutcaptain = 1;
    } else {
        vote.timeoutcaptain = 0;
    }

    vote.flags |= VOTE_TIMEOUT_CAPTAIN;
    return true;
}

/**
 *
 */
qboolean TDM_VoteTimeoutLimit(edict_t *ent) {
    const char *value;
    int intvalue;

    if (!((int) g_vote_mask->value & VOTE_TIMEOUT_LIMIT)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting timeout limits is not allowed in the server config\n");
        return false;
    }

    value = gi.argv(2);

    if (!value[0]) {
        gi.cprintf(ent, PRINT_HIGH, "Usage: vote %s <0..9>\n", gi.argv(1));
        return false;
    }

    intvalue = atoi(value);

    if (intvalue < 0 || intvalue > 100) {
        gi.cprintf(ent, PRINT_HIGH, "Sane values please, 0-100...\n");
        return false;
    }

    vote.timeoutlimit = intvalue;
    vote.flags |= VOTE_TIMEOUT_LIMIT;

    return true;
}

/**
 * Vote command handler. Create new vote.
 */
void TDM_Vote_f(edict_t *ent) {
    const char *cmd;
    qboolean started_new_vote;

    if ((!Q_stricmp(gi.argv(0), "yes") || !Q_stricmp(gi.argv(0), "no"))
            && (!vote.active
                    || (!ent->client->pers.team && !ent->client->pers.admin))) {
        Cmd_Say_f(ent, false, true);
        return;
    }

    if (!Q_stricmp(gi.argv(0), "yes") || !Q_stricmp(gi.argv(0), "no")) {
        cmd = gi.argv(0);
    } else {
        if (gi.argc() < 2) {
            if (vote.active) {
                gi.cprintf(ent, PRINT_HIGH, "Vote options: %s.\n",
                        vote.vote_string);
                return;
            }

            gi.cprintf(ent, PRINT_HIGH, "Usage: vote <setting> <value>\n"
                    " Options:\n"
                    "  timelimit <minutes>\n"
                    "  map <mapname>\n"
                    "  kick <player/id>\n"
                    "  powerups <powerupmods> (eg: +invul, -quad)\n"
                    "  weapons <weaponmods> (eg: +all -bfg)\n"
                    "  gamemode <tdm/1v1/itdm>\n"
                    "  tiemode <none/ot/sd>\n"
                    "  telemode <normal/nofreeze>\n"
                    "  switchmode <normal/fast/faster/insane/extreme>\n"
                    "  overtime <minutes>\n"
                    "  config <configname>\n"
                    "  webconfig <configname>\n"
                    "  chat <all/players>\n"
                    "  restart\n"
                    "  bugs <0/1/2>\n"
                    "  shuffle (can also use \"randomize\" or \"mix\")\n"
                    "  armortimer <0/1>\n"
                    "  weapontimer <0/1>\n"
                    "  timeoutlimit <integer> (per player; 0 == unlimited)\n"
                    "  timeoutcaptain <0/1>\n"
                    "  smartmap [#] (# is players per team, optional)\n"
                    "  swap <player1_ID> <player2_ID> (use \"players\" cmd to see IDs)\n");
            return;
        }

        cmd = gi.argv(1);
    }

    // allow the initiator (or admin) to cancel the vote
    if (vote.active && !Q_stricmp(cmd, "cancel")) {
        if (ent == vote.initiator || ent->client->pers.admin) {
            gi.bprintf(PRINT_HIGH, "%s cancelled the vote\n",
                    ent->client->pers.netname);
            TDM_RemoveVote();
        } else {
            gi.cprintf(ent, PRINT_HIGH,
                    "Only %s or an admin can cancel the current vote\n",
                    vote.initiator->client->pers.netname);
        }
        return;
    }

    //global 'disallow voting' check
    if (!(int) g_vote_mask->value && !ent->client->pers.admin
            && Q_stricmp(cmd, "yes") && Q_stricmp(cmd, "no")) {
        gi.cprintf(ent, PRINT_HIGH,
                "Proposing new settings is not allowed on this server.\n");
        return;
    }

    //allow some commands mid-game
    if (tdm_match_status != MM_WARMUP) {
        if (!Q_stricmp(cmd, "timelimit") || !Q_stricmp(cmd, "tl")
                || !Q_stricmp(cmd, "restart") || !Q_stricmp(cmd, "yes")
                || !Q_stricmp(cmd, "no") || !Q_stricmp(cmd, "kick")
                || !Q_stricmp(cmd, "abort")) {
            if (!(tdm_match_status >= MM_PLAYING
                    && tdm_match_status < MM_SCOREBOARD)) {
                gi.cprintf(ent, PRINT_HIGH,
                        "You can only vote for a timelimit change or restart during a match.\n");
                return;
            }
        } else {
            gi.cprintf(ent, PRINT_HIGH,
                    "You can only propose new settings during warmup.\n");
            return;
        }
    }

    if (!ent->client->pers.team && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "You must be on a team to vote or propose new settings.\n");
        return;
    }

    //if initiator wants to change vote reset the vote and start again
    if (vote.active && vote.initiator != ent && Q_stricmp(cmd, "yes")
            && Q_stricmp(cmd, "no")) {
        gi.cprintf(ent, PRINT_HIGH, "Another vote is already in progress.\n");
        return;
    }

    if (!ent->client->pers.admin
            && ent
                    == vote.last_initiator&& level.framenum - vote.last_vote_end_frame < SECS_TO_FRAMES(10)) {
        gi.cprintf(ent, PRINT_HIGH,
                "You must wait a short time before proposing another vote.\n");
        return;
    }

    started_new_vote = false;

    if (!Q_stricmp(cmd, "timelimit") || !Q_stricmp(cmd, "tl")) {
        started_new_vote = TDM_VoteTimeLimit(ent);
    } else if (!Q_stricmp(cmd, "map")) {
        started_new_vote = TDM_VoteMap(ent);
    } else if (!Q_stricmp(cmd, "weapons")) {
        started_new_vote = TDM_VoteWeapons(ent);
    } else if (!Q_stricmp(cmd, "kick")) {
        started_new_vote = TDM_VoteKick(ent);
    } else if (!Q_stricmp(cmd, "powerups")) {
        started_new_vote = TDM_VotePowerups(ent);
    } else if (!Q_stricmp(cmd, "gamemode") || !Q_stricmp(cmd, "mode")) {
        started_new_vote = TDM_VoteGameMode(ent);
    } else if (!Q_stricmp(cmd, "tiemode")) {
        started_new_vote = TDM_VoteTieMode(ent);
    } else if (!Q_stricmp(cmd, "telemode")) {
        started_new_vote = TDM_VoteTeleMode(ent);
    } else if (!Q_stricmp(cmd, "switchmode")) {
        started_new_vote = TDM_VoteSwitchMode(ent);
    } else if (!Q_stricmp(cmd, "overtime") || !Q_stricmp(cmd, "ot")) {
        started_new_vote = TDM_VoteOverTimeLimit(ent);
    } else if (!Q_stricmp(cmd, "config")) {
        started_new_vote = TDM_VoteConfig(ent);
    } else if (!Q_stricmp(cmd, "webconfig")) {
        started_new_vote = TDM_VoteWebConfig(ent);
    } else if (!Q_stricmp(cmd, "chat")) {
        started_new_vote = TDM_VoteChat(ent);
    } else if (!Q_stricmp(cmd, "restart")) {
        started_new_vote = TDM_VoteRestart(ent);
    } else if (!Q_stricmp(cmd, "abort")) {
        started_new_vote = TDM_VoteAbort(ent);
    } else if (!Q_stricmp(cmd, "bugs")) {
        started_new_vote = TDM_VoteBugs(ent);
    } else if (!Q_stricmp(cmd, "shuffle") || !Q_stricmp(cmd, "randomize") || !Q_stricmp(cmd, "mix")) {
        started_new_vote = TDM_VoteShuffle(ent);
    } else if (!Q_stricmp(cmd, "armortimer")) {
        started_new_vote = TDM_VoteArmorTimer(ent);
    } else if (!Q_stricmp(cmd, "weapontimer")) {
        started_new_vote = TDM_VoteWeaponTimer(ent);
    } else if (!Q_stricmp(cmd, "timeoutlimit")) {
        started_new_vote = TDM_VoteTimeoutLimit(ent);
    } else if (!Q_stricmp(cmd, "timeoutcaptain")) {
        started_new_vote = TDM_VoteTimeoutCaptain(ent);
    } else if (!Q_stricmp(cmd, "smartmap")) {
        started_new_vote = TDM_VoteSmartMap(ent);
    } else if (!Q_stricmp(cmd, "swap")) {
        started_new_vote = TDM_VoteSwapPlayers(ent);
    } else if (!Q_stricmp(cmd, "yes")) {
        TDM_Vote_X(ent, VOTE_YES, "YES");
    } else if (!Q_stricmp(cmd, "no")) {
        TDM_Vote_X(ent, VOTE_NO, "NO");
    } else {
        gi.cprintf(ent, PRINT_HIGH, "Unknown vote action '%s'\n", cmd);
        return;
    }
    if (started_new_vote) {
        TDM_SetupVote(ent);
        TDM_AnnounceVote();
    }
    TDM_CheckVote();
}

/**
 * Check vote for success or failure
 */
void TDM_CheckVote(void) {
    int vote_hold = 0;
    int vote_yes = 0;
    int vote_no = 0;
    edict_t *ent;

    //vote is already applying, we're getting called mid-apply so fail
    if (vote.applying) {
        return;
    }

    if ((vote.flags & VOTE_KICK) && !vote.victim->inuse) {
        gi.bprintf(PRINT_HIGH, "Vote canceled.\n");
        TDM_RemoveVote();
        return;
    }

    FOREACH_CLIENT(ent) {
        if (!ent->inuse) {
            continue;
        }

        if (!ent->client->pers.team && !ent->client->pers.admin) {
            continue;
        }

        if (ent->client->resp.vote == VOTE_YES) {
            vote_yes++;
            if (ent->client->pers.admin && g_admin_vote_decide->value) {
                vote_no = vote_hold = 0;
                break;
            }
        } else if (ent->client->resp.vote == VOTE_NO) {
            vote_no++;
            if (ent->client->pers.admin && g_admin_vote_decide->value) {
                vote_yes = vote_hold = 0;
                break;
            }
        } else if (ent->client->resp.vote == VOTE_HOLD) {
            vote_hold++;
        }
    }

    if (vote_yes > vote_hold + vote_no) {
        vote.success = VOTE_SUCCESS;
    } else if (vote_no > vote_hold + vote_yes) {
        vote.success = VOTE_NOT_SUCCESS;
    } else {
        vote.success = VOTE_NOT_ENOUGH_VOTES;
    }

    if (vote.success == VOTE_SUCCESS) {
        gi.bprintf(PRINT_HIGH, "Vote passed!\n");
        TDM_ApplyVote();
        TDM_RemoveVote();
    } else if (vote.success == VOTE_NOT_SUCCESS) {
        gi.bprintf(PRINT_HIGH, "Vote failed.\n");
        TDM_RemoveVote();
    }
}

/**
 * Call vote from vote menu
 */
void TDM_VoteMenuApply(edict_t *ent) {
    qboolean newvote = false;
    int overtime;

    if (vote.active) {
        gi.cprintf(ent, PRINT_HIGH, "Another vote is already in progress.\n");
        return;
    }

    //global 'disallow voting' check
    if (!(int) g_vote_mask->value) {
        gi.cprintf(ent, PRINT_HIGH,
                "Proposing new settings is not allowed on this server.\n");
        return;
    }

    if (!ent->client->pers.team && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH, "Spectators cannot vote.\n");
        return;
    }

    if (tdm_match_status != MM_PLAYING && tdm_match_status != MM_WARMUP) {
        gi.cprintf(ent, PRINT_HIGH,
                "You can propose new settings only during warmup.\n");
        return;
    }

    if (ent->client->pers.votemenu_values.timelimit
            != ((unsigned) g_match_time->value / 60)) {
        vote.newtimelimit = ent->client->pers.votemenu_values.timelimit;
        vote.flags |= VOTE_TIMELIMIT;
        newvote = true;
    }

    // things above this can be voted during the match
    if (tdm_match_status != MM_WARMUP) {
        goto done;
    }

    if (ent->client->pers.votemenu_values.map[0] != '\0'
            && ent->client->pers.votemenu_values.map[0] != '-'
            && strcmp(ent->client->pers.votemenu_values.map, level.mapname)) {
        strcpy(vote.newmap, ent->client->pers.votemenu_values.map);
        vote.flags |= VOTE_MAP;
        newvote = true;
    }

    if ((ent->client->pers.votemenu_values.bfg
            && ((int) g_itemflags->value & WEAPON_BFG10K))
            || (!ent->client->pers.votemenu_values.bfg
                    && (~(int) g_itemflags->value & WEAPON_BFG10K))) {
        vote.newweaponflags = (int) g_itemflags->value;

        if (ent->client->pers.votemenu_values.bfg) {
            vote.newweaponflags &= ~WEAPON_BFG10K;
        } else {
            vote.newweaponflags |= WEAPON_BFG10K;
        }

        vote.flags |= VOTE_WEAPONS;
        newvote = true;
    }

    if ((ent->client->pers.votemenu_values.powerups
            && (int) g_powerupflags->value != 0)
            || (!ent->client->pers.votemenu_values.powerups
                    && !(int) g_powerupflags->value)) {
        if (ent->client->pers.votemenu_values.powerups) {
            vote.newpowerupflags = 0;
        } else {
            vote.newpowerupflags = 0xFFFFFFFFU;
        }

        vote.flags |= VOTE_POWERUPS;
        newvote = true;
    }

    if (ent->client->pers.votemenu_values.chat
            != (unsigned) g_chat_mode->value) {
        vote.newchatmode = ent->client->pers.votemenu_values.chat;
        vote.flags |= VOTE_CHAT;
        newvote = true;
    }

    if (ent->client->pers.votemenu_values.bugs != (unsigned) g_bugs->value) {
        vote.bugs = ent->client->pers.votemenu_values.bugs;
        vote.flags |= VOTE_BUGS;
        newvote = true;
    }

    if (ent->client->pers.votemenu_values.gamemode
            != (unsigned) g_gamemode->value) {
        vote.gamemode = ent->client->pers.votemenu_values.gamemode;
        vote.flags |= VOTE_GAMEMODE;
        newvote = true;
    }

    if (g_tie_mode->value == 1) {
        overtime = ((int) g_overtime->value / 60);
    } else if (g_tie_mode->value == 2) {
        overtime = -1;
    } else {
        overtime = 0;
    }

    if (ent->client->pers.votemenu_values.overtime != overtime) {
        if (ent->client->pers.votemenu_values.overtime == -1) {
            vote.tiemode = 2;
            vote.flags |= VOTE_TIEMODE;
            newvote = true;
        } else if (ent->client->pers.votemenu_values.overtime == 0) {
            vote.tiemode = 0;
            vote.flags |= VOTE_TIEMODE;
            newvote = true;
        } else if (ent->client->pers.votemenu_values.overtime > 0) {
            if (g_tie_mode->value != 1) {
                vote.tiemode = 1;
                vote.flags |= VOTE_TIEMODE;
            }
            vote.overtimemins = ent->client->pers.votemenu_values.overtime;
            vote.flags |= VOTE_OVERTIME;
            newvote = true;
        }
    }

    // let this be in the end so we can check if it's the only vote option
    if (ent->client->pers.votemenu_values.config[0]
            && ent->client->pers.votemenu_values.config[0] != '-') {
        if (newvote) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You cannot propose vote config with other options.\n");
        } else {
            strcpy(vote.configname, ent->client->pers.votemenu_values.config);
            vote.flags |= VOTE_CONFIG;
            newvote = true;
        }
    }

    if (ent->client->pers.votemenu_values.kick != NULL) {
        if (newvote) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You cannot propose vote kick with other options.\n");
        } else {
            vote.victim = ent->client->pers.votemenu_values.kick;
            vote.flags |= VOTE_KICK;
            newvote = true;
        }
    }

    done: PMenu_Close(ent);

    if (newvote) {
        TDM_SetupVote(ent);
        TDM_AnnounceVote();
        TDM_CheckVote();
    }
}

/**
 * Parse a votable config
 */
qboolean TDM_ParseVoteConfigLine(char *line, int line_number, void *param) {
    tdm_config_t *c;
    char *p, *variable;

    c = (tdm_config_t*) param;

    p = strchr(line, '\t');
    if (!p) {
        gi.dprintf("WARNING: Malformed line %d '%s'\n", line_number, line);
        return false;
    }

    p[0] = 0;
    p++;

    variable = line;

    if (!p[0]) {
        gi.dprintf("WARNING: Malformed line %d '%s'\n", line_number, line);
        return false;
    }

    //no validation is done here to keep things small - these should be validated serverside
    //already. yes, we're trusting the server not to lie to us :).
    if (!strcmp(variable, "timelimit")) {
        c->settings.newtimelimit = atoi(p);
        c->settings.flags |= VOTE_TIMELIMIT;
    } else if (!strcmp(variable, "gamemode")) {
        c->settings.gamemode = atoi(p);
        c->settings.flags |= VOTE_GAMEMODE;
    } else if (!strcmp(variable, "tiemode")) {
        c->settings.tiemode = atoi(p);
        c->settings.flags |= VOTE_TIEMODE;
    } else if (!strcmp(variable, "switchmode")) {
        c->settings.switchmode = atoi(p);
        c->settings.flags |= VOTE_SWITCHMODE;
    } else if (!strcmp(variable, "telemode")) {
        c->settings.telemode = atoi(p);
        c->settings.flags |= VOTE_TELEMODE;
    } else if (!strcmp(variable, "map")) {
        Q_strncpy(c->settings.newmap, p, sizeof(c->settings.newmap) - 1);
        c->settings.flags |= VOTE_MAP;
    } else if (!strcmp(variable, "overtime")) {
        c->settings.overtimemins = atoi(p);
        c->settings.flags |= VOTE_OVERTIME;
    } else if (!strcmp(variable, "weapons")) {
        c->settings.newweaponflags = atoi(p);
        c->settings.flags |= VOTE_WEAPONS;
    } else if (!strcmp(variable, "powerups")) {
        c->settings.newpowerupflags = atoi(p);
        c->settings.flags |= VOTE_POWERUPS;
    } else if (!strcmp(variable, "chat")) {
        c->settings.newchatmode = atoi(p);
        c->settings.flags |= VOTE_CHAT;
    } else if (!strcmp(variable, "description")) {
        Q_strncpy(c->description, p, sizeof(c->description) - 1);
    } else if (!strcmp(variable, "bugs")) {
        c->settings.bugs = atoi(p);
        c->settings.flags |= VOTE_BUGS;
    } else if (!strcmp(variable, "tdm_spawnmode")) {
        c->settings.spawn_mode = atoi(p);
        c->settings.flags |= VOTE_TDM_SPAWNMODE;
    } else if (!strcmp(variable, "1v1_spawnmode")) {
        c->settings.spawn_mode = atoi(p);
        c->settings.flags |= VOTE_1V1_SPAWNMODE;
    } else if (!strcmp(variable, "armortimer")) {
        c->settings.armor_timer = atoi(p);
        c->settings.flags |= VOTE_ARMOR_TIMER;
    } else if (!strcmp(variable, "weapontimer")) {
        c->settings.weapon_timer = atoi(p);
        c->settings.flags |= VOTE_WEAPON_TIMER;
    } else if (!strcmp(variable, "timeout_captain")) {
        c->settings.timeoutcaptain = atoi(p);
        c->settings.flags |= VOTE_TIMEOUT_CAPTAIN;
    } else {
        gi.dprintf(
                "WARNING: Unknown variable '%s' on line %d of web config. Check you are using the latest version of OpenTDM.\n",
                variable, line_number);
    }

    return true;
}

/**
 * A downloaded config finished, store it in memory temporarily
 */
void TDM_ConfigDownloaded(tdm_download_t *download, int code, byte *buff,
        int len) {
    tdm_config_t *t, *last;

    if (buff) {
        t = &tdm_configs;
        while (t->next) {
            t = t->next;
        }
        last = t;
        t->next = gi.TagMalloc(sizeof(*t), TAG_GAME);
        t = t->next;
        strcpy(t->name, tdm_vote_download.name);

        if (!TDM_ProcessText((char*) buff, len, TDM_ParseVoteConfigLine, t)) {
            gi.TagFree(t);
            last->next = NULL;
            gi.dprintf("TDM_ConfigDownloaded: Parse failed.\n");
            TDM_VoteWebConfigResult(tdm_vote_download.initiator, 600, NULL);
            tdm_vote_download.inuse = false;
            return;
        }
        t->last_downloaded = time(NULL);
        TDM_VoteWebConfigResult(tdm_vote_download.initiator, code, t);
    } else {
        TDM_VoteWebConfigResult(tdm_vote_download.initiator, code, NULL);
    }
    tdm_vote_download.inuse = false;
}

/**
 * Convert string like "-all +rg +cg" to a bitmask
 */
int TDM_WeaponStringToBitmask(const char *str) {
    int mask;
    char modifier;
    char s[MAX_STRING_CHARS];
    char *token;
    int i;

    Q_strncpy(s, str, sizeof(s) - 1);
    mask = 0;
    token = strtok(s, " ");

    while (token) {
        modifier = token[0];

        if (modifier == '+' || modifier == '-') {
            token++;
        } else {
            modifier = '+';
        }

        for (i = 0; i < WEAPON_MAX; i++) {
            if (!Q_stricmp(token, "all")) {
                if (modifier == '+') {
                    mask = 0x7fffffffU;
                } else {
                    mask = 0;
                }
            }

            if (!Q_stricmp(token, weaponvotes[i].names[0])
                    || !Q_stricmp(token, weaponvotes[i].names[1])) {
                if (modifier == '+') {
                    mask |= weaponvotes[i].value;
                } else if (modifier == '-') {
                    mask &= ~weaponvotes[i].value;
                }
            }
        }
        token = strtok(NULL, " ");
    }

    return mask;
}

/**
 * Convert armor string ("+all -ya", "-all +body +combat", "-all +ra") to a bitmask
 */
int TDM_ArmorStringToBitmask(const char *str) {
    int mask;
    char modifier;
    char s[MAX_STRING_CHARS];
    char *token;
    int i;

    Q_strncpy(s, str, sizeof(s) - 1);
    mask = 0;
    token = strtok(s, " ");

    while (token) {
        modifier = token[0];

        if (modifier == '+' || modifier == '-') {
            token++;
        } else {
            modifier = '+';
        }

        for (i = 0; i < ARMOR_MAX; i++) {
            if (!Q_stricmp(token, "all")) {
                if (modifier == '+') {
                    mask = 0x7fffffffU;
                } else {
                    mask = 0;
                }
            }

            if (!Q_stricmp(token, armorvotes[i].names[0])
                    || !Q_stricmp(token, armorvotes[i].names[1])) {
                if (modifier == '+') {
                    mask |= armorvotes[i].value;
                } else if (modifier == '-') {
                    mask &= ~armorvotes[i].value;
                }
            }
        }

        token = strtok(NULL, " ");
    }

    return mask;
}

qboolean TDM_VoteSmartMap(edict_t *ent) {
    const char *value;
    int arg;
    int tries;

    if (!((int) g_vote_mask->value & VOTE_MAP) && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH,
                "Voting for map is not allowed on this server.\n");
        return false;
    }

    arg = atoi(gi.argv(2));

    // assuming no arg was given rather than specifying a "0"
    if (arg == SM_NONE) {
        arg = teaminfo[ent->client->pers.team].players;
    }

    if (arg >= SM_MAX || arg <= SM_NONE) {
        gi.cprintf(ent, PRINT_HIGH, "Invalid smartmap list\n");
        return false;
    }

    value = TDM_GetSmartMap(arg);
    if (value == NULL) {
        gi.cprintf(ent, PRINT_HIGH, "Smartmap isn't setup properly on this server\n");
        return false;
    }
    // skip the current map, but don't spin forever if it's the only one listed
    for (tries = 1; !strcmp(level.mapname, value)
            && tries < game.smartmaps[arg].total; tries++) {
        value = TDM_GetSmartMap(arg);
    }

    if (!strcmp(level.mapname, value)) {
        gi.cprintf(ent, PRINT_HIGH,
                "No other maps are in that smartmap list.\n");
        return false;
    }

    if (!TDM_Checkmap(ent, value)) {
        return false;
    }

    if (vote.active) {
        if ((vote.flags & VOTE_MAP) && !strcmp(vote.newmap, value)) {
            gi.cprintf(ent, PRINT_HIGH,
                    "You've already started a vote for %s.\n", value);
            return false;
        }

        if (TDM_RateLimited(ent, SECS_TO_FRAMES(2))) {
            return false;
        }

        gi.bprintf(PRINT_HIGH, "Vote canceled!\n");
        TDM_RemoveVote();
    }

    strcpy(vote.newmap, value);
    vote.flags |= VOTE_MAP;

    return true;
}

/**
 * Exchange team memberships for two players for balancing teams.
 */
qboolean TDM_VoteSwapPlayers(edict_t *ent) {
    edict_t *swap1, *swap2;

    if (!((int) g_vote_mask->value & VOTE_SWAPPLAYERS)
            && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH, "Voting for player swapping is not allowed on this server.\n");
        return false;
    }

    if (tdm_match_status != MM_WARMUP) {
        gi.cprintf(ent, PRINT_HIGH, "You can't swap players while a match is in progress.\n");
        return false;
    }

    if (!ent->client->pers.team && !ent->client->pers.admin) {
        gi.cprintf(ent, PRINT_HIGH, "Only team players can vote for a player swap.\n");
        return false;
    }
    if (gi.argc() < 4) {
        gi.cprintf(ent, PRINT_HIGH, "Too few arguments. Usage: vote swap <p1> <p2>\n");
        return false;
    }

    // resolve into locals so a failed proposal leaves no state in the vote
    swap1 = argToPlayer(gi.argv(2));
    swap2 = argToPlayer(gi.argv(3));

    if (swap1 == swap2) {
        gi.cprintf(ent, PRINT_HIGH, "Can't swap the same player.\n");
        return false;
    }
    if (!swap1 || !swap2) {
        gi.cprintf(ent, PRINT_HIGH, "Unable to uniquely resolve all players for swapping.\n");
        return false;
    }
    if (!swap1->client || !swap2->client) {
        gi.cprintf(ent, PRINT_HIGH, "Unable to uniquely resolve all players for swapping.\n");
        return false;
    }
    if (TEAM(swap1) == TEAM_SPEC) {
        gi.cprintf(ent, PRINT_HIGH, "%s is a spectator and not swappable.\n", NAME(swap1));
        return false;
    }
    if (TEAM(swap2) == TEAM_SPEC) {
        gi.cprintf(ent, PRINT_HIGH, "%s is a spectator and not swappable.\n", NAME(swap2));
        return false;
    }
    if (TEAMMATES(swap1, swap2)) {
        gi.cprintf(ent, PRINT_HIGH, "%s and %s are teammates and not swappable.\n", NAME(swap1), NAME(swap2));
        return false;
    }

    vote.swap1 = swap1;
    vote.swap2 = swap2;
    vote.flags |= VOTE_SWAPPLAYERS;
    return true;
}

/**
 * Resolve a player ID supplied by a client into that player's edict_t pointer.
 */
edict_t *argToPlayer(char *arg) {
    int id;
    char *endptr;
    edict_t *found;

    if (arg[0] == 0) {
        return NULL;
    }
    id = strtol(arg, &endptr, 10);

    // not a player id given, assume it's a name
    if (id == 0 && Q_stricmp(arg, "0") != 0) {
        found = TDM_PlayerNameToEntity(arg);
        if (found && found->inuse) {
            return found;
        } else {
            return NULL;
        }
    }
    if (id < 0 || id > game.maxclients) {
        return NULL;
    }
    found = ENTITY(id + 1); // ent 0 is world, player 0 is ent 1...
    if (found->inuse) {
        return found;
    }
    return NULL;
}

/**
 * Do the actual changing of the teams.
 *
 * Do all the sanity checks again because this is run at the time the vote is
 * applied which could be 30s+ after the initial vote proposal. In that time
 * the target players could switch teams, go spec or just quit.
 */
void TDM_SwapPlayers(edict_t *p1, edict_t *p2) {
    if (!p1 || !p2) {
        gi.bprintf(PRINT_HIGH, "Swap player failed, unable to resolve valid player\n");
        return;
    }
    if (!p1->inuse || !p2->inuse) {
        gi.bprintf(PRINT_HIGH, "Swap player failed, player edict not in use\n");
        return;
    }
    if (p1->client->pers.team == TEAM_SPEC) {
        gi.bprintf(PRINT_HIGH, "Swap player failed, %s is a spectator\n", NAME(p1));
        return;
    }
    if (p2->client->pers.team == TEAM_SPEC) {
        gi.bprintf(PRINT_HIGH, "Swap player failed, %s is a spectator\n", NAME(p2));
        return;
    }
    if (TEAMMATES(p1, p2)) {
        gi.bprintf(PRINT_HIGH, "Swap player failed, %s and %s are team mates\n", NAME(p1), NAME(p2));
        return;
    }

    if (TEAM(p1) == TEAM_A) {
        JoinTeam2(p1);
        JoinTeam1(p2);
    } else {
        JoinTeam1(p1);
        JoinTeam2(p2);
    }
}
