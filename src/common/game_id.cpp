#include "common/game_id.h"

namespace md {

namespace {
struct KnownGame {
    GameId id;
    const char* name;
    const char* sha256;
};

// Verified dumps only. Add a row when a new game is brought up; see
// docs/COMPATIBILITY.md for what each profile enables.
constexpr KnownGame kKnownGames[] = {
    {GameId::ShinobiIII, "Shinobi III: Return of the Ninja Master",
     "e0c50ed80fa1b75325344c2260a26841936d077e2ae1689c2522e3cc484739e3"},
    {GameId::Sonic1, "Sonic the Hedgehog",
     "1b7f6635bd713f37f3c2f44f302b872c2e3c5f56e63637918dad4637146900fd"},
    {GameId::Sonic2, "Sonic the Hedgehog 2",
     "07329f4561044a504923eb0742894485c61fc42ebb0891eebff247ca2e086d61"},
    {GameId::Sonic3, "Sonic the Hedgehog 3",
     "d6404843c5ba32486f4c8c744acb7e1932069376960d886b1de37969787d3f9c"},
    {GameId::SonicKnuckles, "Sonic & Knuckles",
     "6e12e6b33c26ebfcd0be433251d21cf6284eafe9f71b027bda3767ae59affec1"},
    {GameId::GoldenAxe, "Golden Axe",
     "75613dde5ae0cc9d16ed5110c3e353bf73f1fabc5656af6165deecd93585df4b"},
    // Japanese dump (GM 00054018-00), same code/menu addresses as above.
    {GameId::GoldenAxe, "Golden Axe",
     "f141e79401280c89eb2ce49f9130d15250c68ae590ff6d5546fc19b493d07905"},
    {GameId::GoldenAxe2, "Golden Axe II",
     "5fb310a3b4f25121d4340ad9e7d1ca8a305032d74a6a14b151d6911e41dd1005"},
    {GameId::GoldenAxe3, "Golden Axe III",
     "9b6794865f9af5f45c1fbe5bbb74b248dda3c7042203bd2b0a7ce07a686c8f82"},
    {GameId::ThreeNinjasKickBack, "3 Ninjas Kick Back",
     "8cfdc448d06259ade9390aead7b997872f99bf88a89e4b247d8ccb4ce180f70b"},
};
} // namespace

GameId identifyGame(const std::string& sha256) {
    std::string lower;
    lower.reserve(sha256.size());
    for (char c : sha256)
        lower.push_back(c >= 'A' && c <= 'F' ? static_cast<char>(c - 'A' + 'a') : c);
    for (const KnownGame& game : kKnownGames)
        if (lower == game.sha256) return game.id;
    return GameId::Unknown;
}

const char* gameIdName(GameId id) {
    for (const KnownGame& game : kKnownGames)
        if (game.id == id) return game.name;
    return "Unknown";
}

} // namespace md
