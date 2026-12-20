#include "test_framework.h"
#include "core/psx/disc.h"
#include <cstring>
#include <string>
#include <vector>

using namespace RetroRecomp;
using namespace RetroRecomp::psx;

namespace {

void putLe32(std::vector<u8> &d, size_t off, u32 v) {
    d[off + 0] = static_cast<u8>(v);
    d[off + 1] = static_cast<u8>(v >> 8);
    d[off + 2] = static_cast<u8>(v >> 16);
    d[off + 3] = static_cast<u8>(v >> 24);
}

void addDirRecord(std::vector<u8> &sector, size_t &off, const std::string &name, u32 lba, u32 size, u8 flags) {
    const size_t recLen = 33 + name.size() + ((name.size() & 1) == 0 ? 1 : 0);
    u8 *r = sector.data() + off;
    std::memset(r, 0, recLen);
    r[0] = static_cast<u8>(recLen);
    putLe32(sector, off + 2, lba);
    putLe32(sector, off + 10, size);
    r[25] = flags;
    r[32] = static_cast<u8>(name.size());
    std::memcpy(r + 33, name.data(), name.size());
    off += recLen;
}

std::vector<u8> makeIso() {
    constexpr u32 kSectors = 30;
    std::vector<u8> iso(static_cast<size_t>(kSectors) * 2048, 0);
    auto sec = [&](u32 lba) { return iso.data() + static_cast<size_t>(lba) * 2048; };
    // PVD at LBA 16.
    u8 *pvd = sec(16);
    pvd[0] = 1;
    std::memcpy(pvd + 1, "CD001", 5);
    pvd[6] = 1;
    std::memcpy(pvd + 8, "PLAYSTATION", 11);
    std::memcpy(pvd + 40, "CRASHTEST", 9);
    // Root directory record at offset 156.
    size_t rootOff = 156;
    {
        u8 *r = pvd + rootOff;
        r[0] = 34;
        putLe32(iso, 16 * 2048 + rootOff + 2, 20);
        putLe32(iso, 16 * 2048 + rootOff + 10, 2048);
        r[25] = 0x02;
        r[32] = 1;
        r[33] = 0;
    }
    // Root directory at LBA 20.
    std::vector<u8> root(2048, 0);
    size_t off = 0;
    addDirRecord(root, off, std::string(1, '\0'), 20, 2048, 0x02);
    addDirRecord(root, off, std::string(1, '\1'), 20, 2048, 0x02);
    addDirRecord(root, off, "SYSTEM.CNF;1", 21, 48, 0);
    addDirRecord(root, off, "SCUS_949.00;1", 22, 0x840, 0);
    std::memcpy(sec(20), root.data(), root.size());
    // SYSTEM.CNF at LBA 21.
    const char *cnf = "BOOT = cdrom:\\SCUS_949.00;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFFF0\r\n";
    std::memcpy(sec(21), cnf, std::strlen(cnf));
    // PS-X EXE header at LBA 22.
    u8 *exe = sec(22);
    std::memcpy(exe, "PS-X EXE", 8);
    putLe32(iso, 22 * 2048 + 0x10, 0x8003E018);
    putLe32(iso, 22 * 2048 + 0x14, 0x8000F800);
    putLe32(iso, 22 * 2048 + 0x18, 0x80010000);
    putLe32(iso, 22 * 2048 + 0x1C, 288768);
    putLe32(iso, 22 * 2048 + 0x30, 0x801FFFF0);
    return iso;
}

} // namespace

TEST(psx_disc_parses_synthetic_iso9660) {
    PsxDisc disc;
    EXPECT_TRUE(disc.loadFromMemory(makeIso(), "synthetic.iso"));
    EXPECT_TRUE(disc.info.valid);
    EXPECT_EQ(static_cast<int>(disc.info.layout), static_cast<int>(PsxDiscLayout::Iso9660_2048));
    EXPECT_TRUE(disc.info.systemId == "PLAYSTATION");
    EXPECT_TRUE(disc.info.volumeId == "CRASHTEST");
    EXPECT_TRUE(disc.info.bootFile == "SCUS_949.00;1");
    EXPECT_EQ(disc.info.bootLba, 22);
    EXPECT_TRUE(disc.info.psxExe);
    EXPECT_EQ(disc.info.entryPc, 0x8003E018u);
    EXPECT_EQ(disc.info.loadAddr, 0x80010000u);
    EXPECT_TRUE(disc.info.region == "NTSC-U");
    EXPECT_EQ(disc.sha256.size(), static_cast<size_t>(64));
}
