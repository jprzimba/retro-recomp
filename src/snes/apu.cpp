#include "snes/apu.h"

namespace RetroRecomp::snes {

SnesApu::SnesApu() { reset(); }

void SnesApu::reset() {
    aram_.assign(0x10000, 0);
    for (int i = 0; i < 4; ++i) {
        hostPort_[i] = 0;
        apuPort_[i] = 0;
    }
    // IPL power-on ready signal: port 0 = $AA, port 1 = $BB.
    apuPort_[0] = 0xAA;
    apuPort_[1] = 0xBB;
    iplReady_ = true;
    uploadActive_ = false;
    waitingFirstCommand_ = true;
    pendingReady_ = false;
    iplDone_ = false;
    transferAddr_ = 0;
    expectedIndex_ = 0;
    entryPoint_ = 0;
    bytesUploaded_ = 0;
}

u8 SnesApu::readPort(int index) const { return apuPort_[index & 3]; }

void SnesApu::writePort(int index, u8 value) {
    index &= 3;
    hostPort_[index] = value;
    if (index == 0) handlePort0Write(value);
    else if (index == 1) handlePort1Write(value);
}

void SnesApu::handlePort0Write(u8 value) {
    if (waitingFirstCommand_) {
        if (value != 0xCC) return;
        // Upload command: destination in ports 2/3; port1 is the command
        // (non-zero = transfer a block, zero = jump to the address).
        transferAddr_ = static_cast<u16>(hostPort_[2] | (hostPort_[3] << 8));
        expectedIndex_ = 0;
        waitingFirstCommand_ = false;
        apuPort_[0] = 0xCC; // echo the command
        apuPort_[1] = 0xBB;
        const u8 command = hostPort_[1];
        if (command == 0) {
            // Execute at the supplied address.
            iplDone_ = true;
            entryPoint_ = transferAddr_;
            uploadActive_ = false;
            waitingFirstCommand_ = false;
            pendingReady_ = true;
            apuPort_[2] = 0;
            apuPort_[3] = 0;
        } else {
            uploadActive_ = true;
        }
        return;
    }
    // After the uploaded program takes over, the host acknowledges the jump
    // and clears the mailbox (STZ $2140-$2143). Re-arm the ready signal for a
    // possible follow-up IPL stage (Super Mario World uploads in two stages).
    if (pendingReady_ && value == 0) {
        pendingReady_ = false;
        waitingFirstCommand_ = true;
        uploadActive_ = false;
        expectedIndex_ = 0;
        apuPort_[0] = 0xAA;
        apuPort_[1] = 0xBB;
        return;
    }
    if (!uploadActive_) return;

    // Block termination: a counter strictly greater (signed) than the last
    // accepted byte index terminates the current block. Port 1 selects
    // execute (0) or the next block (non-zero); ports 2/3 carry the address.
    if (value != static_cast<u8>(expectedIndex_)) {
        const s8 diff = static_cast<s8>(static_cast<u8>(value - expectedIndex_));
        if (diff <= 0) return;
        const u8 command = hostPort_[1];
        const u16 addr = static_cast<u16>(hostPort_[2] | (hostPort_[3] << 8));
        apuPort_[0] = value; // echo the terminating counter
        apuPort_[1] = 0xBB;
        if (command == 0) {
            iplDone_ = true;
            entryPoint_ = addr;
            apuPort_[2] = 0;
            apuPort_[3] = 0;
            uploadActive_ = false;
            waitingFirstCommand_ = false;
            pendingReady_ = true;
        } else {
            transferAddr_ = addr;
            expectedIndex_ = 0;
        }
    }
}

void SnesApu::handlePort1Write(u8 value) {
    if (!uploadActive_) return;
    // Host writes the byte index to port 0 (low) then the data byte to port 1
    // (high) with a 16-bit store. Accept the byte when the index matches.
    const u8 index = hostPort_[0];
    if (index != static_cast<u8>(expectedIndex_)) return;
    aram_[transferAddr_] = value;
    transferAddr_ = static_cast<u16>(transferAddr_ + 1);
    ++bytesUploaded_;
    apuPort_[0] = index; // echo the accepted byte index
    apuPort_[1] = 0xBB;
    expectedIndex_ = static_cast<u16>(expectedIndex_ + 1);
}

} // namespace RetroRecomp::snes
