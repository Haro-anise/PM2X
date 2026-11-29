#pragma once
#include <algorithm>
#include <array>
#include <string_view>

namespace pm2::asm98 {
// Extracted from KOSO/BBSYMBL.ASM: pair the TC entries in TCHRSEG
// with the corresponding TA_DATA entries in TCHRADR (321 total,
// 201 DATA). BBSYMSCH.ASM:85-135 uses REPE CMPSB, not a normalized
// or user-defined symbol lookup. The virtual VM only models DATA words.
inline constexpr std::array<std::string_view, 201> kSourceDataSymbols{{
    "ARMS_GOLD", "ARMS_HELP", "ARMS_ICON", "ARMS_NAME", "ARMS_PROG",
    "AX", "BP", "BX", "B_CHINOH", "B_INGYO",
    "B_IROKE", "B_KANJUSEI", "B_KIHIN", "B_KINRYOKU", "B_MORALS",
    "B_SHINKOH", "B_STRESS", "B_TAIRYOKU", "C1", "C2",
    "C3", "C4", "C5", "C6", "C7",
    "C8", "CX", "DBGFLAG_CONSOLE", "DBGFLAG_ERROR", "DBGFLAG_FILE",
    "DEF_STR_BROOD", "DEF_STR_LEVEL", "DEF_STR_SIKYU", "DEF_STR_STAR", "DI",
    "DRESS_GOLD", "DRESS_ICON", "DRESS_NAME", "DRESS_NUM", "DRESS_PROG",
    "DX", "ENDNM", "EQUIP_GOLD", "EQUIP_HELP", "EQUIP_ICON",
    "EQUIP_NAME", "EQUIP_PROG", "ES", "E_BENUS", "E_CAT",
    "E_COLX", "E_COOK_WIN", "E_COOL", "E_DEVIL", "E_EAT_EGG",
    "E_ETC", "E_EV_SKIP", "E_HOT", "E_HOTX", "E_KAISIN",
    "E_KEN", "E_MAX_MP", "E_MERMAID", "E_PROPOSAL", "E_RIVAL",
    "E_RWAY", "E_SEIREI", "E_UNICOON", "FLAG_BYOUKI", "FLAG_HIKOUKA",
    "FLAG_KENKO", "FLAG_RENAI", "FLG_CHRISTMAS_EVE", "FLG_G_BORTH", "FLG_HOLIDAY",
    "FLG_M_BORTH", "FLG_SHOGATSU", "FLG_SYUKAKU", "FLG_TAKARA", "FLG_URUBI",
    "GIRL_BODY", "GIRL_BREAST", "GIRL_DAMEG", "GIRL_FACE", "GOLD_GIRL",
    "GRA_ARBEIT", "H_KAJI", "H_MAHO", "H_SENSHI", "H_SYAKOH",
    "IDBG", "IGRP_CNT", "IGRP_DIM", "IGRP_TBL1", "IGRP_TBL2",
    "IGRP_TBL3", "IGRP_TBL4", "IGRP_X", "IGRP_Y", "INLINECOMPDBG",
    "IRND", "ISITM", "ISLCT", "ITEMID_CNT", "ITEMID_DIM",
    "ITEMID_TBL1", "ITEMID_TBL2", "ITEMID_TBL3", "ITEMID_TBL4", "ITEMID_TBL5",
    "ITEMID_TBL6", "ITEMID_TBL7", "ITEM_ATTR", "ITEM_DIM", "ITEM_GOLD",
    "ITEM_HELP", "ITEM_ICON", "ITEM_MAX", "ITEM_NAME", "ITEM_PROG",
    "NAME_FAMILY", "NAME_FIRST", "P_BLOOD", "P_BORTHDAY", "P_BORTHMONTH",
    "P_BORTHYEAR", "P_BUST", "P_HIP", "P_NENREI", "P_SHIKYU",
    "P_SHINCHO", "P_SYUGOSEI", "P_TAIJYU", "P_WAIST", "ROOM_PIC",
    "RUN_ARBEIT", "RUN_BACANCE", "RUN_KENKOH", "RUN_KITAERU", "RUN_MACHI",
    "RUN_MONTH", "RUN_MUSYA", "RUN_OSHIRO", "RUN_SYUGOSEI", "RUN_SYUKAKUSAI",
    "RUN_TALK", "SCHED_SECTION", "SCHED_WORKS", "SCH_COUNT", "SCH_ENDDAY",
    "SCH_NOW", "SCH_STARTDAY", "SCH_SYUKAKUSAI", "SI", "S_BYOUKI",
    "S_HEALTH_CARE", "S_HIKOUKA", "S_JINMYAKU", "TM_SEASON", "T_BOUGYO",
    "T_GEIJYUTSU", "T_KIDATE", "T_KOHMARYOKU", "T_KOUGEKI", "T_MAHOGIJUTSU",
    "T_MARYOKU", "T_REIGI", "T_RYOURI", "T_SENTOH", "T_SOUJISENTAKU",
    "T_WAJYUTU", "URA_BREAST_TYPE", "URA_FATHER", "URA_HIP_TYPE", "URA_KILL_MONSTR",
    "URA_MOTHER_LOVE", "URA_PRINCE", "URA_STEWARD", "VAL_A_DAY", "VAL_DAY",
    "VAL_MONTH", "VAL_M_END", "VAL_WEEK", "VAL_YEAR", "V_BOUGYO",
    "V_GEIJYUTSU", "V_KIDATE", "V_KOHMARYOKU", "V_KOUGEKI", "V_MAHOGIJUTSU",
    "V_MARYOKU", "V_REIGI", "V_RYOURI", "V_SENTOH", "V_SOUJISENTAKU",
    "V_WAJYUTU", "W_HP", "W_HP_MAX", "W_MP", "W_MP_MAX",
    "W_SENI",
}};
inline bool isSourceDataSymbol(std::string_view name) {
    return std::binary_search(kSourceDataSymbols.begin(), kSourceDataSymbols.end(), name);
}
} // namespace pm2::asm98
