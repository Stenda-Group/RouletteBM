// What each mission holds, as RouletteBM records it (tools/roulette_missions.py writes this file).
const Builtin BUILTIN[] = {
    {"M00", "Death of a Showman",
     "target\tCharacters!SwingKing!MrSwingKing_01\tMr swing king\n"
     "disguise\tChemist\tChemist\t\t1\n"},
    {"M01", "A Vintage Year",
     "target\tCharacters!Special_characters!DonChilean\tDon chilean\n"
     "target\tCharacters!Special_characters!DonChileanSon\tDon chilean son\n"
     "disguise\tDrugLabWorker\tDrug lab worker\t\t1\n"
     "disguise\tTVCrewMale\tTV crew male\t\t1\n"
     "disguise\tChileanGuard\tChilean guard\t\t1\n"
     "disguise\tSoldierChileanMilitia\tSoldier chilean militia\t\t1\n"},
    {"M03", "Curtains Down",
     "target\tSpecials!Ambassador!Ambassador\tAmbassador\n"
     "target\tSpecials!OperaSinger!OperaSinger\tOpera singer\n"
     "disguise\tGuardOpera\tGuard opera\t\t1\n"
     "disguise\tOperaWorker\tOpera worker\t\t1\n"
     "disguise\tBodyGuard\tBody guard\t\t1\n"
     "disguise\tCarpenter\tCarpenter\t\t1\n"
     "disguise\tOperaActor\tOpera actor\t\t1\n"},
    {"M04", "Flatline",
     "target\tActors!Specials!Target1_Fat!Target1\tTarget 1\n"
     "target\tActors!Specials!Target2_Small!Target2\tTarget 2\n"
     "target\tActors!Specials!Target3_Tall!Target3\tTarget 3\n"
     "disguise\tWarden\tWarden\t\t1\n"
     "disguise\tGuardHospitalMale\tGuard hospital male\t\t1\n"
     "disguise\tCivilianPatientMale\tCivilian patient male\t\t1\n"
     "disguise\tBodyguardPatient\tBodyguard patient\t\t1\n"
     "disguise\tTherapist\tTherapist\t\t1\n"},
    {"M05", "A New Life",
     "target\tCharacters!Specials!Witness\tWitness\n"
     "disguise\tBodyguardFBI\tBodyguard FBI\t\t1\n"
     "disguise\tCatererMale\tCaterer male\t\t1\n"
     "disguise\tClown\tClown\t\t1\n"
     "disguise\tPoolCleaner\tPool cleaner\t\t1\n"
     "disguise\tGarbageMan\tGarbage man\t\t1\n"},
    {"M06", "The Murder of Crows",
     "target\tTargets!AssassinCostumeFemale_01!AssassinFemale_01\tAssassin female\n"
     "target\tTargets!AssassinCostumeMale_01!AssassinMale_01\tAssassin male\n"
     "target\tTargets!AssassinLeader!AssassinLeader_01\tAssassin leader\n"
     "disguise\tPoliceMale\tPolice male\t\t1\n"
     "disguise\tAssassinCostumeMale_Yellow_Guards\tAssassin costume male yellow guards\t\t1\n"
     "disguise\tAssassinCostumeMale_Red_DeliveryGuy\tAssassin costume male red delivery guy\t\t1\n"
     "disguise\tPartyGuestMale_Blues\tParty guest male blues\t\t1\n"
     "disguise\tWaiter\tWaiter\t\t1\n"
     "disguise\tChef\tChef\t\t1\n"
     "disguise\tPartyGuestMale_Salsa\tParty guest male salsa\t\t1\n"
     "disguise\tPartyGuestMale_Rock\tParty guest male rock\t\t1\n"
     "disguise\tAssassinCostumeMale_Purple_Raymond\tAssassin costume male purple raymond\tTargets!AssassinCostumeMale_01!AssassinMale_01\t0\n"},
    {"M02", "You Better Watch Out...",
     "target\tActors!Specials!PornBoss!PornBoss_01\tPorn boss\n"
     "target\tActors!Specials!GovenorSon!GovenorSon_01\tGovenor son\n"
     "disguise\tBodyguard\tBodyguard\t\t1\n"
     "disguise\tBodyguardXMas\tBodyguard x mas\t\t1\n"
     "disguise\tWaiter\tWaiter\t\t1\n"
     "disguise\tPhotographerMale\tPhotographer male\t\t1\n"
     "disguise\tSanta\tSanta\t\t1\n"
     "disguise\tGuestMale_VIP\tGuest male VIP\t\t1\n"
     "disguise\tGuestMale\tGuest male\t\t1\n"},
    {"M08", "Death on the Mississippi",
     "target\tGangMembers!3rdDeckInside!BoatGangMember_06_Kissing!BoatGangMember_06\tBoat gang member\n"
     "target\tGangMembers!6thDeckInside!BoatGangBoss_01!BoatGangBoss_01\tBoat gang boss\n"
     "disguise\tCivilianPartyGuestMale\tCivilian party guest male\t\t1\n"
     "disguise\tCrewSailor\tCrew sailor\t\t1\n"
     "disguise\tWaiterGator\tWaiter gator\t\t1\n"
     "disguise\tWaiterVIP\tWaiter VIP\t\t1\n"
     "disguise\tCrewEngine\tCrew engine\t\t1\n"},
    {"M09", "Till Death Do Us Part",
     "target\tTargets!WeddingGangBoss_01\tWedding gang boss\n"
     "target\tTargets!CrabGangGroom_01\tCrab gang groom\n"
     "disguise\tEliteWeddingGangMember\tElite wedding gang member\t\t1\n"
     "disguise\tCatererMale\tCaterer male\t\t1\n"
     "disguise\tCivilianRedneckGuestMale\tCivilian redneck guest male\t\t1\n"
     "disguise\tPriestRedneck\tPriest redneck\t\t1\n"},
    {"M10", "A House of Cards",
     "target\tActors!Specials!Sheik\tSheik\n"
     "target\tActors!Specials!Afrikaaner\tAfrikaaner\n"
     "target\tActors!Specials!Scientist\tScientist\n"
     "disguise\tCasinoStaffMale\tCasino staff male\t\t1\n"
     "disguise\tGuardCasinoMale\tGuard casino male\t\t1\n"
     "disguise\tBodyguardSheik\tBodyguard sheik\t\t1\n"
     "disguise\tAfrikaaner\tAfrikaaner\tActors!Specials!Afrikaaner\t0\n"},
    {"M11", "A Dance with the Devil",
     "target\tSpecials!PartyGirlAssassin!PartyGirlAssassin\tParty girl assassin\n"
     "target\tSpecials!CIAAgent!CIAAgent\tCIA agent\n"
     "target\tSpecials!BartenderAssassin!BartenderAssassin\tBartender assassin\n"
     "target\tSpecials!PartyArranger!PartyArranger_01\tParty arranger\n"
     "disguise\tGuestMale_CIA\tGuest male CIA\tSpecials!CIAAgent!CIAAgent\t0\n"
     "disguise\tGuestMale_Hell\tGuest male hell\t\t1\n"
     "disguise\tPartyGuard\tParty guard\t\t1\n"
     "disguise\tOfficeSecurity\tOffice security\t\t1\n"
     "disguise\tStaff_Chef\tStaff chef\t\t1\n"
     "disguise\tStaff_Waiter\tStaff waiter\t\t1\n"
     "disguise\tGuestMale_Heaven\tGuest male heaven\t\t1\n"},
    {"M12", "Amendment XXV",
     "target\tTargets!AlbinoAssassin!AssassinAlbino_01\tAssassin albino\n"
     "target\tTargets!MrX!MrX_01\tMr x\n"
     "disguise\tJanitor\tJanitor\tTargets!AlbinoAssassin!AssassinAlbino_01\t1\n"
     "disguise\tOfficeStaffSeniorMale\tOffice staff senior male\t\t1\n"
     "disguise\tCarpenter\tCarpenter\t\t1\n"
     "disguise\tMuseumStaffMale\tMuseum staff male\t\t1\n"
     "disguise\tBodyguardSecretService\tBodyguard secret service\t\t1\n"
     "disguise\tSoldierUSMarine\tSoldier US marine\t\t1\n"},
    {"M13", "Requiem",
     "target\tWheelChairGay!WheelchairGuy_01\tWheelchair guy\n"},
};
