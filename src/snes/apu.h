#pragma once
// SNES Audio Processing Unit (baseline).
//
// Today the APU models the 4-byte CPU<->APU mailbox ($2140-$2143) and the
// built-in IPL boot protocol that loads and starts a sound driver in ARAM:
// the $AA/$BB ready signal, the $CC upload command, byte/echo handshake and
// block termination are handled at the port level (equivalent to the IPL ROM
// behaviour). The uploaded driver image is stored in ARAM and its entry point
// is recorded, but the SPC700 CPU and S-DSP are not executed yet, so audio is
// silent (planned; docs/SNES_AUDIO.md).
#include "common/types.h"
#include <vector>

namespace RetroRecomp::snes {

class SnesApu {
public:
    SnesApu();
    void reset();

    u8 readPort(int index) const;
    void writePort(int index, u8 value);

    bool iplDone() const { return iplDone_; }
    u16 entryPoint() const { return entryPoint_; }
    u32 bytesUploaded() const { return bytesUploaded_; }
    const std::vector<u8>& aram() const { return aram_; }
    const u8* hostPorts() const { return hostPort_; }
    const u8* apuPorts() const { return apuPort_; }

private:
    void handlePort0Write(u8 value);
    void handlePort1Write(u8 value);

    std::vector<u8> aram_; // 64 KiB
    u8 hostPort_[4]{};     // values written by the 65816 (SPC $F4-$F7)
    u8 apuPort_[4]{};      // values read by the 65816 ($2140-$2143)

    bool iplReady_ = false;
    bool uploadActive_ = false;
    bool waitingFirstCommand_ = true;
    bool pendingReady_ = false;
    bool iplDone_ = false;
    u16 transferAddr_ = 0;
    u16 expectedIndex_ = 0;
    u16 entryPoint_ = 0;
    u32 bytesUploaded_ = 0;
};

} // namespace RetroRecomp::snes
