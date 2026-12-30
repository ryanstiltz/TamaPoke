#pragma once
#include <Arduino.h>

// Idiomas soportados. La fuente del firmware no tiene acentos: ambos textos van
// sin tildes ni enes (igual que ya iba el espanol).
enum Lang : uint8_t { LANG_ES = 0, LANG_EN, LANG_FR, LANG_DE, LANG_IT, LANG_PT, LANG_NL, LANG_COUNT };
#define LANG_DEFAULT LANG_EN  // idioma por defecto: ingles

extern Lang gLang;  // idioma activo (definido en i18n.cpp)

// IDs de cadena. El orden debe coincidir con la tabla STRINGS de i18n.cpp.
enum StrId : uint16_t {   // fork: past 255 strings (was uint8_t)
  // estado del bicho (statusMsg)
  S_EVOLVING, S_EATING, S_LIKES, S_HUNGRY, S_NEEDS_BATH,
  S_EXHAUSTED, S_SAD, S_CHUBBY, S_IS_SHINY, S_HAPPY,
  // ceremonias de despedida
  S_FAREWELL, S_RUNAWAY, S_GOODBYE,
  // huevo
  S_EGG_HDR, S_EGG_LEGEND, S_EGG_RARE, S_EGG_TOUCH, S_EGG_MOVES, S_EGG_ALMOST,
  // formatos compartidos
  S_POKEDEX_FMT,   // "POKEDEX %u/151"
  S_NAME_FMT,      // "%s%s Nv.%u"
  // dialogo soltar
  S_RELEASE_FMT, S_YES, S_NO,
  // minijuego y saco
  S_HITS_FMT, S_STR_GAIN_FMT, S_NEW_RECORD, S_RECORD_FMT, S_HIT_FAST,
  S_SCORE_FMT, S_GREAT_JOY, S_PLUS_JOY,
  // reloj / ajustes
  S_SET_TIME, S_HOUR, S_MIN, S_CLOCK_CANCEL, S_LANG_LABEL,
  // celebracion
  S_MEDAL_BANNER, S_GREAT, S_STREAK_DAYS_FMT,
  // ficha: perfil
  S_STREAK_FMT, S_VIN, S_BERRY_UNK, S_BERRY_RED, S_BERRY_BLUE, S_BERRY_GREEN,
  S_INFO_FMT, S_RENAME_HINT,
  // ficha: combate
  S_BATTLE, S_STAT_ATK, S_STAT_DEF, S_STAT_SPE, S_STAT_WGT, S_TRAIN_STR,
  // ficha: medallas
  S_MEDALS_FMT, S_BACK,
  // teclado y galeria
  S_NAME, S_DETAIL_BACK,
  // barras
  S_BAR_FOOD, S_BAR_JOY, S_BAR_ENE, S_BAR_HYG,
  // marcador en vivo del minijuego
  S_REC_FMT,
  // ficha: pagina de progreso
  S_PROGRESS, S_LVL_FMT, S_NEXT_LVL_FMT, S_EVO_LABEL, S_FINAL_FORM,
  S_EVO_READY, S_EVO_BLOCKED, S_EVO_IN_FMT, S_MISTAKES_FMT,
  // interruptor de sonido (ajustes)
  S_SND_ON, S_SND_OFF,
  S_EVO_TAP,        // texto del boton de evolucion
  S_FAREWELL_BTN,   // texto del boton de despedida (lleva el nombre: "%s ...")
  S_RUNAWAY_BTN,    // texto del boton de escapada por abandono (final triste)
  // dialogos de decision (evolucionar/mantener, despedirse/quedaros)
  S_EVO_Q, S_EVO_KEEP, S_FAR_Q, S_FAR_GO, S_FAR_STAY,
  S_CHOOSE_STARTER,  // titulo de la eleccion del inicial (primera vez)
  S_NO_SPRITES, S_LOAD_SPRITES,  // aviso cuando falta el sprite en la SD
  S_STAT_VIT,   // vitalidad (abreviatura de PS/HP en cada idioma)
  S_IV_FMT,     // valor individual junto a cada stat ("IV %u")
  // menu overlay (tap the name on the main screen) and the party
  S_MENU_TITLE, S_SETTINGS, S_CLOSE,
  S_PARTY_FMT,      // "PARTY %u/6"
  S_PARTY,          // short navigation label
  S_PARTY_EMPTY,    // empty slot marker
  S_PARTY_JOINED,   // "%s joined the party!"
  S_PARTY_FULL,     // prompt: pick someone to replace
  S_PARTY_LETGO,    // decline the swap
  // stats shortcut in the menu, and the training submenu behind the 5th icon
  S_STATS,          // menu row: jump straight to the stats card page
  S_TRAIN,          // training submenu title
  S_TR_ATK,         // row: train strength (the punching bag)
  S_TR_SPE,         // row: train speed (the ball game)
  S_TR_DEF,         // row: defence -- passive, shown for information only
  S_TR_DEF_HINT,    // why the defence row does nothing when tapped
  // moves card page + the move picker behind it
  S_MOVES,          // card page title
  S_MOVE_EMPTY,     // an unused move slot
  S_MOVE_PICK,      // picker title: choose what goes in this slot
  S_MOVE_TAP,       // hint on the moves page: tap a slot to change it
  S_MOVE_PWR,       // "PWR %u" next to an attacking move
  S_MOVE_STATUS,    // shown instead of power for a status move
  // level-up learn prompt
  S_LEARN_Q,        // "%s wants to learn" (name of the creature)
  S_LEARN_SKIP,     // decline the new move
  // battle
  S_BTL_USED,       // "%s used %s"
  S_BTL_SUPER, S_BTL_WEAK, S_BTL_IMMUNE,
  S_BTL_MISS, S_BTL_CRIT, S_BTL_FAINT,
  S_BTL_HURTSELF,   // confusion
  S_BTL_STATUS,     // "%s was %s" -- ailment name comes from S_AIL_*
  S_AIL_PARA, S_AIL_BURN, S_AIL_POISON, S_AIL_SLEEP, S_AIL_FREEZE, S_AIL_CONFUSE,
  S_BTL_WIN, S_BTL_LOSE,
  S_BTL_SENDS,      // "%s sends out %s"
  S_BTL_GO,         // "Go, %s!"
  S_GYMS,           // gym list title
  S_BADGES_FMT,     // "BADGES %u/8"
  S_TRAINER,        // player card title
  S_SPD_GAIN_FMT,   // "SPEED +%u" after the reaction test
  S_AVATAR_HINT,    // "tap: change avatar"
  S_MEDALS_TOTAL_FMT,  // "%u earned in all"
  S_EASY, S_HARD,   // gym ladder difficulty toggle
  S_PICK_FMT,       // "CHOSEN %u/%u"
  S_FIGHT,          // start the battle
  S_LOCKED,         // a gym not yet unlocked
  S_BTL_SWITCH,     // battle menu: bring on another creature
  S_BTL_BEAT,       // "%s defeated!" on the win screen
  S_BTL_NEWBADGE,   // a badge earned for the first time
  S_VOL_FMT,        // volume level, e.g. "VOL 7"
  S_BOX_FMT,        // "BOX %u/%u"
  S_BOX_SWAP,       // "swap with %s: pick a slot"
  S_BOX_BTN,        // the button on the party screen
  S_REVIVE,         // bring a banked creature back as a companion
  S_REVIVE_EGG,     // why it is unavailable right now
  // LAN battle
  S_LAN, S_LAN_HOST, S_LAN_JOIN, S_LAN_WAIT, S_LAN_READY, S_LAN_REFUSED,
  S_LAN_PICK, S_LAN_VS,
  S_LAN_GONE, S_LAN_WAITFOE, S_LAN_REMATCH,
  S_BTL_RUN,        // the third option in a fight: leave it
  S_EGG_REGION,     // hint under the egg's region pill
  S_WIN_TRAIN_FMT,  // "%s +%u" -- the training a gym win is worth
  S_WIN_MAXED,      // ... or that there is nowhere left to train
  S_CHOOSE_REGION,  // first boot: pick the region your starter comes from
  S_RETIRE,         // menu row: retire the creature on demand
  S_RETIRE_Q,       // ...and the confirmation
  S_RETIRE_COST,    // what retiring early costs the next creature
  S_EVO_SLOW,       // shown on the card while a creature carries that debt
  S_NEED_PACK,      // region chooser: this region's sprite pack is not on the SD
  // Letting a BANKED creature go for good, from the party or box detail sheet.
  // The confirmation reuses S_RELEASE_FMT / S_NO; its destructive action repeats
  // S_RELEASE_BTN instead of the ambiguous generic YES.
  S_RELEASE_BTN,    // the button on the detail sheet
  S_RELEASE_GONE,   // ...and the warning under it: this one does not come back
  S_BOX_TAKE,       // box detail sheet: move this creature into the party
  S_RETIRE_GONE,    // retire confirm: an early retire is not banked either
  // Wild encounters, the bag, and choosing which creature you raise.
  S_BAG,            // menu row, and the battle menu's fourth option
  S_BAG_EMPTY,      // ...with nothing in it
  S_EXPLORE,        // gym screen: go looking for a wild creature
  S_WILD_MET,       // "A wild %s appeared!"
  S_WILD_FLED,      // "%s fled!"
  S_GOT_AWAY,       // running from a wild fight succeeded
  S_NO_ESCAPE,      // ...and failed, which costs the turn
  S_THREW,          // "You threw a %s"
  S_CAUGHT,         // "%s was caught!"
  S_BROKE_FREE,     // the ball failed
  S_ITEM_USED,      // "Used %s"
  S_ITEM_NOUSE,     // the item was valid but had nothing to do
  S_FOUND_ITEM,     // a wild win's drop
  S_FOCUS,          // party sheet: make this one the active creature
  S_FOCUS_NOW,      // ...and the label once it already is the one being raised
  // settings, page 2
  S_BRIGHT_FMT,     // screen brightness level, e.g. "LIGHT 7"
  S_RESET,          // the row, and the confirm's YES: start the game over
  S_RESET_Q,        // "Erase everything?"
  S_RESET_COST,     // what it costs, on screen BEFORE the tap
  // Pokedex filters. RAISED and CAUGHT are different sets: the dex records what
  // has been raised as the live creature, the party and box record what you HAVE.
  S_FILT_ALL, S_FILT_RAISED, S_FILT_CAUGHT, S_FILT_SHINY,
  S_FILT_NONE,      // the filter matched nothing, said out loud
  // how the box is ordered on screen
  S_SORT_SLOT, S_SORT_DEX, S_SORT_LVL,
  // Personality, derived from the IVs and never stored. In the same order as the
  // PERS_* enum in pet.h -- personalityName() indexes this list with it.
  S_PERS_BOLD, S_PERS_STURDY, S_PERS_BRISK, S_PERS_HARDY, S_PERS_EAGER, S_PERS_CALM,
  // Today's care checklist. Every one is read from state the save already holds,
  // so nothing new is written and the list resets itself with the day.
  S_GOALS, S_GOALS_FMT,
  S_GOAL_CARED, S_GOAL_FED, S_GOAL_CLEAN, S_GOAL_HAPPY, S_GOAL_RESTED,
  // the type quiz (it took the memory game's place, and its strings)
  S_MEMO,           // the training-menu row
  S_MEMO_FMT,       // the result: how many right answers
  S_MEMO_WATCH,     // the question: "super effective vs" a type
  S_MEMO_GO,        // spare (was the memory game's "your turn")
  S_PLUS_JOY_FMT,   // "JOY +%u", the reward
  S_BOX_PUT,        // party detail sheet: move this creature into the box
  // shown while a sprite pack streams in over USB
  S_XFER, S_XFER_FMT, S_XFER_HINT,
  S_EVO_PICK,       // choose which form this creature evolves into
  S_LEVEL_SPEED_FMT, // GAME page: label of the minutes-per-level row
  S_STARTER_RANDOM, // starter/region screen: a random starter
  S_FAREWELL_LVL,   // GAME page: label of the farewell level row
  S_LIFE_FMT,       // GAME page: "one life: %s" (a duration)
  S_GAME_TITLE,     // GAME page: its title
  S_EGG_NEW,        // GAME page: label of the "eggs prefer new lines" toggle
  S_FILT_HATCHED,   // Pokedex view: hatched from your eggs (and their evolutions)
  // The jukebox. Song names are in TUNE_* order (music_ids.h); the hints are
  // one per TuneRule kind, so a locked row reads the rule that unlocks it.
  S_JUKEBOX,        // menu row and screen title
  S_TUNE_GYM, S_TUNE_TRN, S_TUNE_WILD, S_TUNE_WIN, S_TUNE_TITLE,
  S_TUNE_PALLET, S_TUNE_LAVENDER, S_TUNE_CENTER, S_TUNE_ROUTE1,
  S_TRULE_HATCH, S_TRULE_BADGE, S_TRULE_BADGES_FMT, S_TRULE_GOODBYE,
  S_TRULE_STREAK_FMT, S_TRULE_CAUGHT,
  S_JUKE_SOUND_OFF, // the jukebox, while the sound switch is off
  S_NEW_TUNE_FMT,   // "NEW SONG: %s" when one unlocks
  S_JUKE_HELP,      // "tap: play / stop"
  S_STEP_ON,        // GAME page: step counter enabled toggle
  S_STEP_OFF,       // GAME page: step counter disabled toggle
  S_STEP_GOAL_FMT,  // status toast when a step milestone pays
  // Fork (ryanstiltz): the training grid's game names and the new games' text.
  S_TG_BAG, S_TG_TILT, S_TG_REACT, S_TG_LANES, S_TG_RHYTHM, S_TG_BALL, S_TG_MEMORY,
  S_DEF_GAIN_FMT,   // "DEF +%u" after a defence trainer
  S_SEQ_WATCH,      // memory game: the sequence is being shown
  S_SEQ_GO,         // memory game: repeat it
  S_TILT_HINT,      // tilt game
  S_LANE_HINT,      // lanes game
  S_RHY_HINT,       // rhythm game
  S_RHY_PERFECT, S_RHY_GOOD, S_RHY_MISS,
  // the second batch of games
  S_TG_BRACE, S_TG_SUMO, S_TG_STRIKE, S_TG_CATCH, S_TG_BALANCE,
  S_BRACE_HINT, S_SUMO_HINT, S_STRIKE_HINT, S_CATCH_HINT, S_BAL_HINT,
  S_SUMO_ROUND_FMT, // "ROUND %u"
  S_SUMO_VS_FMT,    // "vs %s", the opponent
  S_SUMO_OUT,       // a sumo round is decided
  S_SUMO_PUSH,      // sumo: a push window is ready
  S_SUMO_TIRED,     // sumo: both are spent, recovering
  // Adventure (fork)
  S_ADVENTURE,
  S_ADV_COAST,
  S_ADV_FOREST,
  S_ADV_VOLCANO,
  S_ADV_MOUNTAIN,
  S_ADV_SNOW,
  S_ADV_MAY_FIND,
  S_ADV_GO,
  S_ADV_MIN_FMT,
  S_ADV_ENE_FMT,
  S_ADV_WALK_FMT,
  S_ADV_AWAY_FMT,
  S_ADV_BACK,
  S_ADV_CLAIM,
  S_ADV_JOURNAL,
  S_ADV_TODAY,
  S_ADV_TRIPS,
  S_ADV_TIRED,
  S_ADV_BUSY,
  S_ADV_NO_CLOCK,
  S_ADV_STEPS_OFF,
  S_ADV_BONUS_OK,
  S_ADV_DAILY,
  S_ADV_EXPLORING,
  S_OUTING,         // fork: the swipe-row stop that holds Explore and Adventure
  S_MEDALS_TAB,     // fork: the medals section's tab, no count
  S_EXPLORE_HINT,   // fork: Explore's "what might be out there" label
  S_EXPLORE_ITEM1,  // fork: EASY's reward note
  S_EXPLORE_ITEM2,  // fork: HARD's reward note
  S_THEME,          // fork: the Settings page title
  S_THEME_WADA_FMT, // fork: "Wada no. %u"
  S_THEME_ORIGINAL, // fork: the first theme's note
  S_SUMO_EDGE_FMT,  // fork: your push and stamina against the opponent's, "push x%u.%02u  stamina x%u.%02u"
  S_SUMO_FOE_TIRED, // fork: the opponent is spent and you are not
  S_TRAIN_AT_LIMIT, // fork: result card, the stat is at its IV ceiling
  S_BAL_STEADY,     // fork: balance, back in the middle after a fall
  S_TG_FISH,        // fork: fishing, the training-menu row
  S_FISH_CAST, S_FISH_CAST2, S_FISH_WAIT, S_FISH_SOON, S_FISH_HOOK,
  S_FISH_REEL, S_FISH_EASE, S_FISH_CM_FMT, S_FISH_SNAP, S_FISH_AWAY,
  S_FISH_TOTAL_FMT, S_FISH_BEST_FMT,
  S_PF_STREAK, S_PF_FOOD, S_PF_NATURE, S_PF_AGE,   // fork: profile rows
  S_PF_DAYS_FMT, S_PF_BEST_FMT,
  S_PF_TOP_FMT, S_PF_EVEN_HI, S_PF_EVEN_LO,   // fork: the nature's hint
  S_JUDGE, S_JDG_POTENTIAL,                   // fork: the JUDGE page
  S_JDG_G0, S_JDG_G1, S_JDG_G2, S_JDG_G3, S_JDG_G4, S_JDG_G5,
  S_JDG_V0, S_JDG_V1, S_JDG_V2, S_JDG_V3,
  S_EXPLORE_COST_FMT, S_EXPLORE_TIRED,          // fork: Explore's cost and stakes
  S_EXP_WIN_FMT, S_EXP_LOSE_FMT, S_EXP_UP1_FMT, S_EXP_UP2_FMT, S_EXP_DOWN1_FMT, S_EXP_DOWN2_FMT,
  S_BS_HP, S_BS_ATK, S_BS_DEF, S_BS_SPA, S_BS_SPD, S_BS_SPE, S_JDG_HINT,   // fork: battle page
  S_PF_WEIGHT,
  S_ADV_FINDS_FMT,   // fork: "1-3 finds" on a trip length
  S_SUMO_TIME,       // fork: a sumo round ran out of time
  S_BTL_ITEM_HP, S_BTL_ITEM_CURE, S_BTL_ITEM_SASH, S_BTL_ITEM_CLAW, S_GOT_QTY_FMT, S_TW_STREAK_FMT, S_TW_STONE_FMT, S_TW_ENDED_FMT, S_CH_CLEARED, S_CH_PAID, S_BTL_NO_BAG, S_TOWER, S_TW_TITLE, S_TW_LOCKED, S_TW_FLOOR_FMT, S_TW_BEST_FMT, S_TW_RULES, S_TW_PRIZE_FMT, S_TW_START, S_TW_CONTINUE, S_STONES, S_STONES_FMT, S_STONE_NEED_FMT, S_WEEKLY, S_CH_TITLE, S_CH_LOCKED, S_CH_NOCLOCK, S_CR_TYPE_FMT, S_CR_LEVEL_FMT, S_CR_SOLO, S_CR_NOITEMS, S_CR_TRIO, S_CH_DONE, S_CH_WINS_FMT, S_CH_NONE, S_REMATCH, S_RM_LOCKED, S_HOLDS_FMT,   // fork: held items, Tower, weekly challenge
  S_BUFF_TITLE, S_BUFF_LUM, S_BUFF_ORAN, S_BUFF_SOAP, S_BUFF_SWEET, S_BUFF_GUARD, S_BUFF_LEFT_FMT, S_BUFF_UNTIL_USED,   // fork: what the home screen's care badges mean
  S_GIVE, S_GIVE_FMT, S_HELD_ITEMS, S_HELD_TAKE_HINT, S_HELD_TOOK_FMT, S_HELD_NOW_FMT, S_HOLD_INFO1, S_HOLD_INFO2,   // fork: the bag's GIVE and HELD ITEMS page
  S_ROOM, S_ROOM_EDIT, S_ROOM_DONE, S_ROOM_STORE, S_ROOM_TAP_ADD, S_ROOM_NOFIT, S_ROOM_FULL, S_ROOM_ALL_OUT, S_ROOM_NONE_YET, S_ROOM_NEW, S_ROOM_NEW_N_FMT, S_FC_DESK, S_FC_CHAIR, S_FC_PLANT, S_FC_ORNAMENT, S_FC_MAT, S_FC_POSTER, S_FC_DOLL, S_FC_CUSHION, S_FC_WALL, S_FC_FLOOR,   // fork: the room
  S_FC_WINDOW, S_FC_TRIM, S_ROOM_TAP_EDIT,   // fork: the room, its rebuild
  S_ROOM_FRIENDS, S_ROOM_PIN_HINT, S_ROOM_PINNED, S_ROOM_TODAY, S_ROOM_PIN_FULL, S_ROOM_NO_PARTY, S_HOW_BADGES_FMT, S_HOW_CHAMP_FMT, S_HOW_CHAMP_HARD_FMT, S_HOW_REMATCH_FMT, S_HOW_STREAK_FMT, S_HOW_TOWER_FMT, S_HOW_WEEKLY_FMT, S_HOW_MEDALS_FMT, S_HOW_DEX_FMT, S_HOW_TRIPS_FMT, S_HOW_HATCH_FMT,   // fork: the room: its party, its collection
  S_WD_SUN, S_WD_MON, S_WD_TUE, S_WD_WED, S_WD_THU, S_WD_FRI, S_WD_SAT,   // fork: the standby clock's date
  S_MO_JAN, S_MO_FEB, S_MO_MAR, S_MO_APR, S_MO_MAY, S_MO_JUN, S_MO_JUL, S_MO_AUG, S_MO_SEP, S_MO_OCT, S_MO_NOV, S_MO_DEC,
  S_CLK_TITLE, S_CLK_FORMAT, S_STANDBY, S_STANDBY_HINT1, S_STANDBY_HINT2,   // fork: Settings > CLOCK
  S_SB_STYLE, S_SB_COLOUR, S_SBF_DOTS, S_SBF_DIAL, S_SBF_ORBIT, S_SBF_SKY, S_SBF_LCD, S_SBF_PORTRAIT,   // fork: the standby clock's faces
  S_SBI_WHITE, S_SBI_TYPE, S_SBI_AMBER, S_SBI_MINT, S_SBI_BLUE, S_SBI_ROSE,   // and inks
  S_HOW_FOUND_FMT,   // fork: a themed set's piece: where it is found
  S_ROOM_ART_MISSING, S_ROOM_ART_OLD, S_ROOM_ART_BAD, S_ROOM_ART_HINT,   // fork: the room's art, on the SD card
  S_ASLEEP_NO_GROW,  // fork: stats card, in place of the next-level countdown while it sleeps
  S_DOLLS_HOW,       // fork: the room's empty doll list: how dolls are earned
  S_MART, S_MART_TITLE, S_MART_HELLO, S_MART_ANY_FMT, S_MART_OR_FMT, S_MART_SOLD, S_MART_NOCLOCK, S_MART_PAYING_FMT, S_MART_AUTO, S_MART_CLEAR, S_MART_TRADE, S_MART_KEY_FMT, S_MART_NO_KEY_FMT, S_MART_SHORT, S_MART_FULL, S_MART_THANKS, S_MART_CONFIRM_FMT, S_MART_OF_FMT, S_MART_NOTHING,   // fork: the Poke Mart (mart.h)
  S_WILD_MET_SHINY,  // fork: "A wild SHINY %s appeared!"
  S_UPD_TITLE, S_UPD_WIFI, S_UPD_NOT_SET, S_UPD_CHECK, S_UPD_CANCEL, S_UPD_INSTALL_FMT, S_UPD_RESTART, S_UPD_HINT, S_UPD_CONNECTING, S_UPD_CHECKING, S_UPD_UPTODATE, S_UPD_AVAIL_FMT, S_UPD_SIZE_FMT, S_UPD_DOWNLOADING_FMT, S_UPD_VERIFYING, S_UPD_DONE_FMT, S_UPD_DONE_HINT, S_UPD_E_NOCREDS, S_UPD_E_NOSSID, S_UPD_E_PASS, S_UPD_E_NONET, S_UPD_E_SERVER, S_UPD_E_SIG, S_UPD_E_FORMAT, S_UPD_E_HASH, S_UPD_E_WRITE, S_UPD_E_BATT, S_UPD_E_LAYOUT, S_UPD_E_BUSY, S_UPD_E_TIMEOUT, S_KB_WIFI_NAME, S_KB_WIFI_PASS, S_KB_EMPTY_CANCEL, S_UPD_FORGET,   // fork: Settings > UPDATES (netupdate.h) and the Wi-Fi text entry
  S_UPD_SEARCHING, S_UPD_NONE_FOUND, S_UPD_TYPE_NAME,   // fork: the Wi-Fi list
  S_YOUR_NAME,   // fork: naming yourself (the keyboard's title)
  // fork: friends nearby (meet.h)
  S_FRIENDS, S_FR_ADD, S_FR_NEARBY, S_FR_NONE, S_FR_NONE_HINT, S_FR_LOOKING, S_FR_HERE, S_FR_AWAY, S_FR_VISIT, S_FR_BATTLE, S_FR_REMOVE, S_FR_REMOVE_Q, S_FR_WANTS_FRIEND, S_FR_WANTS_BATTLE, S_FR_WAITING, S_FR_ADDED, S_FR_REFUSED, S_FR_NOANSWER, S_FR_NOT_KNOWN, S_FR_CLOSED, S_FR_BUSY, S_FR_RADIO, S_FR_FULL, S_FR_ROOM_OF, S_FR_VISITS_ON, S_FR_VISITS_OFF, S_FR_BATTLES_ON, S_FR_BATTLES_OFF,
  S_HELD_TAB,   // fork: the party stop's second section, as a short tab label
  S_FR_OPEN_FMT,   // fork: friends page: the radio stays up for a while after leaving it (%u minutes left)
  S_BTL_ITEM_BREAK,   // fork: a held LEFTOVERS or QUICK CLAW broke (creature, item)
  S_CMDR, S_CMDR_PLAYERS, S_CMDR_LIFE, S_CMDR_START, S_CMDR_RESUME, S_CMDR_NEW, S_CMDR_SURE, S_CMDR_HINT, S_CMDR_POISON, S_CMDR_DAMAGE, S_CMDR_UNDO,   // fork: the COMMANDER tracker (cmdr.h)
  S_CMDR_RESET, S_CMDR_LEAVE, S_CMDR_LEAVE_Q, S_CMDR_LEAVE_NOTE, S_CMDR_RESET_Q, S_CMDR_RESET_NOTE, S_CMDR_STAY, S_CMDR_RESET_GO, S_CMDR_HOLD, S_CMDR_CANCEL,
  S_ROOM_ON_TOP, S_ROOM_STACK_FMT,   // fork: the room: what stands on a desk or table (picker caption; hint)
  S_BELL_SAVED, S_BELL_GOT, S_HOLD_INFO_BELL,   // fork: the COMFORT BELL: it rang and the creature stays; one earned; its card
  S_ROOM_PACKS_OLD,   // fork: the room: a furniture pack on the card is out of date
  S_UPD_PACKS_FMT, S_UPD_PACKS_GO, S_UPD_PACKS_DONE,   // fork: Settings > UPDATES: furniture packs over the air
  S_DATE_TITLE, S_DAY_FMT, S_YEAR_FMT, S_MONTH_FMT, S_DATE_SET, S_DATE_SYNC, S_DATE_SYNCED,   // fork: Settings > DATE
  STR_COUNT
};

const char *T(StrId id);       // texto en el idioma activo
const char *moveName(uint8_t move);  // localized display name; move ID stays stable
const char *medalName(int i);  // banner de medalla (MED_COUNT)
const char *medalLabel(int i); // etiqueta corta de medalla
const char *medalDesc(int i);  // descripcion larga de medalla

void loadLang();             // lee el idioma de NVS (llamar en setup)
void setLang(Lang l);        // cambia y persiste el idioma
