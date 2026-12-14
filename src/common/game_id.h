#pragma once
// Known-game identification by ROM SHA-256.
//
// Per-game behaviour (game mods, compatibility quirks) must be keyed on the
// ROM hash rather than the file name, so a renamed or relocated ROM still gets
// the right treatment and an unknown ROM never gets hooks meant for another
// game.
#include <string>

namespace md {

enum class GameId {
    Unknown,
    ShinobiIII,
    Sonic1,
    Sonic2,
    Sonic3,
    SonicKnuckles,
    GoldenAxe,
    GoldenAxe2,
    GoldenAxe3,
    ThreeNinjasKickBack,
    StreetsOfRage,
    StreetsOfRage2,
    StreetsOfRage3,
    ContraHardCorps,
    GunstarHeroes,
    PhantasyStar2,
    PhantasyStar3,
    PhantasyStar4,
    MortalKombat,
    MortalKombat2,
    MortalKombat3,
    RevengeOfShinobi,
    ShiningForce,
    ShiningForce2,
    StreetFighter2Turbo,
    StreetFighter2CE,
    SuperStreetFighter2,
    Ton16,
    RhythmLand,
    SixPak,
    AttackSub688,
    Casino777,
    AladdinFinalCut,
    AlexKiddEnchantedCastle,
    Alien3,
    CastlevaniaBloodlines,
    SidePocket,
    Aladdin,
    Caliber50,
    CannonFodder,
    CaptainPlanet,
    CaptainAmericaAndTheAvengers,
    CalRipkenJrBaseball,
    CaliforniaGames,
    CaesarsPalace,
    WorldCupSoccer,
    Zoop,
    Zool,
    WizNLiz,
    MonsterWorld4,
    WwfSuperWrestlemania,
    WorldSeriesBaseball96,
    YsIII,
    VrTroopers,
    WarriorOfRome2,
    NhlpaHockey93,
    SylvesterAndTweetyInCageyCapers,
    Populous2,
    ToyStory,
    SuperThunderBlade,
    RbiBaseball3,
    PowerMonger,
    ToeJamAndEarl2,
    SportsTalkBaseball,
    NinjaBuraiDensetsu,
    XMen2CloneWars,
    XMen,
    UnchartedWatersNewHorizons,
    MaximumCarnage,
    JellyBoy,
    MathBlasterEpisode1,
    CrueBall,
    RentAHero,
    ArtOfFighting,
    PacificTheaterOfOperations,
    AerobizSupersonic,
    NakajimaSatoruF1GrandPrix,
    NakajimaF1SuperLicense,
    DragonsRevenge,
    CastleOfIllusion,
    AResshaDeGyoukouMD,
    SlamDunk,
    NakajimaF1Hero,
};

// Returns the known game matching `sha256` (64 lowercase hex characters), or
// GameId::Unknown.
GameId identifyGame(const std::string& sha256);

// Human-readable name, "Unknown" for unrecognised ROMs.
const char* gameIdName(GameId id);

} // namespace md
