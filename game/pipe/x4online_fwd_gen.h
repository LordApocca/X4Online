#define XO_FWD_N 54
static const char *const XO_FWD_NAMES[XO_FWD_N] = {
    "SetWeaponMode",
    "SetWeaponArmed",
    "SetWeaponGroup",
    "SetDefensibleActiveWeaponGroup",
    "SetAmmoOfWeapon",
    "SetTurretGroupMode2",
    "SetTurretGroupArmed",
    "SetAllTurretModes",
    "SetAllTurretsArmed",
    "SetAllMissileTurretModes",
    "SetAllMissileTurretsArmed",
    "SetAllNonMissileTurretModes",
    "SetAllNonMissileTurretsArmed",
    "SetDroneMode",
    "SetDroneTypeArmed",
    "SetAllDronesArmed",
    "SetControllableFightRule",
    "SetDefaultResponseToSignalForControllable",
    "ResetResponseToSignalForControllable",
    "SetShipStance",
    "SetDefensibleLoadoutLevel",
    "SetFleetName",
    "RemoveCommander2",
    "DropCargo",
    "AddTradeWare",
    "RemoveTradeWare",
    "RequestDockAt",
    "LaunchSatellite",
    "LaunchNavBeacon",
    "LaunchResourceProbe",
    "LaunchMine",
    "LaunchLaserTower",
    "DismantleWeaponMod",
    "DismantleShieldMod",
    "DismantleEngineMod",
    "DismantleShipMod",
    "SetComponentDescription",
    "SetFleetManagement",
    "SetSubordinateGroupProtectedLocation",
    "ReleaseDetachedSubordinateGroup",
    "PutShipIntoStorage",
    "TakeShipFromInternalStorage",
    "RequestShipFromInternalStorage2",
    "SetAllowedWeaponSystems",
    "SetOrderSyncPointID",
    "RemoveOrderSyncPointID",
    "ReleaseOrderSyncPointFromOrder",
    "SetSyncPointAutoReleaseFromOrder",
    "RemoveFleetUnit",
    "SetFleetUnitSubordinateGroupAssignment",
    "AddFleetUnitSubordinate",
    "SetFleetUnitCommander",
    "ReassignControllableToFleetUnit",
    "StartResearch"
};
static const char *const XO_FWD_PROTOS[XO_FWD_N] = {
    "void SetWeaponMode(UniverseID weaponid, const char* mode);",
    "void SetWeaponArmed(UniverseID weaponid, bool arm);",
    "void SetWeaponGroup(UniverseID defensibleid, UniverseID weaponid, bool primary, uint32_t groupidx, bool value);",
    "void SetDefensibleActiveWeaponGroup(UniverseID defensibleid, bool primary, uint32_t groupidx);",
    "bool SetAmmoOfWeapon(UniverseID weaponid, const char* newammomacro);",
    "void SetTurretGroupMode2(UniverseID defensibleid, UniverseID contextid, const char* path, const char* group, const char* mode);",
    "void SetTurretGroupArmed(UniverseID defensibleid, UniverseID contextid, const char* path, const char* group, bool arm);",
    "void SetAllTurretModes(UniverseID defensibleid, const char* mode);",
    "void SetAllTurretsArmed(UniverseID defensibleid, bool arm);",
    "void SetAllMissileTurretModes(UniverseID defensibleid, const char* mode);",
    "void SetAllMissileTurretsArmed(UniverseID defensibleid, bool arm);",
    "void SetAllNonMissileTurretModes(UniverseID defensibleid, const char* mode);",
    "void SetAllNonMissileTurretsArmed(UniverseID defensibleid, bool arm);",
    "void SetDroneMode(UniverseID defensibleid, const char* dronetype, const char* mode);",
    "void SetDroneTypeArmed(UniverseID defensibleid, const char* dronetype, bool arm);",
    "void SetAllDronesArmed(UniverseID defensibleid, bool arm);",
    "void SetControllableFightRule(UniverseID controllableid, FightRuleID id, const char* listtype, bool value);",
    "bool SetDefaultResponseToSignalForControllable(const char* newresponse, bool ask, const char* signalid, UniverseID controllableid);",
    "bool ResetResponseToSignalForControllable(const char* signalid, UniverseID controllableid);",
    "void SetShipStance(UniverseID shipid, const char* stanceid);",
    "void SetDefensibleLoadoutLevel(UniverseID defensibleid, float value);",
    "void SetFleetName(UniverseID controllableid, const char* fleetname);",
    "bool RemoveCommander2(UniverseID controllableid);",
    "bool DropCargo(UniverseID containerid, const char* wareid, uint32_t amount);",
    "void AddTradeWare(UniverseID containerid, const char* wareid);",
    "void RemoveTradeWare(UniverseID containerid, const char* wareid);",
    "bool RequestDockAt(UniverseID containerid, bool checkonly);",
    "void LaunchSatellite(UniverseID defensibleid, const char* satellitemacroname);",
    "void LaunchNavBeacon(UniverseID defensibleid, const char* navbeaconmacroname);",
    "void LaunchResourceProbe(UniverseID defensibleid, const char* resourceprobemacroname);",
    "void LaunchMine(UniverseID defensibleid, const char* minemacroname);",
    "void LaunchLaserTower(UniverseID defensibleid, const char* lasertowermacroname);",
    "void DismantleWeaponMod(UniverseID weaponid);",
    "void DismantleShieldMod(UniverseID defensibleid, UniverseID contextid, const char* group);",
    "void DismantleEngineMod(UniverseID objectid);",
    "void DismantleShipMod(UniverseID shipid);",
    "void SetComponentDescription(UniverseID componentid, const char* desc);",
    "void SetFleetManagement(UniverseID controllableid, bool enable);",
    "void SetSubordinateGroupProtectedLocation(UniverseID controllableid, int group, UniverseID sectorid, UIPosRot offset);",
    "void ReleaseDetachedSubordinateGroup(UniverseID controllableid, int group);",
    "void PutShipIntoStorage(UniverseID containerid, UniverseID shipid);",
    "bool TakeShipFromInternalStorage(UniverseID shipid, bool highpriority, bool checkonly);",
    "bool RequestShipFromInternalStorage2(UniverseID shipid, bool highpriority, UniverseID refcomponentid);",
    "void SetAllowedWeaponSystems(UniverseID defensibleid, size_t orderidx, bool usedefault, WeaponSystemInfo* uiweaponsysteminfo, uint32_t numuiweaponsysteminfo);",
    "bool SetOrderSyncPointID(UniverseID controllableid, size_t orderidx, uint32_t syncid, bool checkonly);",
    "void RemoveOrderSyncPointID(UniverseID controllableid, size_t orderidx);",
    "void ReleaseOrderSyncPointFromOrder(UniverseID controllableid, size_t idx);",
    "void SetSyncPointAutoReleaseFromOrder(UniverseID controllableid, size_t orderidx, bool all, bool any);",
    "void RemoveFleetUnit(FleetUnitID fleetunitid);",
    "void SetFleetUnitSubordinateGroupAssignment(FleetUnitID fleetunitid, int group, const char* assignment);",
    "void AddFleetUnitSubordinate(FleetUnitID fleetunitid, UniverseID subordinateid, FleetUnitID subordinatefleetunitid, int32_t subordinategroupid);",
    "void SetFleetUnitCommander(FleetUnitID fleetunitid, UniverseID commanderid, FleetUnitID commanderfleetunitid, int32_t subordinategroupid);",
    "void ReassignControllableToFleetUnit(UniverseID controllableid, FleetUnitID commanderfleetunitid, int32_t subordinategroupid);",
    "void StartResearch(const char* wareid, UniverseID researchmoduleid);"
};
static const char *const XO_FWD_KINDS[XO_FWD_N] = {
    "us",
    "ub",
    "uubib",
    "ubi",
    "us",
    "uusss",
    "uussb",
    "us",
    "ub",
    "us",
    "ub",
    "us",
    "ub",
    "uss",
    "usb",
    "ub",
    "uisb",
    "sbsu",
    "su",
    "us",
    "uf",
    "us",
    "u",
    "usi",
    "us",
    "us",
    "ub",
    "us",
    "us",
    "us",
    "us",
    "us",
    "u",
    "uus",
    "u",
    "u",
    "us",
    "ub",
    "uiup",
    "ui",
    "uu",
    "ubb",
    "ubu",
    "uibwi",
    "uiib",
    "ui",
    "ui",
    "uibb",
    "F",
    "Fis",
    "FuFi",
    "FuFi",
    "uFi",
    "su"
};
static const char XO_FWD_MODE[XO_FWD_N + 1] = "sssssssssssssssssssssssassaaaaaaaaaassssaaasssasddddda";
static const char XO_FWD_JOURNAL[XO_FWD_N + 1] = "-------------------------------------jj----jjj-jjjjjj-";

static void fwd_h_SetWeaponMode(xo_u64 weaponid, const char * mode)
{
    if (fwd_held((xo_u64)weaponid)) {
        xo_fwd_ev *e = fwd_begin(0);
        if (e) {
            e->v[0].u = (xo_u64)weaponid;
            fwd_text(e, 1, mode);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[0])(weaponid, mode);
}

static void fwd_h_SetWeaponArmed(xo_u64 weaponid, unsigned char arm)
{
    if (fwd_held((xo_u64)weaponid)) {
        xo_fwd_ev *e = fwd_begin(1);
        if (e) {
            e->v[0].u = (xo_u64)weaponid;
            e->v[1].u = arm ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, unsigned char))g_fwd.orig[1])(weaponid, arm);
}

static void fwd_h_SetWeaponGroup(xo_u64 defensibleid, xo_u64 weaponid, unsigned char primary, unsigned int groupidx, unsigned char value)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(2);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = (xo_u64)weaponid;
            e->v[2].u = primary ? 1 : 0;
            e->v[3].u = (xo_u64)(long long)groupidx;
            e->v[4].u = value ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, xo_u64, unsigned char, unsigned int, unsigned char))g_fwd.orig[2])(defensibleid, weaponid, primary, groupidx, value);
}

static void fwd_h_SetDefensibleActiveWeaponGroup(xo_u64 defensibleid, unsigned char primary, unsigned int groupidx)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(3);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = primary ? 1 : 0;
            e->v[2].u = (xo_u64)(long long)groupidx;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, unsigned char, unsigned int))g_fwd.orig[3])(defensibleid, primary, groupidx);
}

static unsigned char fwd_h_SetAmmoOfWeapon(xo_u64 weaponid, const char * newammomacro)
{
    if (fwd_held((xo_u64)weaponid)) {
        xo_fwd_ev *e = fwd_begin(4);
        if (e) {
            e->v[0].u = (xo_u64)weaponid;
            fwd_text(e, 1, newammomacro);
            fwd_commit();
        }
    }
    return ((unsigned char (*)(xo_u64, const char *))g_fwd.orig[4])(weaponid, newammomacro);
}

static void fwd_h_SetTurretGroupMode2(xo_u64 defensibleid, xo_u64 contextid, const char * path, const char * group, const char * mode)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(5);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = (xo_u64)contextid;
            fwd_text(e, 2, path);
            fwd_text(e, 3, group);
            fwd_text(e, 4, mode);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, xo_u64, const char *, const char *, const char *))g_fwd.orig[5])(defensibleid, contextid, path, group, mode);
}

static void fwd_h_SetTurretGroupArmed(xo_u64 defensibleid, xo_u64 contextid, const char * path, const char * group, unsigned char arm)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(6);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = (xo_u64)contextid;
            fwd_text(e, 2, path);
            fwd_text(e, 3, group);
            e->v[4].u = arm ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, xo_u64, const char *, const char *, unsigned char))g_fwd.orig[6])(defensibleid, contextid, path, group, arm);
}

static void fwd_h_SetAllTurretModes(xo_u64 defensibleid, const char * mode)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(7);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            fwd_text(e, 1, mode);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[7])(defensibleid, mode);
}

static void fwd_h_SetAllTurretsArmed(xo_u64 defensibleid, unsigned char arm)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(8);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = arm ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, unsigned char))g_fwd.orig[8])(defensibleid, arm);
}

static void fwd_h_SetAllMissileTurretModes(xo_u64 defensibleid, const char * mode)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(9);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            fwd_text(e, 1, mode);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[9])(defensibleid, mode);
}

static void fwd_h_SetAllMissileTurretsArmed(xo_u64 defensibleid, unsigned char arm)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(10);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = arm ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, unsigned char))g_fwd.orig[10])(defensibleid, arm);
}

static void fwd_h_SetAllNonMissileTurretModes(xo_u64 defensibleid, const char * mode)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(11);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            fwd_text(e, 1, mode);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[11])(defensibleid, mode);
}

static void fwd_h_SetAllNonMissileTurretsArmed(xo_u64 defensibleid, unsigned char arm)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(12);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = arm ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, unsigned char))g_fwd.orig[12])(defensibleid, arm);
}

static void fwd_h_SetDroneMode(xo_u64 defensibleid, const char * dronetype, const char * mode)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(13);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            fwd_text(e, 1, dronetype);
            fwd_text(e, 2, mode);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *, const char *))g_fwd.orig[13])(defensibleid, dronetype, mode);
}

static void fwd_h_SetDroneTypeArmed(xo_u64 defensibleid, const char * dronetype, unsigned char arm)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(14);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            fwd_text(e, 1, dronetype);
            e->v[2].u = arm ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *, unsigned char))g_fwd.orig[14])(defensibleid, dronetype, arm);
}

static void fwd_h_SetAllDronesArmed(xo_u64 defensibleid, unsigned char arm)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(15);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = arm ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, unsigned char))g_fwd.orig[15])(defensibleid, arm);
}

static void fwd_h_SetControllableFightRule(xo_u64 controllableid, int id, const char * listtype, unsigned char value)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(16);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)id;
            fwd_text(e, 2, listtype);
            e->v[3].u = value ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, int, const char *, unsigned char))g_fwd.orig[16])(controllableid, id, listtype, value);
}

static unsigned char fwd_h_SetDefaultResponseToSignalForControllable(const char * newresponse, unsigned char ask, const char * signalid, xo_u64 controllableid)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(17);
        if (e) {
            fwd_text(e, 0, newresponse);
            e->v[1].u = ask ? 1 : 0;
            fwd_text(e, 2, signalid);
            e->v[3].u = (xo_u64)controllableid;
            fwd_commit();
        }
    }
    return ((unsigned char (*)(const char *, unsigned char, const char *, xo_u64))g_fwd.orig[17])(newresponse, ask, signalid, controllableid);
}

static unsigned char fwd_h_ResetResponseToSignalForControllable(const char * signalid, xo_u64 controllableid)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(18);
        if (e) {
            fwd_text(e, 0, signalid);
            e->v[1].u = (xo_u64)controllableid;
            fwd_commit();
        }
    }
    return ((unsigned char (*)(const char *, xo_u64))g_fwd.orig[18])(signalid, controllableid);
}

static void fwd_h_SetShipStance(xo_u64 shipid, const char * stanceid)
{
    if (fwd_held((xo_u64)shipid)) {
        xo_fwd_ev *e = fwd_begin(19);
        if (e) {
            e->v[0].u = (xo_u64)shipid;
            fwd_text(e, 1, stanceid);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[19])(shipid, stanceid);
}

static void fwd_h_SetDefensibleLoadoutLevel(xo_u64 defensibleid, float value)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(20);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].d = (double)value;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, float))g_fwd.orig[20])(defensibleid, value);
}

static void fwd_h_SetFleetName(xo_u64 controllableid, const char * fleetname)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(21);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            fwd_text(e, 1, fleetname);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[21])(controllableid, fleetname);
}

static unsigned char fwd_h_RemoveCommander2(xo_u64 controllableid)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(22);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            fwd_commit();
        }
    }
    return ((unsigned char (*)(xo_u64))g_fwd.orig[22])(controllableid);
}

static unsigned char fwd_h_DropCargo(xo_u64 containerid, const char * wareid, unsigned int amount)
{
    if (fwd_held((xo_u64)containerid)) {
        xo_fwd_ev *e = fwd_begin(23);
        if (e) {
            e->v[0].u = (xo_u64)containerid;
            fwd_text(e, 1, wareid);
            e->v[2].u = (xo_u64)(long long)amount;
            fwd_commit();
        }
        return 1;
    }
    return ((unsigned char (*)(xo_u64, const char *, unsigned int))g_fwd.orig[23])(containerid, wareid, amount);
}

static void fwd_h_AddTradeWare(xo_u64 containerid, const char * wareid)
{
    if (fwd_held((xo_u64)containerid)) {
        xo_fwd_ev *e = fwd_begin(24);
        if (e) {
            e->v[0].u = (xo_u64)containerid;
            fwd_text(e, 1, wareid);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[24])(containerid, wareid);
}

static void fwd_h_RemoveTradeWare(xo_u64 containerid, const char * wareid)
{
    if (fwd_held((xo_u64)containerid)) {
        xo_fwd_ev *e = fwd_begin(25);
        if (e) {
            e->v[0].u = (xo_u64)containerid;
            fwd_text(e, 1, wareid);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[25])(containerid, wareid);
}

static unsigned char fwd_h_RequestDockAt(xo_u64 containerid, unsigned char checkonly)
{
    if (!checkonly && fwd_held((xo_u64)containerid)) {
        xo_fwd_ev *e = fwd_begin(26);
        if (e) {
            e->v[0].u = (xo_u64)containerid;
            e->v[1].u = checkonly ? 1 : 0;
            fwd_commit();
        }
        return 1;
    }
    return ((unsigned char (*)(xo_u64, unsigned char))g_fwd.orig[26])(containerid, checkonly);
}

static void fwd_h_LaunchSatellite(xo_u64 defensibleid, const char * satellitemacroname)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(27);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            fwd_text(e, 1, satellitemacroname);
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[27])(defensibleid, satellitemacroname);
}

static void fwd_h_LaunchNavBeacon(xo_u64 defensibleid, const char * navbeaconmacroname)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(28);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            fwd_text(e, 1, navbeaconmacroname);
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[28])(defensibleid, navbeaconmacroname);
}

static void fwd_h_LaunchResourceProbe(xo_u64 defensibleid, const char * resourceprobemacroname)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(29);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            fwd_text(e, 1, resourceprobemacroname);
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[29])(defensibleid, resourceprobemacroname);
}

static void fwd_h_LaunchMine(xo_u64 defensibleid, const char * minemacroname)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(30);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            fwd_text(e, 1, minemacroname);
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[30])(defensibleid, minemacroname);
}

static void fwd_h_LaunchLaserTower(xo_u64 defensibleid, const char * lasertowermacroname)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(31);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            fwd_text(e, 1, lasertowermacroname);
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[31])(defensibleid, lasertowermacroname);
}

static void fwd_h_DismantleWeaponMod(xo_u64 weaponid)
{
    if (fwd_held((xo_u64)weaponid)) {
        xo_fwd_ev *e = fwd_begin(32);
        if (e) {
            e->v[0].u = (xo_u64)weaponid;
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64))g_fwd.orig[32])(weaponid);
}

static void fwd_h_DismantleShieldMod(xo_u64 defensibleid, xo_u64 contextid, const char * group)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(33);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = (xo_u64)contextid;
            fwd_text(e, 2, group);
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64, xo_u64, const char *))g_fwd.orig[33])(defensibleid, contextid, group);
}

static void fwd_h_DismantleEngineMod(xo_u64 objectid)
{
    if (fwd_held((xo_u64)objectid)) {
        xo_fwd_ev *e = fwd_begin(34);
        if (e) {
            e->v[0].u = (xo_u64)objectid;
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64))g_fwd.orig[34])(objectid);
}

static void fwd_h_DismantleShipMod(xo_u64 shipid)
{
    if (fwd_held((xo_u64)shipid)) {
        xo_fwd_ev *e = fwd_begin(35);
        if (e) {
            e->v[0].u = (xo_u64)shipid;
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64))g_fwd.orig[35])(shipid);
}

static void fwd_h_SetComponentDescription(xo_u64 componentid, const char * desc)
{
    if (fwd_held((xo_u64)componentid)) {
        xo_fwd_ev *e = fwd_begin(36);
        if (e) {
            e->v[0].u = (xo_u64)componentid;
            fwd_text(e, 1, desc);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, const char *))g_fwd.orig[36])(componentid, desc);
}

static void fwd_h_SetFleetManagement(xo_u64 controllableid, unsigned char enable)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(37);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = enable ? 1 : 0;
            fwd_commit();
        }
    }
    else if (fwd_journaled((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(37);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = enable ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, unsigned char))g_fwd.orig[37])(controllableid, enable);
}

static void fwd_h_SetSubordinateGroupProtectedLocation(xo_u64 controllableid, int group, xo_u64 sectorid, xo_posrot offset)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(38);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)group;
            e->v[2].u = (xo_u64)sectorid;
            fwd_posrot(e, 3, &offset);
            fwd_commit();
        }
    }
    else if (fwd_journaled((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(38);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)group;
            e->v[2].u = (xo_u64)sectorid;
            fwd_posrot(e, 3, &offset);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, int, xo_u64, xo_posrot))g_fwd.orig[38])(controllableid, group, sectorid, offset);
}

static void fwd_h_ReleaseDetachedSubordinateGroup(xo_u64 controllableid, int group)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(39);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)group;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, int))g_fwd.orig[39])(controllableid, group);
}

static void fwd_h_PutShipIntoStorage(xo_u64 containerid, xo_u64 shipid)
{
    if (fwd_held((xo_u64)containerid)) {
        xo_fwd_ev *e = fwd_begin(40);
        if (e) {
            e->v[0].u = (xo_u64)containerid;
            e->v[1].u = (xo_u64)shipid;
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64, xo_u64))g_fwd.orig[40])(containerid, shipid);
}

static unsigned char fwd_h_TakeShipFromInternalStorage(xo_u64 shipid, unsigned char highpriority, unsigned char checkonly)
{
    if (!checkonly && fwd_held((xo_u64)shipid)) {
        xo_fwd_ev *e = fwd_begin(41);
        if (e) {
            e->v[0].u = (xo_u64)shipid;
            e->v[1].u = highpriority ? 1 : 0;
            e->v[2].u = checkonly ? 1 : 0;
            fwd_commit();
        }
        return 1;
    }
    return ((unsigned char (*)(xo_u64, unsigned char, unsigned char))g_fwd.orig[41])(shipid, highpriority, checkonly);
}

static unsigned char fwd_h_RequestShipFromInternalStorage2(xo_u64 shipid, unsigned char highpriority, xo_u64 refcomponentid)
{
    if (fwd_held((xo_u64)shipid)) {
        xo_fwd_ev *e = fwd_begin(42);
        if (e) {
            e->v[0].u = (xo_u64)shipid;
            e->v[1].u = highpriority ? 1 : 0;
            e->v[2].u = (xo_u64)refcomponentid;
            fwd_commit();
        }
        return 1;
    }
    return ((unsigned char (*)(xo_u64, unsigned char, xo_u64))g_fwd.orig[42])(shipid, highpriority, refcomponentid);
}

static void fwd_h_SetAllowedWeaponSystems(xo_u64 defensibleid, size_t orderidx, unsigned char usedefault, const xo_wsys * uiweaponsysteminfo, unsigned int numuiweaponsysteminfo)
{
    if (fwd_held((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(43);
        if (e) {
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = (xo_u64)(long long)orderidx;
            e->v[2].u = usedefault ? 1 : 0;
            fwd_wsys(e, uiweaponsysteminfo, (unsigned int)numuiweaponsysteminfo);
            e->v[4].u = (xo_u64)(long long)numuiweaponsysteminfo;
            fwd_commit();
        }
    }
    else if (fwd_journaled((xo_u64)defensibleid)) {
        xo_fwd_ev *e = fwd_begin(43);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)defensibleid;
            e->v[1].u = (xo_u64)(long long)orderidx;
            e->v[2].u = usedefault ? 1 : 0;
            fwd_wsys(e, uiweaponsysteminfo, (unsigned int)numuiweaponsysteminfo);
            e->v[4].u = (xo_u64)(long long)numuiweaponsysteminfo;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, size_t, unsigned char, const xo_wsys *, unsigned int))g_fwd.orig[43])(defensibleid, orderidx, usedefault, uiweaponsysteminfo, numuiweaponsysteminfo);
}

static unsigned char fwd_h_SetOrderSyncPointID(xo_u64 controllableid, size_t orderidx, unsigned int syncid, unsigned char checkonly)
{
    if (!checkonly && fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(44);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)orderidx;
            e->v[2].u = (xo_u64)(long long)syncid;
            e->v[3].u = checkonly ? 1 : 0;
            fwd_commit();
        }
    }
    else if (!checkonly && fwd_journaled((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(44);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)orderidx;
            e->v[2].u = (xo_u64)(long long)syncid;
            e->v[3].u = checkonly ? 1 : 0;
            fwd_commit();
        }
    }
    return ((unsigned char (*)(xo_u64, size_t, unsigned int, unsigned char))g_fwd.orig[44])(controllableid, orderidx, syncid, checkonly);
}

static void fwd_h_RemoveOrderSyncPointID(xo_u64 controllableid, size_t orderidx)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(45);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)orderidx;
            fwd_commit();
        }
    }
    else if (fwd_journaled((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(45);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)orderidx;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, size_t))g_fwd.orig[45])(controllableid, orderidx);
}

static void fwd_h_ReleaseOrderSyncPointFromOrder(xo_u64 controllableid, size_t idx)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(46);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)idx;
            fwd_commit();
        }
        return;
    }
    ((void (*)(xo_u64, size_t))g_fwd.orig[46])(controllableid, idx);
}

static void fwd_h_SetSyncPointAutoReleaseFromOrder(xo_u64 controllableid, size_t orderidx, unsigned char all, unsigned char any)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(47);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)orderidx;
            e->v[2].u = all ? 1 : 0;
            e->v[3].u = any ? 1 : 0;
            fwd_commit();
        }
    }
    else if (fwd_journaled((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(47);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)(long long)orderidx;
            e->v[2].u = all ? 1 : 0;
            e->v[3].u = any ? 1 : 0;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, size_t, unsigned char, unsigned char))g_fwd.orig[47])(controllableid, orderidx, all, any);
}

static void fwd_h_RemoveFleetUnit(xo_u64 fleetunitid)
{
    if (fwd_held_fu((xo_u64)fleetunitid)) {
        xo_fwd_ev *e = fwd_begin(48);
        if (e) {
            e->v[0].u = (xo_u64)fleetunitid;
            fwd_commit();
            return;
        }
    }
    else if (fwd_journaled((xo_u64)fleetunitid)) {
        xo_fwd_ev *e = fwd_begin(48);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)fleetunitid;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64))g_fwd.orig[48])(fleetunitid);
}

static void fwd_h_SetFleetUnitSubordinateGroupAssignment(xo_u64 fleetunitid, int group, const char * assignment)
{
    if (fwd_held_fu((xo_u64)fleetunitid)) {
        xo_fwd_ev *e = fwd_begin(49);
        if (e) {
            e->v[0].u = (xo_u64)fleetunitid;
            e->v[1].u = (xo_u64)(long long)group;
            fwd_text(e, 2, assignment);
            fwd_commit();
            return;
        }
    }
    else if (fwd_journaled((xo_u64)fleetunitid)) {
        xo_fwd_ev *e = fwd_begin(49);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)fleetunitid;
            e->v[1].u = (xo_u64)(long long)group;
            fwd_text(e, 2, assignment);
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, int, const char *))g_fwd.orig[49])(fleetunitid, group, assignment);
}

static void fwd_h_AddFleetUnitSubordinate(xo_u64 fleetunitid, xo_u64 subordinateid, xo_u64 subordinatefleetunitid, int subordinategroupid)
{
    if (fwd_held_fu((xo_u64)fleetunitid)) {
        xo_fwd_ev *e = fwd_begin(50);
        if (e) {
            e->v[0].u = (xo_u64)fleetunitid;
            e->v[1].u = (xo_u64)subordinateid;
            e->v[2].u = (xo_u64)subordinatefleetunitid;
            e->v[3].u = (xo_u64)(long long)subordinategroupid;
            fwd_commit();
            return;
        }
    }
    else if (fwd_journaled((xo_u64)fleetunitid)) {
        xo_fwd_ev *e = fwd_begin(50);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)fleetunitid;
            e->v[1].u = (xo_u64)subordinateid;
            e->v[2].u = (xo_u64)subordinatefleetunitid;
            e->v[3].u = (xo_u64)(long long)subordinategroupid;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, xo_u64, xo_u64, int))g_fwd.orig[50])(fleetunitid, subordinateid, subordinatefleetunitid, subordinategroupid);
}

static void fwd_h_SetFleetUnitCommander(xo_u64 fleetunitid, xo_u64 commanderid, xo_u64 commanderfleetunitid, int subordinategroupid)
{
    if (fwd_held_fu((xo_u64)fleetunitid)) {
        xo_fwd_ev *e = fwd_begin(51);
        if (e) {
            e->v[0].u = (xo_u64)fleetunitid;
            e->v[1].u = (xo_u64)commanderid;
            e->v[2].u = (xo_u64)commanderfleetunitid;
            e->v[3].u = (xo_u64)(long long)subordinategroupid;
            fwd_commit();
            return;
        }
    }
    else if (fwd_journaled((xo_u64)fleetunitid)) {
        xo_fwd_ev *e = fwd_begin(51);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)fleetunitid;
            e->v[1].u = (xo_u64)commanderid;
            e->v[2].u = (xo_u64)commanderfleetunitid;
            e->v[3].u = (xo_u64)(long long)subordinategroupid;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, xo_u64, xo_u64, int))g_fwd.orig[51])(fleetunitid, commanderid, commanderfleetunitid, subordinategroupid);
}

static void fwd_h_ReassignControllableToFleetUnit(xo_u64 controllableid, xo_u64 commanderfleetunitid, int subordinategroupid)
{
    if (fwd_held((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(52);
        if (e) {
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)commanderfleetunitid;
            e->v[2].u = (xo_u64)(long long)subordinategroupid;
            fwd_commit();
            return;
        }
    }
    else if (fwd_journaled((xo_u64)controllableid)) {
        xo_fwd_ev *e = fwd_begin(52);
        if (e) {
            e->j = 1;
            e->v[0].u = (xo_u64)controllableid;
            e->v[1].u = (xo_u64)commanderfleetunitid;
            e->v[2].u = (xo_u64)(long long)subordinategroupid;
            fwd_commit();
        }
    }
    ((void (*)(xo_u64, xo_u64, int))g_fwd.orig[52])(controllableid, commanderfleetunitid, subordinategroupid);
}

static void fwd_h_StartResearch(const char * wareid, xo_u64 researchmoduleid)
{
    if (fwd_held((xo_u64)researchmoduleid)) {
        xo_fwd_ev *e = fwd_begin(53);
        if (e) {
            fwd_text(e, 0, wareid);
            e->v[1].u = (xo_u64)researchmoduleid;
            fwd_commit();
        }
        return;
    }
    ((void (*)(const char *, xo_u64))g_fwd.orig[53])(wareid, researchmoduleid);
}

static void *const XO_FWD_HOOKS[XO_FWD_N] = {
    (void *)fwd_h_SetWeaponMode,
    (void *)fwd_h_SetWeaponArmed,
    (void *)fwd_h_SetWeaponGroup,
    (void *)fwd_h_SetDefensibleActiveWeaponGroup,
    (void *)fwd_h_SetAmmoOfWeapon,
    (void *)fwd_h_SetTurretGroupMode2,
    (void *)fwd_h_SetTurretGroupArmed,
    (void *)fwd_h_SetAllTurretModes,
    (void *)fwd_h_SetAllTurretsArmed,
    (void *)fwd_h_SetAllMissileTurretModes,
    (void *)fwd_h_SetAllMissileTurretsArmed,
    (void *)fwd_h_SetAllNonMissileTurretModes,
    (void *)fwd_h_SetAllNonMissileTurretsArmed,
    (void *)fwd_h_SetDroneMode,
    (void *)fwd_h_SetDroneTypeArmed,
    (void *)fwd_h_SetAllDronesArmed,
    (void *)fwd_h_SetControllableFightRule,
    (void *)fwd_h_SetDefaultResponseToSignalForControllable,
    (void *)fwd_h_ResetResponseToSignalForControllable,
    (void *)fwd_h_SetShipStance,
    (void *)fwd_h_SetDefensibleLoadoutLevel,
    (void *)fwd_h_SetFleetName,
    (void *)fwd_h_RemoveCommander2,
    (void *)fwd_h_DropCargo,
    (void *)fwd_h_AddTradeWare,
    (void *)fwd_h_RemoveTradeWare,
    (void *)fwd_h_RequestDockAt,
    (void *)fwd_h_LaunchSatellite,
    (void *)fwd_h_LaunchNavBeacon,
    (void *)fwd_h_LaunchResourceProbe,
    (void *)fwd_h_LaunchMine,
    (void *)fwd_h_LaunchLaserTower,
    (void *)fwd_h_DismantleWeaponMod,
    (void *)fwd_h_DismantleShieldMod,
    (void *)fwd_h_DismantleEngineMod,
    (void *)fwd_h_DismantleShipMod,
    (void *)fwd_h_SetComponentDescription,
    (void *)fwd_h_SetFleetManagement,
    (void *)fwd_h_SetSubordinateGroupProtectedLocation,
    (void *)fwd_h_ReleaseDetachedSubordinateGroup,
    (void *)fwd_h_PutShipIntoStorage,
    (void *)fwd_h_TakeShipFromInternalStorage,
    (void *)fwd_h_RequestShipFromInternalStorage2,
    (void *)fwd_h_SetAllowedWeaponSystems,
    (void *)fwd_h_SetOrderSyncPointID,
    (void *)fwd_h_RemoveOrderSyncPointID,
    (void *)fwd_h_ReleaseOrderSyncPointFromOrder,
    (void *)fwd_h_SetSyncPointAutoReleaseFromOrder,
    (void *)fwd_h_RemoveFleetUnit,
    (void *)fwd_h_SetFleetUnitSubordinateGroupAssignment,
    (void *)fwd_h_AddFleetUnitSubordinate,
    (void *)fwd_h_SetFleetUnitCommander,
    (void *)fwd_h_ReassignControllableToFleetUnit,
    (void *)fwd_h_StartResearch
};
