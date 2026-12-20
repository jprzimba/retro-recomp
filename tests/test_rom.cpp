#include "test_framework.h"
#include "test_util.h"
#include "common/paths.h"
#include "core/megadrive/game_id.h"
#include "core/megadrive/recompiler/m68k/analysis.h"
#include "core/megadrive/runtime/machine.h"
#include <filesystem>
#include <fstream>
#include <cctype>

using namespace RetroRecomp;

TEST(rom_validation_synthetic) {
    std::vector<u8> data(0x400, 0);
    std::memcpy(data.data() + 0x100, "SEGA GENESIS    ", 16);
    data[0x100 + 0x10] = ' '; // not needed, just ensure header area is sane
    RomHeader header;
    std::string err;
    // Reset vector points into the image and stack pointer is in RAM.
    RetroRecomp::writeBE32(data.data() + 0, 0x00FF0000);
    RetroRecomp::writeBE32(data.data() + 4, 0x00000200);
    RetroRecomp::writeBE16(data.data() + 0x18E, computeRomChecksum(data));
    EXPECT_TRUE(validateRom(data, header, err));
    EXPECT_TRUE(header.valid);
    EXPECT_EQ(header.checksum, computeRomChecksum(data));

    std::vector<u8> bad(0x100, 0);
    EXPECT_FALSE(validateRom(bad, header, err));
}

TEST(rom_validation_headerless_image) {
    // Zany Golf's dump has no SEGA signature at $100 (executable code
    // lives there) yet boots in Kega Fusion: the signature is header
    // metadata the hardware never checks, so a headerless image with
    // sane vectors must validate (with the fields left blank), while
    // a bogus reset vector still rejects.
    std::vector<u8> data(0x1000, 0x4E);
    RetroRecomp::writeBE32(data.data() + 0, 0x00FF0000);
    RetroRecomp::writeBE32(data.data() + 4, 0x00000200);
    RomHeader header;
    std::string err;
    EXPECT_TRUE(validateRom(data, header, err));
    EXPECT_TRUE(header.valid);
    EXPECT_TRUE(header.systemName.empty());

    RetroRecomp::writeBE32(data.data() + 4, 0x00000999); // odd + beyond code area
    data.resize(0x400);
    EXPECT_FALSE(validateRom(data, header, err));

    // Headerless C&E dumps (Aq Renkan Awa) put their reset/init stub at
    // $100; the vector table ends at $0FF and hardware starts there.
    std::vector<u8> ce(0x1000, 0x4E);
    RetroRecomp::writeBE32(ce.data() + 0, 0x00FFFFFE);
    RetroRecomp::writeBE32(ce.data() + 4, 0x00000100);
    ce[0x100] = 0x70; ce[0x101] = 0x01; // MOVEQ #1,D0
    ce[0x102] = 0x4E; ce[0x103] = 0x75; // RTS
    EXPECT_TRUE(validateRom(ce, header, err));
    EXPECT_TRUE(header.valid);
    Rom rom;
    rom.data = ce;
    rom.fileName = "headerless.bin";
    const auto analysis = m68k::analyzeRom(rom);
    EXPECT_TRUE(analysis.ok);
    EXPECT_TRUE(analysis.error.empty());
    EXPECT_EQ(analysis.entryPoint, 0x100u);
    EXPECT_TRUE(analysis.codeBytes >= 4u);
}

TEST(console_version_reports_export_pal_for_europe_header) {
    // The version register's bit 7 means "overseas" and bit 6 means "PAL":
    // Europe-only cartridges (region E) expect 0xC0, not the invalid
    // domestic-PAL value 0x40. ATP Tour Championship halts on the PAL/French
    // SECAM notice unless it reads 0xC0.
    auto makeRom = [](const char* region) {
        std::vector<u8> data(0x400, 0x00);
        std::memcpy(data.data() + 0x100, "SEGA MEGA DRIVE ", 16);
        RetroRecomp::writeBE32(data.data() + 0, 0x00FFFF00);
        RetroRecomp::writeBE32(data.data() + 4, 0x00000200);
        std::memset(data.data() + 0x200, 0x4E, 4); // NOPs
        std::memcpy(data.data() + 0x1F0, region, std::strlen(region));
        RetroRecomp::writeBE16(data.data() + 0x18E, computeRomChecksum(data));
        return data;
    };
    auto versionFor = [&](const char* region) {
        Machine m;
        std::string err;
        if (!m.loadRomFromMemory(makeRom(region), "region_test.bin", err))
            throw std::runtime_error(err);
        if (!m.start(err)) throw std::runtime_error(err);
        return m.bus().version();
    };
    EXPECT_EQ(static_cast<int>(versionFor("E")), 0xC0);
    EXPECT_EQ(static_cast<int>(versionFor("U")), 0x80);
    EXPECT_EQ(static_cast<int>(versionFor("J")), 0x00);

    Machine m;
    std::string err;
    EXPECT_TRUE(m.loadRomFromMemory(makeRom("E"), "region_test.bin", err));
    EXPECT_TRUE(m.start(err));
    EXPECT_TRUE(m.bus().vdp().pal());
    EXPECT_EQ(static_cast<int>(m.bus().read8(0xA10001)), 0xC0);
}

TEST(rom_smd_image_converts_to_raw) {
    // SMD dumps (512-byte header, 16 KB blocks with odd bytes first) load
    // as the raw image, so hashing/GameId match the .bin/.md dump.
    std::vector<u8> raw(0x4000, 0);
    for (size_t i = 0; i < raw.size(); ++i) raw[i] = static_cast<u8>(i * 31 + 7);
    RetroRecomp::writeBE32(raw.data() + 0, 0x00FF0000);
    RetroRecomp::writeBE32(raw.data() + 4, 0x00000200);
    std::memcpy(raw.data() + 0x100, "SEGA MEGA DRIVE ", 16);
    RetroRecomp::writeBE16(raw.data() + 0x18E, computeRomChecksum(raw));

    auto toSmd = [&raw](bool signature) {
        std::vector<u8> smd(512, 0);
        if (signature) {
            smd[8] = 0xAA;
            smd[9] = 0xBB;
        }
        smd.resize(512 + raw.size());
        const size_t half = raw.size() / 2;
        for (size_t i = 0; i < half; ++i) {
            smd[512 + i] = raw[i * 2 + 1];        // odd bytes first
            smd[512 + half + i] = raw[i * 2];     // then even bytes
        }
        return smd;
    };

    Rom bySignature;
    EXPECT_TRUE(bySignature.loadFromMemory(toSmd(true), "game.bin"));
    EXPECT_TRUE(bySignature.data == raw);
    EXPECT_TRUE(bySignature.header.valid);
    EXPECT_EQ(bySignature.header.checksum, computeRomChecksum(raw));

    Rom byExtension;
    EXPECT_TRUE(byExtension.loadFromMemory(toSmd(false), "game.smd"));
    EXPECT_TRUE(byExtension.data == raw);

    Rom plain;
    EXPECT_TRUE(plain.loadFromMemory(raw, "game.bin"));
    EXPECT_TRUE(bySignature.sha256 == plain.sha256);
}

TEST(rom_snes_copier_image_with_smd_marker_is_not_deinterleaved) {
    // Super Mario World's .smc copier header starts with the SMD $AABB
    // marker at offset 8, which used to make Rom::load deinterleave the whole
    // SNES image into garbage (and then crash the launcher when the SNES
    // container rejected it). An image with a valid SNES internal header is
    // never an interleaved Mega Drive dump, so it must load byte-for-byte.
    std::vector<u8> file(512 + 0x8000, 0);
    file[8] = 0xAA;
    file[9] = 0xBB;
    const size_t h = 512 + 0x7FC0;
    std::memcpy(file.data() + h, "SFC COPIER TEST", 15);
    file[h + 0x15] = 0x20; // LoROM map byte (bit5 set, low nibble 0)
    file[h + 0x1C] = 0x34; // complement $1234 (little-endian)
    file[h + 0x1D] = 0x12;
    file[h + 0x1E] = 0xCB; // checksum $EDCB -> pair XORs to $FFFF
    file[h + 0x1F] = 0xED;
    file[h + 0x3C] = 0x00; // emulation reset vector $0100 (aligned, in range)
    file[h + 0x3D] = 0x01;

    Rom rom;
    EXPECT_TRUE(rom.loadFromMemory(file, "smw.smc"));
    EXPECT_TRUE(rom.data == file);
    EXPECT_EQ(rom.data[512 + 0x7FD5], 0x20);
}

TEST(header_name_shift_jis_decodes) {
    // Japanese dumps carry Shift-JIS names in the header; decoding them
    // as UTF-8 mojibakes the window title.
    const std::string sjis =
        "\x82\x66\x82\x6E\x82\x6B\x82\x63\x82\x64\x82\x6D\x81\x40"
        "\x82\x60\x82\x77\x82\x64\x81\x40\x81\x40\x81\x40"; // fullwidth name + padding
    std::wstring wide = headerNameToWide(sjis);
    EXPECT_FALSE(wide.empty());
    EXPECT_EQ(wide.empty() ? 0 : wide[0], 0xFF27); // fullwidth G
    // Fullwidth spaces collapse to one ASCII space; padding is trimmed.
    EXPECT_TRUE(wide == L"\uFF27\uFF2F\uFF2C\uFF24\uFF25\uFF2E "
                         L"\uFF21\uFF38\uFF25");
    EXPECT_TRUE(headerNameToWide("Golden Axe") == L"Golden Axe");
    EXPECT_TRUE(headerNameToWide(std::string("\xFF\xFF", 2)).empty());
}

TEST(rom_shinobi_iii_present) {
    std::string path = joinPath(findProjectRoot(), "Shinobi III.bin");
    if (!std::filesystem::exists(toWide(path))) {
        std::printf("  (Shinobi III.bin not present; ROM-specific test skipped)\n");
        return;
    }
    Rom rom;
    EXPECT_TRUE(rom.load(path));
    EXPECT_EQ(rom.size(), 1048576u);
    EXPECT_EQ(rom.sha256.size(), 64u);
    EXPECT_TRUE(rom.header.valid);
    EXPECT_EQ(rom.header.checksum, rom.checksumComputed);
    EXPECT_EQ(rom.read32(4), 0x00000320u);
    std::string both = rom.header.domesticName + " " + rom.header.internationalName;
    for (char& c : both) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    EXPECT_TRUE(both.find("shinobi") != std::string::npos);
}

TEST(game_identity_is_keyed_on_sha256) {
    // Per-game behaviour (native mods, quirks) is gated on the ROM hash so a
    // renamed file still gets the right treatment and unknown ROMs never get
    // hooks meant for another game.
    EXPECT_TRUE(identifyGame("e0c50ed80fa1b75325344c2260a26841936d077e2ae1689c2522e3cc484739e3") ==
                GameId::ShinobiIII);
    EXPECT_TRUE(identifyGame("1b7f6635bd713f37f3c2f44f302b872c2e3c5f56e63637918dad4637146900fd") ==
                GameId::Sonic1);
    EXPECT_TRUE(identifyGame("07329f4561044a504923eb0742894485c61fc42ebb0891eebff247ca2e086d61") ==
                GameId::Sonic2);
    EXPECT_TRUE(identifyGame("d6404843c5ba32486f4c8c744acb7e1932069376960d886b1de37969787d3f9c") ==
                GameId::Sonic3);
    EXPECT_TRUE(identifyGame("6e12e6b33c26ebfcd0be433251d21cf6284eafe9f71b027bda3767ae59affec1") ==
                GameId::SonicKnuckles);
    EXPECT_TRUE(identifyGame("75613dde5ae0cc9d16ed5110c3e353bf73f1fabc5656af6165deecd93585df4b") ==
                GameId::GoldenAxe);
    EXPECT_TRUE(identifyGame("5fb310a3b4f25121d4340ad9e7d1ca8a305032d74a6a14b151d6911e41dd1005") ==
                GameId::GoldenAxe2);
    EXPECT_TRUE(identifyGame("9b6794865f9af5f45c1fbe5bbb74b248dda3c7042203bd2b0a7ce07a686c8f82") ==
                GameId::GoldenAxe3);
    EXPECT_TRUE(identifyGame("8cfdc448d06259ade9390aead7b997872f99bf88a89e4b247d8ccb4ce180f70b") ==
                GameId::ThreeNinjasKickBack);
    EXPECT_TRUE(identifyGame("dd44f120446654bb91c448762f3e0cd0d9b034f35d0e3266a4dc34402ada95c0") ==
                GameId::StreetsOfRage);
    EXPECT_TRUE(identifyGame("4a314edbfee92282850fe95c4c764921916efd9d3c2277fdec2581279b1369b1") ==
                GameId::StreetsOfRage2);
    EXPECT_TRUE(identifyGame("c29f54a1f4aa65e5d2494b9e0b7da66a298fdc35e09e604acac315b5e9aaed7b") ==
                GameId::StreetsOfRage3);
    EXPECT_TRUE(identifyGame("f8feee8e3f2768bec97419c3b278a87827e248fa4d5ae35a1af46a14366c6856") ==
                GameId::ContraHardCorps);
    EXPECT_TRUE(identifyGame("f177810ce614be21c1a9214c0ca4d8f8d357b04a497c02fae185e4b2f97b6b87") ==
                GameId::GunstarHeroes);
    EXPECT_TRUE(identifyGame("a0bd97f5aaa67301923ccc367511606bd3471ea9542919165311d4a23a2b696b") ==
                GameId::PhantasyStar2);
    EXPECT_TRUE(identifyGame("cb837a2b10b8d219d844a55d8ec25581a57152f5ee8361ab62389354170a21d5") ==
                GameId::PhantasyStar3);
    EXPECT_TRUE(identifyGame("511f35cc11f88316f8b8940e28ab298bd75a4da193672a80172884d6eb913b6a") ==
                GameId::PhantasyStar4);
    EXPECT_TRUE(identifyGame("658547d3115c52f165a269099a9f7eaf66e5303a5004abf4a8774bcce6565bd2") ==
                GameId::MortalKombat);
    EXPECT_TRUE(identifyGame("e8d4514ebcb91e09ffa636268660e7b3e24317e95179c3a9572f58c40866b747") ==
                GameId::MortalKombat2);
    EXPECT_TRUE(identifyGame("d43f5fced516838836487b58603e30b0f8d3b1f30d923e20706d7c6bffa7c18b") ==
                GameId::MortalKombat3);
    // Japanese Golden Axe dump (GM 00054018-00) shares the US code base.
    EXPECT_TRUE(identifyGame("f141e79401280c89eb2ce49f9130d15250c68ae590ff6d5546fc19b493d07905") ==
                GameId::GoldenAxe);
    // Case-insensitive (ROM headers/tools may print uppercase).
    EXPECT_TRUE(identifyGame("E0C50ED80FA1B75325344C2260A26841936D077E2AE1689C2522E3CC484739E3") ==
                GameId::ShinobiIII);
    EXPECT_TRUE(identifyGame(std::string(64, '0')) == GameId::Unknown);
    EXPECT_TRUE(std::string(gameIdName(GameId::Sonic1)) == "Sonic the Hedgehog");
    EXPECT_TRUE(std::string(gameIdName(GameId::Sonic2)) == "Sonic the Hedgehog 2");
    EXPECT_TRUE(std::string(gameIdName(GameId::Sonic3)) == "Sonic the Hedgehog 3");
    EXPECT_TRUE(std::string(gameIdName(GameId::SonicKnuckles)) == "Sonic & Knuckles");
    EXPECT_TRUE(std::string(gameIdName(GameId::GoldenAxe2)) == "Golden Axe II");
    EXPECT_TRUE(std::string(gameIdName(GameId::GoldenAxe3)) == "Golden Axe III");
    EXPECT_TRUE(std::string(gameIdName(GameId::ThreeNinjasKickBack)) == "3 Ninjas Kick Back");
    EXPECT_TRUE(std::string(gameIdName(GameId::StreetsOfRage)) == "Streets of Rage");
    EXPECT_TRUE(std::string(gameIdName(GameId::StreetsOfRage2)) == "Streets of Rage 2");
    EXPECT_TRUE(std::string(gameIdName(GameId::StreetsOfRage3)) == "Streets of Rage 3");
    EXPECT_TRUE(std::string(gameIdName(GameId::ContraHardCorps)) == "Contra Hard Corps");
    EXPECT_TRUE(std::string(gameIdName(GameId::GunstarHeroes)) == "Gunstar Heroes");
    EXPECT_TRUE(std::string(gameIdName(GameId::PhantasyStar2)) == "Phantasy Star II");
    EXPECT_TRUE(std::string(gameIdName(GameId::PhantasyStar3)) == "Phantasy Star III");
    EXPECT_TRUE(std::string(gameIdName(GameId::PhantasyStar4)) == "Phantasy Star IV");
    EXPECT_TRUE(std::string(gameIdName(GameId::MortalKombat)) == "Mortal Kombat");
    EXPECT_TRUE(std::string(gameIdName(GameId::MortalKombat2)) == "Mortal Kombat II");
    EXPECT_TRUE(std::string(gameIdName(GameId::MortalKombat3)) == "Mortal Kombat 3");
    EXPECT_TRUE(identifyGame("168416f60dd5bdf4d4d2fd44586667b23eef702ea0cc5472e56b2915852e7c8e") ==
                GameId::RevengeOfShinobi);
    EXPECT_TRUE(identifyGame("6c43b41b60ae8147945b4420caeb5eb266e1dd57a0d125b7496fa8fb6fde522d") ==
                GameId::ShiningForce);
    EXPECT_TRUE(identifyGame("9adf662d09881f58ec37d174ab01e87a7fcfb24700b5f84b26c0cd4f351509e9") ==
                GameId::ShiningForce2);
    EXPECT_TRUE(identifyGame("ff6fd944d0211f80c12684ffbfbcf4c05edd5e7460f249a13a17183295474816") ==
                GameId::StreetFighter2Turbo);
    EXPECT_TRUE(identifyGame("3cc2927ce316ba2505afefe67dcd215f775f6220900c7d6eef518bfc824dce54") ==
                GameId::StreetFighter2CE);
    EXPECT_TRUE(identifyGame("a409ea5b53bdb64051b98257d8b64af432bfcf98d6fb8a95dc2c66d5ebd71926") ==
                GameId::SuperStreetFighter2);
    EXPECT_TRUE(std::string(gameIdName(GameId::RevengeOfShinobi)) == "Revenge of Shinobi");
    EXPECT_TRUE(std::string(gameIdName(GameId::ShiningForce)) == "Shining Force");
    EXPECT_TRUE(std::string(gameIdName(GameId::ShiningForce2)) == "Shining Force II");
    EXPECT_TRUE(std::string(gameIdName(GameId::StreetFighter2Turbo)) == "Street Fighter II Turbo");
    EXPECT_TRUE(std::string(gameIdName(GameId::StreetFighter2CE)) ==
                "Street Fighter II': Special Champion Edition");
    EXPECT_TRUE(std::string(gameIdName(GameId::SuperStreetFighter2)) == "Super Street Fighter II");
    EXPECT_TRUE(identifyGame("94cfa6b26980c657db6e63c3e0062bf6186f7610f4b248bdc22299997c2468b4") ==
                GameId::Ton16);
    EXPECT_TRUE(identifyGame("583372031de359b0510c7efa31dfabd3fbf2233d0d1964aeb95045eff7172892") ==
                GameId::RhythmLand);
    EXPECT_TRUE(identifyGame("121f7c8be8a4ba1d22d96494835a25973baaacd9ad3f54c1887c4512f994b82e") ==
                GameId::SixPak);
    EXPECT_TRUE(identifyGame("21808f8bb13ed832d5b9318a1bca6b09f5b83532ec78a4a0320161411f7fab72") ==
                GameId::AttackSub688);
    EXPECT_TRUE(identifyGame("d6a102d99090cb5a6c57386ac1e2de8ad82f0f6e5b14e07d2dce19cd4b0ca072") ==
                GameId::Casino777);
    EXPECT_TRUE(identifyGame("3b5b0c39d901e1c077b1d701c8489782a2a66670000fe64516d043931506da1c") ==
                GameId::AladdinFinalCut);
    EXPECT_TRUE(identifyGame("451a3cde30a36eb6b3449139f8af8ffddae4cbb73017e0c28ce09c2791e7aa7b") ==
                GameId::AlexKiddEnchantedCastle);
    EXPECT_TRUE(identifyGame("03912aff49000f3ecb735f458a638696856379ef7e98b8fa8723d6cfdaef45e5") ==
                GameId::Alien3);
    EXPECT_TRUE(identifyGame("5bfe171f5c251600972c412d30a7a2e751c8ab4098163920e51a280298818ebd") ==
                GameId::CastlevaniaBloodlines);
    EXPECT_TRUE(identifyGame("3fae752581f976c1a4cdb01b22afb2591d3638544fae1cd43a2a15eb014efe20") ==
                GameId::SidePocket);
    EXPECT_TRUE(identifyGame("a3779fc77994780e80d05bb557f800110d0398d34b951baa8c0a14910014ded3") ==
                GameId::Aladdin);
    EXPECT_TRUE(identifyGame("f729344382b7c765b17c0a5ce9afc8343220367d86d5192225bcd0baa474eb61") ==
                GameId::Caliber50);
    EXPECT_TRUE(identifyGame("3e5833477f9d2ee46c754a939fac36e294855c1185e336257f52fa35075779d1") ==
                GameId::CannonFodder);
    EXPECT_TRUE(identifyGame("ff6c43f36a0170c8e17d62f40043278439179ae9f5ed6a8ce1b0470f1acf6a35") ==
                GameId::CaptainPlanet);
    EXPECT_TRUE(identifyGame("8bb44d7e014719c8048326bd7a416863ec5deb7c00b6abbddd5e1a52a12dd908") ==
                GameId::CaptainAmericaAndTheAvengers);
    EXPECT_TRUE(identifyGame("1a76b1298a47461168e9166de55bc85eb39e6863082db8694e725b5ae4c51189") ==
                GameId::CalRipkenJrBaseball);
    EXPECT_TRUE(identifyGame("32db399d7c04d9a5d70314753cb1520ffdc6219e3af412ed195a9aa4a57ac882") ==
                GameId::CaliforniaGames);
    EXPECT_TRUE(identifyGame("32bcaeca37ddef0ed6f8850f25cb0fe57fe537b545ca780548dc91822553ec3d") ==
                GameId::CaesarsPalace);
    EXPECT_TRUE(identifyGame("05aa5795b33055a381c6737ccbad3f8ff0c258ef054e5139135ac2c5a2e840f0") ==
                GameId::WorldCupSoccer);
    EXPECT_TRUE(identifyGame("29730cb509e5c648560a4afaaa72be481e3b3fcc97440e175dc32a598ab3d914") ==
                GameId::Zoop);
    EXPECT_TRUE(identifyGame("363cc6a1b1c19ce3f01a50c36edf0294efd54ac0fdb127d85d94510161e87b85") ==
                GameId::Zool);
    EXPECT_TRUE(identifyGame("d65718df893f16cc5114b2d94944f5005d0ec2e471b74dd6dcee371bed11a161") ==
                GameId::WizNLiz);
    EXPECT_TRUE(identifyGame("ac84278c17380ee14cde5eb6c5ebe8f69ecd892bd31c3e3b21731e07471acca7") ==
                GameId::MonsterWorld4);
    EXPECT_TRUE(identifyGame("2d9674730086434f8608819cd929a00bce6cc77213b53530b0f78d37362fc427") ==
                GameId::WwfSuperWrestlemania);
    EXPECT_TRUE(identifyGame("679d411180f14eafa9900ecb90a7c3a319a3c967c85c1fe7db547229f22382ac") ==
                GameId::WorldSeriesBaseball96);
    EXPECT_TRUE(identifyGame("e720dcc1fc24e710ec64787b81589e4ef813d5090379aa4f62136849c8cf98ba") ==
                GameId::YsIII);
    EXPECT_TRUE(identifyGame("071d5c97e1c577d9be48644f043230753b94ab150ccf68ad8243bcec6020230f") ==
                GameId::VrTroopers);
    EXPECT_TRUE(identifyGame("d480661cd7ac3cf4c74f10b0dae642921b1668d9e9a75fcf0f1d43fb5afd6efd") ==
                GameId::WarriorOfRome2);
    EXPECT_TRUE(identifyGame("524e7e61c6096e920ca263a4ed208c002a4ef6cfc17bfda60bf9ecb63c975951") ==
                GameId::NhlpaHockey93);
    EXPECT_TRUE(identifyGame("8eec8b4a08a763ad64f5804f03dbefc262dabfec5da1145ab6700f09bbaecab5") ==
                GameId::SylvesterAndTweetyInCageyCapers);
    EXPECT_TRUE(identifyGame("f06923767cc4e5e473e9b4260dd006fdbc76d090360ce3a3c21aa486555ecf44") ==
                GameId::Populous2);
    EXPECT_TRUE(identifyGame("6f6557ad20811d377606264a9c616a88ffc72e0299b18dac1cb1f3388566d587") ==
                GameId::ToyStory);
    EXPECT_TRUE(identifyGame("4e75cc188cf8d8be1f82db60a094453aa2299caeea461cc6a7f2b1ae6fc524e6") ==
                GameId::ToeJamAndEarl2);
    EXPECT_TRUE(identifyGame("c5d33c2ee57ce6b47d6f0b7060ddf1d2a4613d6a1949e86277d017046eec39f6") ==
                GameId::SuperThunderBlade);
    EXPECT_TRUE(identifyGame("fb443f7c2f50ced52c527f0469a044b7c9ac62aeae6ebbd27c38211256582c72") ==
                GameId::RbiBaseball3);
    EXPECT_TRUE(identifyGame("ca348fe616579f7fe186637b2a5df94d69e7ecd7f19a0b3dcf5ae984a217e4dd") ==
                GameId::PowerMonger);
    EXPECT_TRUE(identifyGame("553eb97741c52e2c3ce668960c1f70231514f7fa3532f7cadcf370bb28ff1efe") ==
                GameId::SportsTalkBaseball);
    EXPECT_TRUE(identifyGame("212c70be20c8a29f11c5392a06207e43c2bff07e716a4d3cbf2d046f684a3cef") ==
                GameId::NinjaBuraiDensetsu);
    EXPECT_TRUE(identifyGame("30bb09be17b15c9b86683967459fe3b9162f4d77dafab466b39c1b86254ee58f") ==
                GameId::XMen2CloneWars);
    EXPECT_TRUE(identifyGame("49f601abfa61f23f70420a2cc0c4cc90273540b4d199fb61d516f6344e9067ef") ==
                GameId::XMen);
    EXPECT_TRUE(identifyGame("5c1d727037ee54aaaa3c888e955adeead7b65ae1fb256889eead2902c4b3644a") ==
                GameId::UnchartedWatersNewHorizons);
    EXPECT_TRUE(identifyGame("7fa9b45511fa1d54084dd3bfbe87dc77288e18376a0afc3c37bb9782ac1e3511") ==
                GameId::MaximumCarnage);
    EXPECT_TRUE(identifyGame("978419ea5a325b054b1ef797250577bf51eb069957bdbe3ce7bd108535c0e9a2") ==
                GameId::JellyBoy);
    EXPECT_TRUE(identifyGame("dab2cf63787ec7fff81f41f7650ac7f7203669f2c678c3bc6328eb14da63520a") ==
                GameId::MathBlasterEpisode1);
    EXPECT_TRUE(identifyGame("967084a51e95f7b56a01800deaa3b59235edad74f309a5d09b55e3c13697d3f0") ==
                GameId::CrueBall);
    EXPECT_TRUE(identifyGame("e537f718f8a36525dda57aae832c98c44aa63a2238be29aa71786063d8139dcb") ==
                GameId::RentAHero);
    EXPECT_TRUE(identifyGame("5d2b45c3c79a86be07710b94915afaa2e4f7c8ade56dda6cf8b7818a58f7a848") ==
                GameId::ArtOfFighting);
    EXPECT_TRUE(identifyGame("83dcc7fe025ef6307293e0ad3d8314ac171e131c9d4f9f428114d085f540197a") ==
                GameId::PacificTheaterOfOperations);
    EXPECT_TRUE(identifyGame("d1d12c8696baf50b62d6a6e82f167915305ee39296c0124a148fcd4b28581561") ==
                GameId::AerobizSupersonic);
    EXPECT_TRUE(identifyGame("025d11574eaae92687d682562ecabf8e962d152cf8de85e5afd31ca70e5420fe") ==
                GameId::NakajimaSatoruF1GrandPrix);
    EXPECT_TRUE(identifyGame("d7d21b3e02a25e84fb88b2201120acf717076efea9d46840b366b0fb73c01061") ==
                GameId::NakajimaF1SuperLicense);
    EXPECT_TRUE(identifyGame("0953ac0633ba22b486e59ae3bde0e3d9fb65f50457510f5b7dc4ef49600a8eac") ==
                GameId::DragonsRevenge);
    EXPECT_TRUE(identifyGame("2d535ff7eda650a64a9093ba6fabf8d5ac87801b898a76b591db41a1c8e47c4f") ==
                GameId::CastleOfIllusion);
    EXPECT_TRUE(identifyGame("212959128b6195029b2a4648bafab60c1fc697f4af2e822d86276109a64b3aa6") ==
                GameId::AResshaDeGyoukouMD);
    EXPECT_TRUE(identifyGame("c8ab7bdfdca79429851dc8ceb71b01ea009a4c4bdc7bb9a242fbb47f4fc6e1ca") ==
                GameId::SlamDunk);
    EXPECT_TRUE(identifyGame("9918ce00ffeacabdb9884659c5b96007cb605c27f5231ac3e1538f71db6932fb") ==
                GameId::NakajimaF1Hero);
    EXPECT_TRUE(identifyGame("b3596cd161858bcd47e95717b0151c07050c408eab25a50139eba4ebca683554") ==
                GameId::JurassicPark);
    EXPECT_TRUE(identifyGame("7adcd0a571b04a02ee29cf98bb47606248d60fc969b266870a6aabf2ecf71dda") ==
                GameId::JurassicParkRampageEdition);
    EXPECT_TRUE(identifyGame("9dc5c6de99895018c102b558d9a8b0d24e6ce22df2da8e8f0e4bb96e7210bd6f") ==
                GameId::JurassicPark2TheLostWorld);
    EXPECT_TRUE(identifyGame("1f09b10515bcb95e9624a4ea3103ce76c834fdf0f84f9ba4470a31a657d40657") ==
                GameId::MichaelJacksonsMoonwalker);
    EXPECT_TRUE(identifyGame("e48c8d89f16b4f605e0eb2f675df8d11f2f63f0d858f83e45f92b68e080bee2c") ==
                GameId::NormysBeachBabeORama);
    EXPECT_TRUE(identifyGame("993908ec2bfd4ced318f8284f6450a591809195986dd49d957e077fd399440e3") ==
                GameId::OutRun2019);
    EXPECT_TRUE(identifyGame("b2f5ea0d6900341263d60db868acf250828128d2de461e01e4dfff32652a9e27") ==
                GameId::PaddleFighter);
    EXPECT_TRUE(identifyGame("c5999af3fbc2805086f537b18ecaeed74d2a23eecf105f9e782ae1682d457840") ==
                GameId::MightyMorphinPowerRangers);
    EXPECT_TRUE(identifyGame("af29e0e11eafbe1c845760668cf5d80461a4840558cd067d28e1cc6922d832a1") ==
                GameId::PsychoPinball);
    EXPECT_TRUE(identifyGame("4b84bd9e6813233e97bae16e3fb5924aa2c459710131e9be9f1aa025787ccf27") ==
                GameId::ThePunisher);
    EXPECT_TRUE(identifyGame("e57fbd0d52ed6cfad0638ff2c375a902b814600600be2e96e17677e7258ed99e") ==
                GameId::SamuraiShodown);
    EXPECT_TRUE(identifyGame("84f30a72a7d5e4690fa353b588680553a50c7034fc7f156052de141e49958bff") ==
                GameId::ShadowDancer);
    EXPECT_TRUE(identifyGame("7d13314df6406e82549383cd1d8789e193066a909c89fe84962496df23f6fcef") ==
                GameId::Stormlord);
    EXPECT_TRUE(identifyGame("9a89a5ad222faf7a1a68f6ad60202f425e359107dd9541e3fcee639652fd1e2d") ==
                GameId::SuperHangOn);
    EXPECT_TRUE(identifyGame("87801f642d9adf00948565a695c4f74f4320f7cb085bd8fcb7667abce59e2979") ==
                GameId::Tetris);
    EXPECT_TRUE(identifyGame("b4fc212c96ca6f3e3520bce5f0f7bcb31726a6e9ee332882d248640b0f8657fd") ==
                GameId::ThomasTheTankEngineAndFriends);
    EXPECT_TRUE(identifyGame("026d7ddf8d5e1e18e4329b53764f7dbc8d96fa299d0271f22191234f72ff1ffd") ==
                GameId::ThunderProWrestlingRetsuden);
    EXPECT_TRUE(identifyGame("796c0297bbd6053372e8aa030f4203e113567309f3f6ac4f6a1b6edae2657339") ==
                GameId::TinyToonAdventuresAcmeAllStars);
    EXPECT_TRUE(identifyGame("abcc06c409c374d16f054cb4047e7e4fd2475fd41822ad88ad0f6d9fbf7abbc1") ==
                GameId::TonyLaRussa95);
    EXPECT_TRUE(identifyGame("50762411fc0e1b87b82721398203c7e3f3f9d9c332b1fee0946d3434a332c742") ==
                GameId::EuropeanClubSoccer);
    EXPECT_TRUE(identifyGame("a0d8e6f7393e0b52ddc1d32c203376e4d2979122b39572b03688fa4ee1d60cfa") ==
                GameId::Xzr);
    EXPECT_TRUE(identifyGame("63ec1440afc329c08a6b940fa32b59bd8b2959c050ff7a669e67d2f101881428") ==
                GameId::ZanyGolf);
    EXPECT_TRUE(identifyGame("0a73f92065950d9ad253ee3f2ccbc2ff743579cd12b31566163ea8ab8b8773db") ==
                GameId::AdventuresOfMightyMax);
    EXPECT_TRUE(identifyGame("ba9cf5e676036af7ddab25f1a0d6864fcd56d08b218926de668bdbce577a9d7d") ==
                GameId::Aerobiz);
    EXPECT_TRUE(identifyGame("dae4d0470bc8a5958914fef352ebb52fb762c921e5fc989102d1cf0fd145cdd7") ==
                GameId::AlesteFullMetal);
    EXPECT_TRUE(identifyGame("202e4133b9e3c3ea15c116a00672e6dbb782d5ef436835aeebed90b5314c0a86") ==
                GameId::TheFlintstones);
    EXPECT_TRUE(identifyGame("8292a47c043cbac14c61db3b7d43f78c0bc0eea3277f7d2ea76eeac415382ddc") ==
                GameId::Frogger);
    EXPECT_TRUE(identifyGame("d6b08dca4c8286ce5859fe7d342c0b522bd8b203ee6629024122c722c33687dc") ==
                GameId::GalaxyForce2);
    EXPECT_TRUE(identifyGame("dfeff1b64e372b91fd795c73cd5574f23401d5aa34395df2ce034e225011cd2f") ==
                GameId::MagicalTaruruutoKun);
    EXPECT_TRUE(identifyGame("e9f9c6f4c6460be142096b0f165251696b7188fc141f02db4af7272d1f5a7c5d") ==
                GameId::MamonoHunterYohko);
    EXPECT_TRUE(identifyGame("e8e8ad8eb6034b5b8ae6d2439b635ecca624f99df362b5b4b8e750a8c92cb4b7") ==
                GameId::MarkosMagicFootball);
    EXPECT_TRUE(identifyGame("75a424e416a48cc2430e097c64dd95af1eb874b96ec9d9734aa2bb71a9b53b8a") ==
                GameId::OperationEuropePathToVictory);
    EXPECT_TRUE(identifyGame("abe4e8cb6c853f9d33ee48654eb6c7f98fcc5ecc76aebef1059a24b570799480") ==
                GameId::OutRunners);
    EXPECT_TRUE(identifyGame("5adf28ad772d885569a50a4e48408004da37a2d425a8fe90a5f2a3cba9a01d94") ==
                GameId::Pele);
    EXPECT_TRUE(identifyGame("168ce5e22849e11e446f7086a95d63889bc9f4e775846a48bb19adf27d416fb9") ==
                GameId::QuadChallenge);
    EXPECT_TRUE(identifyGame("be22be1850f0e5d470d25789d2430f137ff6ed49559ce10fd5a6e61bffe060ba") ==
                GameId::RanseiNoHasha);
    EXPECT_TRUE(identifyGame("ff8833e0141c6f8f98b718f7c427ba621ea158c2d35042ba53821d26aa612d86") ==
                GameId::Strider);
    EXPECT_TRUE(identifyGame("6b76a56204434d55a7e823fef2d6072a433f74179fb79d553a4d65c0a4713104") ==
                GameId::Super15In1);
    EXPECT_TRUE(identifyGame("c24e51da35c32b1225189985e306ffc39e764dbeea68a0ad973aec5f7ca7900a") ==
                GameId::SuperHighImpact);
    EXPECT_TRUE(identifyGame("4a1c32881a3e5c27386a9e25679a8e23f1cd5e1397e2e1936dd6abb91d5f7834") ==
                GameId::WorldSeriesBaseball98);
    EXPECT_TRUE(identifyGame("02e98d4dbf68c2279bf1471bfc7df4d6b8dc864435582beea92d2915febd0eeb") ==
                GameId::ZeroTolerance);
    EXPECT_TRUE(identifyGame("64922a43a51de265c97414a0fa67d10c0955533bdfdd3c5a41b4a996acf627ef") ==
                GameId::AaahhRealMonsters);
    EXPECT_TRUE(identifyGame("dec23d1620c62bb4fd8737d6a49d530a01659aa6a43f435e0a6eaa9987caeb7a") ==
                GameId::Action52);
    EXPECT_TRUE(identifyGame("b19c2f51ac5cf9237ba9ead512d4f4751dfe506036059bad746c8b154b675c09") ==
                GameId::HitIce);
    EXPECT_TRUE(identifyGame("1627739b11458720883bef7da23845d5d1c7e8d40b9ba5dfc46146628ebc960b") ==
                GameId::IncredibleCrashTestDummies);
    EXPECT_TRUE(identifyGame("57fa3662f589929d180648090104f8c802894602a6f660755121cb44918f382c") ==
                GameId::MicroMachines2TurboTournament);
    EXPECT_TRUE(identifyGame("37d02ae1927114d6985b518b9063f1edd2985e27584a86949db647434236cf05") ==
                GameId::MightAndMagicIII);
    EXPECT_TRUE(identifyGame("19efa6d3c65a3fc2641427930c04548365e7f202f8526234f186ff259b26e4a5") ==
                GameId::MisadventuresOfFlink);
    EXPECT_TRUE(identifyGame("e941e8bab0cced6798bf139c83a10f14789fd8ddab262b928e93d608fcc2115d") ==
                GameId::PachinkoKuunyan);
    EXPECT_TRUE(identifyGame("31452b7adccac45574e94bc1d2f2cfbbddf3a6ef8575f22d2983eb5595fe7c74") ==
                GameId::PatRileyBasketball);
    EXPECT_TRUE(identifyGame("8ff58e4a9a9adaea36e0768a19c716ccc810731fff3ecf60028f2bdbb1d9ab74") ==
                GameId::PgaTourGolf2);
    EXPECT_TRUE(identifyGame("afd44a84d70d099f2060d6307fd58ca5afda7c0d5964f59933f3e9088faef516") ==
                GameId::Phantom2040);
    EXPECT_TRUE(identifyGame("39f81f829bbc520c13e5a29ed2b965a01917eaede94b5341c729ca505f4f9a97") ==
                GameId::ScoobyDooMystery);
    EXPECT_TRUE(identifyGame("7accf4991efb6c41181deb572a37a8b28ebae998bd7b18bc3ba9f20d6d99c52d") ==
                GameId::ShowDoMilhao2);
    EXPECT_TRUE(identifyGame("74a8ec0c28c6399b793ee49b69f4b4ce7205325484414bcf35d6d4dd8825bc8d") ==
                GameId::SpiderManVsTheKingpin);
    EXPECT_TRUE(identifyGame("fb5be05fdbcc1916d7dd1303db02a42be1dff7b0634d9d2786ae4a5ee038b864") ==
                GameId::StarTrekDeepSpaceNineCrossroadsOfTime);
    EXPECT_TRUE(identifyGame("962d674c654a1313c40ffc2abaab2e1f25f3f6cebf6a17c8ee4898f5d04f0861") ==
                GameId::TeamUsaBasketball);
    EXPECT_TRUE(identifyGame("ba651a422cdf72a5379a9661f2ef670af43bbc534e3c575d9bf81948c6b934f2") ==
                GameId::ThunderForceIII);
    EXPECT_TRUE(identifyGame("6ffb65e7684d660aaffacfcea63752f2dbfd21a382a8ab078868568469267897") ==
                GameId::TopProGolf2);
    EXPECT_TRUE(identifyGame("f2c0ad065c7833876bfbece74f1bce03ffb93907b8d60a2ed6e0a8e1e07c4893") ==
                GameId::Warlock);
    EXPECT_TRUE(identifyGame("5888ab12cdf63bff4cbc4403253cba78546adb1b6fc839c2f7bd1b648e416e72") ==
                GameId::WildSnake);
    EXPECT_TRUE(identifyGame("51e48f9ff8d94ddc9aa6f6d744b3227dc7c4d640ba827e8bfe240d1a31b8b498") ==
                GameId::WorldOfIllusion);
    EXPECT_TRUE(identifyGame("3199b6fc274835c9e0559852a99c8ed75dfc5d01abd4c4d82bf8eb0688df6cf1") ==
                GameId::Zoom);
    EXPECT_TRUE(identifyGame("5e8628add0c73b852441c1885c14d175e8597108e81f7ffcc52ae7f4cc824f39") ==
                GameId::AaHarimanada);
    EXPECT_TRUE(identifyGame("47360b90ee077c2df7bb8f8bb6f46bbea25d7e5b1fd975cdf507c1048d80b062") ==
                GameId::AdvancedDaisenryaku);
    EXPECT_TRUE(identifyGame("5ccc81dfc2d4ca9a8fb6a9a029933be18b43fe89972750aab4a62b7bacf26189") ==
                GameId::AirBuster);
    EXPECT_TRUE(identifyGame("0c5e5d3c4c75f38c314f19b62193a1e66a3c5adf1c2ffafb38ef83ac668ac01a") ==
                GameId::AmericanGladiators);
    EXPECT_TRUE(identifyGame("832d01399fea1416340ac6137f8cda54ba7f0b9496417b0848e27c5ad6a86c15") ==
                GameId::ClayFighter);
    EXPECT_TRUE(identifyGame("4593f42cf55c86e323a50fde4975fe549eef88e2532631aac6f94624d1d1da0f") ==
                GameId::CollegeFootballUSA97);
    EXPECT_TRUE(identifyGame("87e26355742ede822f32d03296a25b51f83549e1c3c6049cca0acee3f53ee2fa") ==
                GameId::CongoTheGame);
    EXPECT_TRUE(identifyGame("4350f748894b9f5384ae0cf7b2e7f7a15d4761c6263fba8c421298f14146ed2e") ==
                GameId::Fantasia);
    EXPECT_TRUE(identifyGame("e3f0a300189e8fb5c1da7152e193ffc6fd194f2bec25e8d04a589dc3f7ed239a") ==
                GameId::FeriasFrustradasDoPicaPau);
    EXPECT_TRUE(identifyGame("9c4a43fc45c784ad82a363c3b9f79f439b7b7feebf1486b36f3e25c69d3bcf27") ==
                GameId::FireMustang);
    EXPECT_TRUE(identifyGame("ec2ecedd27a3f82d4437602e8a6b0c4d152cb5cdeca6d7b38b1187abd0bddd11") ==
                GameId::Jammit);
    EXPECT_TRUE(identifyGame("b62bc5b3606cab119e29bb0dbbdfe37ed6dc1de8312f5334bba64dc7bcb40fc3") ==
                GameId::JoeMontanaSports);
    EXPECT_TRUE(identifyGame("2b358a711f12d0d71f88aa3f1b6d57029e21cc82f23b2ba5b7c46fd9d98990ba") ==
                GameId::MysticalFighter);
    EXPECT_TRUE(identifyGame("9de38bd95d7ae8910fe5440651feafaef540ed743ea61925503dce6605192b0e") ==
                GameId::NbaLive98);
    EXPECT_TRUE(identifyGame("50b8982c3f60ad16c9ab10c8a168bdad09ae1ec984a73a1004f0fc738083750c") ==
                GameId::Rampart);
    EXPECT_TRUE(identifyGame("9812b059fe64321b970ba15ea84c0d737c9a12a62c6f30a085cf766bc1c8f8e1") ==
                GameId::RbiBaseball93);
    EXPECT_TRUE(identifyGame("1da6a37c09ab87370334cb26dc0339bee85a6b581d3dc7216dc880a71a52aae6") ==
                GameId::RoadRash3);
    EXPECT_TRUE(identifyGame("fb3746a8105f0add29837f04934ea128ff746d3f38403728786809deaa8d6bb8") ==
                GameId::SlaughterSport);
    EXPECT_TRUE(identifyGame("6566228d5f6b51d51d25ba3ee53ab4be2a273d424508b7a93cdad68b8f4ba54e") ==
                GameId::SoldiersOfFortune);
    EXPECT_TRUE(identifyGame("62902f5026e2f5fdebb2cc1b9d57caa0114ec6946ad871730928b5a5ebdb92dc") ==
                GameId::TonyLaRussa93);
    EXPECT_TRUE(identifyGame("dcf74cd6f61070d875469215c510a010ba7bc19230c4d34e3611cbdb86ceecae") ==
                GameId::TrueLies);
    EXPECT_TRUE(identifyGame("ec81bd383a172e61221f84596d3303f8b8c946a417c851d03d75e3eb119bd4b6") ==
                GameId::TwoCrudeDudes);
    EXPECT_TRUE(identifyGame("80210b85786cf6ad2781484c1f43c6b0b7166e45536263925580186123e5aa29") ==
                GameId::WarpSpeed);
    EXPECT_TRUE(identifyGame("e25ab490722b4264bd6a0e087f49d657aebf070fe52465f1c793e1651e3af598") ==
                GameId::WorldChampionshipSoccer);
    EXPECT_TRUE(identifyGame("a225691370c9be1ad44921d1b1f41b257d40288cfb5b4ae7cd7f374e35038814") ==
                GameId::YuuYuuHakushoGaiden);
    EXPECT_TRUE(std::string(gameIdName(GameId::Ton16)) == "16 Ton");
    EXPECT_TRUE(std::string(gameIdName(GameId::RhythmLand)) == "16-Bit Rhythm Land");
    EXPECT_TRUE(std::string(gameIdName(GameId::SixPak)) == "6-Pak (MegaGames 6-in-1)");
    EXPECT_TRUE(std::string(gameIdName(GameId::AttackSub688)) == "688 Attack Sub");
    EXPECT_TRUE(std::string(gameIdName(GameId::Casino777)) == "777 Casino");
    EXPECT_TRUE(std::string(gameIdName(GameId::AladdinFinalCut)) == "Disney's Aladdin (Final Cut)");
    EXPECT_TRUE(std::string(gameIdName(GameId::AlexKiddEnchantedCastle)) ==
                "Alex Kidd in the Enchanted Castle");
    EXPECT_TRUE(std::string(gameIdName(GameId::Alien3)) == "Alien 3");
    EXPECT_TRUE(std::string(gameIdName(GameId::CastlevaniaBloodlines)) ==
                "Castlevania: Bloodlines");
    EXPECT_TRUE(std::string(gameIdName(GameId::SidePocket)) == "Side Pocket");
    EXPECT_TRUE(std::string(gameIdName(GameId::Aladdin)) == "Disney's Aladdin");
    EXPECT_TRUE(std::string(gameIdName(GameId::Caliber50)) == "Caliber .50");
    EXPECT_TRUE(std::string(gameIdName(GameId::CannonFodder)) == "Cannon Fodder");
    EXPECT_TRUE(std::string(gameIdName(GameId::CaptainPlanet)) ==
                "Captain Planet and the Planeteers");
    EXPECT_TRUE(std::string(gameIdName(GameId::CaptainAmericaAndTheAvengers)) ==
                "Captain America and the Avengers");
    EXPECT_TRUE(std::string(gameIdName(GameId::CalRipkenJrBaseball)) ==
                "Cal Ripken Jr. Baseball");
    EXPECT_TRUE(std::string(gameIdName(GameId::CaliforniaGames)) == "California Games");
    EXPECT_TRUE(std::string(gameIdName(GameId::CaesarsPalace)) == "Caesar's Palace");
    EXPECT_TRUE(std::string(gameIdName(GameId::WorldCupSoccer)) == "World Cup Soccer");
    EXPECT_TRUE(std::string(gameIdName(GameId::Zoop)) == "Zoop");
    EXPECT_TRUE(std::string(gameIdName(GameId::Zool)) == "Zool");
    EXPECT_TRUE(std::string(gameIdName(GameId::WizNLiz)) == "Wiz 'n' Liz");
    EXPECT_TRUE(std::string(gameIdName(GameId::MonsterWorld4)) ==
                "Wonder Boy VI: Monster World IV");
    EXPECT_TRUE(std::string(gameIdName(GameId::WwfSuperWrestlemania)) ==
                "WWF Super WrestleMania");
    EXPECT_TRUE(std::string(gameIdName(GameId::WorldSeriesBaseball96)) ==
                "World Series Baseball '96");
    EXPECT_TRUE(std::string(gameIdName(GameId::YsIII)) == "Ys III: Wanderers from Ys");
    EXPECT_TRUE(std::string(gameIdName(GameId::VrTroopers)) == "V.R. Troopers");
    EXPECT_TRUE(std::string(gameIdName(GameId::WarriorOfRome2)) == "Warrior of Rome II");
    EXPECT_TRUE(std::string(gameIdName(GameId::NhlpaHockey93)) == "NHLPA Hockey '93");
    EXPECT_TRUE(std::string(gameIdName(GameId::SylvesterAndTweetyInCageyCapers)) ==
                "Sylvester & Tweety in Cagey Capers");
    EXPECT_TRUE(std::string(gameIdName(GameId::Populous2)) == "Populous II: Two Tribes");
    EXPECT_TRUE(std::string(gameIdName(GameId::ToyStory)) == "Toy Story");
    EXPECT_TRUE(std::string(gameIdName(GameId::ToeJamAndEarl2)) ==
                "ToeJam & Earl II: Panic on Funkotron");
    EXPECT_TRUE(std::string(gameIdName(GameId::SportsTalkBaseball)) ==
                "MLBPA Sports Talk Baseball");
    EXPECT_TRUE(std::string(gameIdName(GameId::NinjaBuraiDensetsu)) == "Ninja Burai Densetsu");
    EXPECT_TRUE(std::string(gameIdName(GameId::SuperThunderBlade)) == "Super Thunder Blade");
    EXPECT_TRUE(std::string(gameIdName(GameId::RbiBaseball3)) == "RBI Baseball 3");
    EXPECT_TRUE(std::string(gameIdName(GameId::PowerMonger)) == "Power Monger");
    EXPECT_TRUE(std::string(gameIdName(GameId::XMen2CloneWars)) == "X-Men 2: Clone Wars");
    EXPECT_TRUE(std::string(gameIdName(GameId::XMen)) == "X-Men");
    EXPECT_TRUE(std::string(gameIdName(GameId::UnchartedWatersNewHorizons)) ==
                "Uncharted Waters: New Horizons");
    EXPECT_TRUE(std::string(gameIdName(GameId::MaximumCarnage)) ==
                "Spider-Man and Venom: Maximum Carnage");
    EXPECT_TRUE(std::string(gameIdName(GameId::JellyBoy)) == "Jelly Boy");
    EXPECT_TRUE(std::string(gameIdName(GameId::MathBlasterEpisode1)) ==
                "Math Blaster: Episode One");
    EXPECT_TRUE(std::string(gameIdName(GameId::CrueBall)) == "Crue Ball");
    EXPECT_TRUE(std::string(gameIdName(GameId::RentAHero)) == "Rent A Hero");
    EXPECT_TRUE(std::string(gameIdName(GameId::ArtOfFighting)) == "Art of Fighting");
    EXPECT_TRUE(std::string(gameIdName(GameId::PacificTheaterOfOperations)) ==
                "Pacific Theater of Operations");
    EXPECT_TRUE(std::string(gameIdName(GameId::AerobizSupersonic)) == "Aerobiz Supersonic");
    EXPECT_TRUE(std::string(gameIdName(GameId::NakajimaSatoruF1GrandPrix)) ==
                "Nakajima Satoru F1 Grand Prix");
    EXPECT_TRUE(std::string(gameIdName(GameId::NakajimaF1SuperLicense)) ==
                "Nakajima S.K. F1 Super License");
    EXPECT_TRUE(std::string(gameIdName(GameId::DragonsRevenge)) == "Dragon's Revenge");
    EXPECT_TRUE(std::string(gameIdName(GameId::CastleOfIllusion)) == "Castle of Illusion");
    EXPECT_TRUE(std::string(gameIdName(GameId::AResshaDeGyoukouMD)) == "A Ressha de Gyoukou MD");
    EXPECT_TRUE(std::string(gameIdName(GameId::SlamDunk)) == "From TV Animation Slam Dunk");
    EXPECT_TRUE(std::string(gameIdName(GameId::NakajimaF1Hero)) == "Nakajima S.K. F1 Hero MD");
}