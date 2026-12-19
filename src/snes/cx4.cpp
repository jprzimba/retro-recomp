#include "snes/cx4.h"
#include "snes/bus.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace RetroRecomp::snes {

	namespace {
		constexpr double kPi = 3.14159265358979323846;

		// Snes9x matches the hardware's 512-entry sine/cosine tables; the tables
		// are generated once here instead of storing 2 KiB of constants.
		const std::array<int16_t, 512> &sinTable() {
			static const std::array<int16_t, 512> table = [] {
				std::array<int16_t, 512> t{};
				for (int i = 0; i < 512; ++i) {
					const double v = 32768.0 * std::sin(static_cast<double>(i) * 2.0 * kPi / 512.0);
					int iv = static_cast<int>(v);
					iv = std::clamp(iv, -32767, 32767);
					t[static_cast<size_t>(i)] = static_cast<int16_t>(iv);
				}
				return t;
			}();
			return table;
		}

		const std::array<int16_t, 512> &cosTable() {
			static const std::array<int16_t, 512> table = [] {
				std::array<int16_t, 512> t{};
				for (int i = 0; i < 512; ++i) {
					const double v = 32768.0 * std::cos(static_cast<double>(i) * 2.0 * kPi / 512.0);
					int iv = static_cast<int>(v);
					iv = std::clamp(iv, -32767, 32767);
					t[static_cast<size_t>(i)] = static_cast<int16_t>(iv);
				}
				return t;
			}();
			return table;
		}

		inline int32_t sar32(int32_t value, int shift) {
			return value >> shift;
		}

		inline int16_t clamp16(double value) {
			if (!(value == value)) {
				return 0;
			}
			value = std::clamp(value, -32768.0, 32767.0);
			return static_cast<int16_t>(static_cast<int>(value));
		}

		constexpr u8 kTestPattern[12 * 4] = {
			0x00, 0x00, 0x00, 0xFF,
			0xFF, 0xFF, 0x00, 0xFF,
			0x00, 0x00, 0x00, 0xFF,
			0xFF, 0xFF, 0x00, 0x00,
			0xFF, 0xFF, 0x00, 0x00,
			0x80, 0xFF, 0xFF, 0x7F,
			0x00, 0x80, 0x00, 0xFF,
			0x7F, 0x00, 0xFF, 0x7F,
			0xFF, 0x7F, 0xFF, 0xFF,
			0x00, 0x00, 0x01, 0xFF,
			0xFF, 0xFE, 0x00, 0x01,
			0x00, 0xFF, 0xFE, 0x00,
		};
	} // namespace

	void SnesCx4::reset() {
		ram_.fill(0);
		wfxVal_ = wfyVal_ = wfzVal_ = 0;
		wfx2Val_ = wfy2Val_ = wfDist_ = wfScale_ = 0;
		fxVal_ = fyVal_ = angleRes_ = fDist_ = fDistVal_ = 0;
	}

	u32 SnesCx4::romLinear(u32 addr) {
		// C4GetMemPointer: (bank << 15) | (offset & $7FFF); bank is the top
		// byte of the 24-bit Cx4 address.
		return ((addr & 0xFF0000u) >> 1) | (addr & 0x7FFFu);
	}

	u8 SnesCx4::romByte(const SnesBus &bus, u32 linear) const {
		const auto &rom = bus.rom();
		return linear < rom.size() ? rom[linear] : 0;
	}

	u8 SnesCx4::ramByte(int offset) const {
		return offset >= 0 && offset < static_cast<int>(kRamSize) ? ram_[static_cast<size_t>(offset)] : 0;
	}

	void SnesCx4::ramWrite(int offset, u8 value) {
		if (offset >= 0 && offset < static_cast<int>(kRamSize)) {
			ram_[static_cast<size_t>(offset)] = value;
		}
	}

	u16 SnesCx4::read16(int offset) const {
		return static_cast<u16>(ramByte(offset) | (static_cast<u16>(ramByte(offset + 1)) << 8));
	}

	void SnesCx4::write16(int offset, u16 value) {
		ramWrite(offset, static_cast<u8>(value & 0xFF));
		ramWrite(offset + 1, static_cast<u8>(value >> 8));
	}

	u32 SnesCx4::read24(int offset) const {
		return static_cast<u32>(ramByte(offset)) | (static_cast<u32>(ramByte(offset + 1)) << 8) |
		       (static_cast<u32>(ramByte(offset + 2)) << 16);
	}

	void SnesCx4::write24(int offset, u32 value) {
		ramWrite(offset, static_cast<u8>(value & 0xFF));
		ramWrite(offset + 1, static_cast<u8>((value >> 8) & 0xFF));
		ramWrite(offset + 2, static_cast<u8>((value >> 16) & 0xFF));
	}

	u8 SnesCx4::read(u32 offset) const {
		offset &= 0x1FFFu;
		if (offset == 0x1F5E) {
			return 0;
		}
		return ram_[offset];
	}

	void SnesCx4::write(u32 offset, u8 value, const SnesBus &bus) {
		offset &= 0x1FFFu;
		ram_[offset] = value;
		if (offset == 0x1F4F) {
			executeCommand(value, bus);
		} else if (offset == 0x1F47) {
			loadMemory(bus);
		}
	}

	void SnesCx4::loadMemory(const SnesBus &bus) {
		const u32 source = romLinear(read24(0x1F40));
		const u16 length = read16(0x1F43);
		const u16 dest = static_cast<u16>(read16(0x1F45) & 0x1FFF);
		for (u32 i = 0; i < length; ++i) {
			const int target = static_cast<int>(dest + i);
			if (target >= static_cast<int>(kRamSize)) {
				break;
			}
			ram_[static_cast<size_t>(target)] = romByte(bus, source + i);
		}
	}

	void SnesCx4::transformWireFrame() {
		double x = static_cast<double>(wfxVal_);
		double y = static_cast<double>(wfyVal_);
		double z = static_cast<double>(wfzVal_) - static_cast<double>(0x95);

		double angle = -static_cast<double>(wfx2Val_) * kPi * 2.0 / 128.0;
		const double y2 = y * std::cos(angle) - z * std::sin(angle);
		const double z2 = y * std::sin(angle) + z * std::cos(angle);

		angle = -static_cast<double>(wfy2Val_) * kPi * 2.0 / 128.0;
		const double x2 = x * std::cos(angle) + z2 * std::sin(angle);
		z = x * -std::sin(angle) + z2 * std::cos(angle);

		angle = -static_cast<double>(wfDist_) * kPi * 2.0 / 128.0;
		x = x2 * std::cos(angle) - y2 * std::sin(angle);
		y = x2 * std::sin(angle) + y2 * std::cos(angle);

		const double denom = static_cast<double>(0x90) * (z + static_cast<double>(0x95));
		wfxVal_ = clamp16(x * static_cast<double>(wfScale_) / denom * static_cast<double>(0x95));
		wfyVal_ = clamp16(y * static_cast<double>(wfScale_) / denom * static_cast<double>(0x95));
	}

	void SnesCx4::transformWireFrame2() {
		double x = static_cast<double>(wfxVal_);
		double y = static_cast<double>(wfyVal_);
		double z = static_cast<double>(wfzVal_);

		double angle = -static_cast<double>(wfx2Val_) * kPi * 2.0 / 128.0;
		const double y2 = y * std::cos(angle) - z * std::sin(angle);
		const double z2 = y * std::sin(angle) + z * std::cos(angle);

		angle = -static_cast<double>(wfy2Val_) * kPi * 2.0 / 128.0;
		const double x2 = x * std::cos(angle) + z2 * std::sin(angle);
		z = x * -std::sin(angle) + z2 * std::cos(angle);

		angle = -static_cast<double>(wfDist_) * kPi * 2.0 / 128.0;
		x = x2 * std::cos(angle) - y2 * std::sin(angle);
		y = x2 * std::sin(angle) + y2 * std::cos(angle);

		wfxVal_ = clamp16(x * static_cast<double>(wfScale_) / 0x100);
		wfyVal_ = clamp16(y * static_cast<double>(wfScale_) / 0x100);
	}

	void SnesCx4::calcWireFrame() {
		wfxVal_ = static_cast<int16_t>(wfx2Val_ - wfxVal_);
		wfyVal_ = static_cast<int16_t>(wfy2Val_ - wfyVal_);

		if (std::abs(static_cast<int>(wfxVal_)) > std::abs(static_cast<int>(wfyVal_))) {
			wfDist_ = static_cast<int16_t>(std::abs(static_cast<int>(wfxVal_)) + 1);
			wfyVal_ = clamp16(256.0 * static_cast<double>(wfyVal_) / std::abs(static_cast<int>(wfxVal_)));
			wfxVal_ = wfxVal_ < 0 ? -256 : 256;
		} else if (wfyVal_ != 0) {
			wfDist_ = static_cast<int16_t>(std::abs(static_cast<int>(wfyVal_)) + 1);
			wfxVal_ = clamp16(256.0 * static_cast<double>(wfxVal_) / std::abs(static_cast<int>(wfyVal_)));
			wfyVal_ = wfyVal_ < 0 ? -256 : 256;
		} else {
			wfDist_ = 0;
		}
	}

	void SnesCx4::op0D() {
		const double dist = std::sqrt(static_cast<double>(fyVal_) * static_cast<double>(fyVal_) +
		                              static_cast<double>(fxVal_) * static_cast<double>(fxVal_));
		if (dist == 0.0) {
			return;
		}
		const double factor = static_cast<double>(fDistVal_) / dist;
		fyVal_ = clamp16(static_cast<double>(fyVal_) * factor * 0.99);
		fxVal_ = clamp16(static_cast<double>(fxVal_) * factor * 0.98);
	}

	void SnesCx4::op15() {
		const double dist = std::sqrt(static_cast<double>(fyVal_) * static_cast<double>(fyVal_) +
		                              static_cast<double>(fxVal_) * static_cast<double>(fxVal_));
		fDist_ = clamp16(dist);
	}

	void SnesCx4::op1F() {
		if (fxVal_ == 0) {
			angleRes_ = fyVal_ > 0 ? 0x80 : 0x180;
			return;
		}
		const double angle = std::atan(static_cast<double>(fyVal_) / static_cast<double>(fxVal_));
		int value = static_cast<int>(angle / (kPi * 2.0) * 512.0);
		if (fxVal_ < 0) {
			value += 0x100;
		}
		angleRes_ = static_cast<int16_t>(value & 0x1FF);
	}

	void SnesCx4::executeCommand(u8 command, const SnesBus &bus) {
		// C4 register $7F4D holds the current command family. The special
		// $0E family accepts aligned test commands below $40 and stores the
		// command number shifted in $7F80 (hardware test-register quirk).
		if (ram_[0x1F4D] == 0x0E && command < 0x40 && (command & 3) == 0) {
			ram_[0x1F80] = static_cast<u8>(command >> 2);
			return;
		}

		switch (command) {
			case 0x00:
				processSprites(bus);
				break;
			case 0x01:
				std::memset(ram_.data() + 0x300, 0, 16u * 12u * 3u * 4u);
				drawWireFrame(bus);
				break;
			case 0x05: {
				int32_t tmp = 0x10000;
				const u16 divisor = read16(0x1F83);
				if (divisor != 0) {
					tmp = sar32((tmp / static_cast<int32_t>(divisor)) * static_cast<int32_t>(read16(0x1F81)), 8);
				}
				write16(0x1F80, static_cast<u16>(tmp));
				break;
			}
			case 0x0D:
				fxVal_ = static_cast<int16_t>(read16(0x1F80));
				fyVal_ = static_cast<int16_t>(read16(0x1F83));
				fDistVal_ = static_cast<int16_t>(read16(0x1F86));
				op0D();
				write16(0x1F89, static_cast<u16>(fxVal_));
				write16(0x1F8C, static_cast<u16>(fyVal_));
				break;
			case 0x10: {
				const int angle = static_cast<int>(read16(0x1F80) & 0x1FF);
				int32_t r1 = static_cast<int32_t>(read16(0x1F83));
				if (r1 & 0x8000) {
					r1 |= ~0x7FFF;
				} else {
					r1 &= 0x7FFF;
				}
				int32_t tmp = sar32(r1 * static_cast<int32_t>(cosTable()[static_cast<size_t>(angle)]) * 2, 16);
				write24(0x1F86, static_cast<u32>(tmp));
				tmp = sar32(r1 * static_cast<int32_t>(sinTable()[static_cast<size_t>(angle)]) * 2, 16);
				write24(0x1F89, static_cast<u32>(tmp - sar32(tmp, 6)));
				break;
			}
			case 0x13: {
				const int angle = static_cast<int>(read16(0x1F80) & 0x1FF);
				int32_t tmp = sar32(static_cast<int32_t>(read16(0x1F83)) *
				                        static_cast<int32_t>(cosTable()[static_cast<size_t>(angle)]) * 2,
				                    8);
				write24(0x1F86, static_cast<u32>(tmp));
				tmp = sar32(static_cast<int32_t>(read16(0x1F83)) *
				                    static_cast<int32_t>(sinTable()[static_cast<size_t>(angle)]) * 2,
				            8);
				write24(0x1F89, static_cast<u32>(tmp));
				break;
			}
			case 0x15:
				fxVal_ = static_cast<int16_t>(read16(0x1F80));
				fyVal_ = static_cast<int16_t>(read16(0x1F83));
				op15();
				write16(0x1F80, static_cast<u16>(fDist_));
				break;
			case 0x1F:
				fxVal_ = static_cast<int16_t>(read16(0x1F80));
				fyVal_ = static_cast<int16_t>(read16(0x1F83));
				op1F();
				write16(0x1F86, static_cast<u16>(angleRes_));
				break;
			case 0x22: {
				const int angle1 = static_cast<int>(read16(0x1F8C) & 0x1FF);
				const int angle2 = static_cast<int>(read16(0x1F8F) & 0x1FF);
				const int32_t cos1 = cosTable()[static_cast<size_t>(angle1)];
				const int32_t cos2 = cosTable()[static_cast<size_t>(angle2)];
				const int32_t tan1 = cos1 != 0 ? ((static_cast<int32_t>(sinTable()[static_cast<size_t>(angle1)]) << 16) / cos1)
				                               : static_cast<int32_t>(0x80000000u);
				const int32_t tan2 = cos2 != 0 ? ((static_cast<int32_t>(sinTable()[static_cast<size_t>(angle2)]) << 16) / cos2)
				                               : static_cast<int32_t>(0x80000000u);
				int16_t y = static_cast<int16_t>(read16(0x1F83) - read16(0x1F89));
				const int32_t base = static_cast<int32_t>(read16(0x1F80));
				const int32_t leftBase = static_cast<int32_t>(read16(0x1F86));
				const int32_t width = static_cast<int32_t>(read16(0x1F93));
				for (int j = 0; j < 225; ++j) {
					int16_t left = 0;
					int16_t right = 0;
					if (y >= 0) {
						left = static_cast<int16_t>(sar32(tan1 * static_cast<int32_t>(y), 16) - base + leftBase);
						right = static_cast<int16_t>(sar32(tan2 * static_cast<int32_t>(y), 16) - base + leftBase + width);
						if (left < 0 && right < 0) {
							left = 1;
							right = 0;
						} else if (left < 0) {
							left = 0;
						} else if (right < 0) {
							right = 0;
						}
						if (left > 255 && right > 255) {
							left = 255;
							right = 254;
						} else if (left > 255) {
							left = 255;
						} else if (right > 255) {
							right = 255;
						}
					} else {
						left = 1;
						right = 0;
					}
					ramWrite(0x800 + j, static_cast<u8>(left));
					ramWrite(0x900 + j, static_cast<u8>(right));
					++y;
				}
				break;
			}
			case 0x25: {
				const int32_t foo = static_cast<int32_t>(read24(0x1F80));
				const int32_t bar = static_cast<int32_t>(read24(0x1F83));
				write24(0x1F80, static_cast<u32>(static_cast<int32_t>(static_cast<uint32_t>(foo) * static_cast<uint32_t>(bar))));
				break;
			}
			case 0x2D:
				wfxVal_ = static_cast<int16_t>(read16(0x1F81));
				wfyVal_ = static_cast<int16_t>(read16(0x1F84));
				wfzVal_ = static_cast<int16_t>(read16(0x1F87));
				wfx2Val_ = ramByte(0x1F89);
				wfy2Val_ = ramByte(0x1F8A);
				wfDist_ = ramByte(0x1F8B);
				wfScale_ = static_cast<int16_t>(read16(0x1F90));
				transformWireFrame2();
				write16(0x1F80, static_cast<u16>(wfxVal_));
				write16(0x1F83, static_cast<u16>(wfyVal_));
				break;
			case 0x40: {
				u16 sum = 0;
				for (int i = 0; i < 0x800; ++i) {
					sum = static_cast<u16>(sum + ram_[static_cast<size_t>(i)]);
				}
				write16(0x1F80, sum);
				break;
			}
			case 0x54: {
				int64_t a = static_cast<int64_t>(read24(0x1F80));
				if ((a >> 23) & 1) {
					a |= static_cast<int64_t>(0xFFFFFFFFFF000000ull);
				}
				a *= a;
				write24(0x1F83, static_cast<u32>(a));
				write24(0x1F86, static_cast<u32>(a >> 24));
				break;
			}
			case 0x5C:
				std::memcpy(ram_.data(), kTestPattern, sizeof kTestPattern);
				break;
			case 0x89:
				ram_[0x1F80] = 0x36;
				ram_[0x1F81] = 0x43;
				ram_[0x1F82] = 0x05;
				break;
			default:
				break;
		}
	}

	void SnesCx4::convertOam(const SnesBus &bus) {
		int oamPtr = static_cast<int>(ram_[0x626]) << 2;
		for (int i = 0x1FD; i > oamPtr; i -= 4) {
			ramWrite(i, 0xE0);
		}
		int oamPtr2 = 0x200 + (static_cast<int>(ram_[0x626]) >> 2);
		const u16 globalX = read16(0x621);
		const u16 globalY = read16(0x623);

		if (ram_[0x620] != 0) {
			int sprCount = 128 - static_cast<int>(ram_[0x626]);
			int offset = (static_cast<int>(ram_[0x626]) & 3) * 2;
			int srcPtr = 0x220;
			for (int i = ram_[0x620]; i > 0 && sprCount > 0; --i, srcPtr += 16) {
				const int16_t sprX = static_cast<int16_t>(read16(srcPtr) - globalX);
				const int16_t sprY = static_cast<int16_t>(read16(srcPtr + 2) - globalY);
				const u8 sprName = ramByte(srcPtr + 5);
				const u8 sprAttr = static_cast<u8>(ramByte(srcPtr + 4) | ramByte(srcPtr + 6));
				const u32 subBase = romLinear(read24(srcPtr + 7));
				const u8 first = romByte(bus, subBase);
				if (first != 0) {
					for (int s = 0; s < first && sprCount > 0; ++s) {
						const u32 sub = subBase + 1 + static_cast<u32>(s) * 4;
						const u8 flags = romByte(bus, sub + 0);
						int16_t x = static_cast<int8_t>(romByte(bus, sub + 1));
						if (sprAttr & 0x40) {
							x = static_cast<int16_t>(-static_cast<int>(x) - ((flags & 0x20) ? 16 : 8));
						}
						x = static_cast<int16_t>(x + sprX);
						if (x >= -16 && x <= 272) {
							int16_t y = static_cast<int8_t>(romByte(bus, sub + 2));
							if (sprAttr & 0x80) {
								y = static_cast<int16_t>(-static_cast<int>(y) - ((flags & 0x20) ? 16 : 8));
							}
							y = static_cast<int16_t>(y + sprY);
							if (y >= -16 && y <= 224) {
								ramWrite(oamPtr + 0, static_cast<u8>(x & 0xFF));
								ramWrite(oamPtr + 1, static_cast<u8>(y));
								ramWrite(oamPtr + 2, static_cast<u8>(sprName + romByte(bus, sub + 3)));
								ramWrite(oamPtr + 3, static_cast<u8>(sprAttr ^ (flags & 0xC0)));
								u8 hi = static_cast<u8>(ramByte(oamPtr2) & ~(3u << offset));
								if (x & 0x100) {
									hi = static_cast<u8>(hi | (1u << offset));
								}
								if (flags & 0x20) {
									hi = static_cast<u8>(hi | (2u << offset));
								}
								ramWrite(oamPtr2, hi);
								oamPtr += 4;
								--sprCount;
								offset = (offset + 2) & 6;
								if (offset == 0) {
									++oamPtr2;
								}
							}
						}
					}
				} else if (sprCount > 0) {
					ramWrite(oamPtr + 0, static_cast<u8>(sprX & 0xFF));
					ramWrite(oamPtr + 1, static_cast<u8>(sprY));
					ramWrite(oamPtr + 2, sprName);
					ramWrite(oamPtr + 3, sprAttr);
					u8 hi = static_cast<u8>(ramByte(oamPtr2) & ~(3u << offset));
					if (sprX & 0x100) {
						hi = static_cast<u8>(hi | (3u << offset));
					} else {
						hi = static_cast<u8>(hi | (2u << offset));
					}
					ramWrite(oamPtr2, hi);
					oamPtr += 4;
					--sprCount;
					offset = (offset + 2) & 6;
					if (offset == 0) {
						++oamPtr2;
					}
				}
			}
		}
	}

	void SnesCx4::doScaleRotate(int rowPadding) {
		int32_t xScale = static_cast<int32_t>(read16(0x1F8F));
		if (xScale & 0x8000) {
			xScale = 0x7FFF;
		}
		int32_t yScale = static_cast<int32_t>(read16(0x1F92));
		if (yScale & 0x8000) {
			yScale = 0x7FFF;
		}

		const int angle = static_cast<int>(read16(0x1F80));
		int16_t a = 0, b = 0, c = 0, d = 0;
		if (angle == 0) {
			a = static_cast<int16_t>(xScale);
			d = static_cast<int16_t>(yScale);
		} else if (angle == 128) {
			b = static_cast<int16_t>(-yScale);
			c = static_cast<int16_t>(xScale);
		} else if (angle == 256) {
			a = static_cast<int16_t>(-xScale);
			d = static_cast<int16_t>(-yScale);
		} else if (angle == 384) {
			b = static_cast<int16_t>(yScale);
			c = static_cast<int16_t>(-xScale);
		} else {
			const int idx = angle & 0x1FF;
			const int32_t sn = sinTable()[static_cast<size_t>(idx)];
			const int32_t cs = cosTable()[static_cast<size_t>(idx)];
			a = static_cast<int16_t>(sar32(cs * xScale, 15));
			b = static_cast<int16_t>(-sar32(sn * yScale, 15));
			c = static_cast<int16_t>(sar32(sn * xScale, 15));
			d = static_cast<int16_t>(sar32(cs * yScale, 15));
		}

		const int w = static_cast<int>(ram_[0x1F89]) & ~7;
		const int h = static_cast<int>(ram_[0x1F8C]) & ~7;
		const int clearSize = (w + rowPadding / 4) * h / 2;
		std::memset(ram_.data(), 0, static_cast<size_t>(std::clamp(clearSize, 0, static_cast<int>(kRamSize))));

		const int32_t cx = static_cast<int16_t>(read16(0x1F83));
		const int32_t cy = static_cast<int16_t>(read16(0x1F86));
		int32_t lineX = (cx << 12) - cx * a - cx * b;
		int32_t lineY = (cy << 12) - cy * c - cy * d;

		int outIdx = 0;
		u8 bit = 0x80;
		for (int y = 0; y < h; ++y) {
			u32 x = static_cast<u32>(lineX);
			u32 yy = static_cast<u32>(lineY);
			for (int px = 0; px < w; ++px) {
				u8 value = 0;
				if ((x >> 12) < static_cast<u32>(w) && (yy >> 12) < static_cast<u32>(h)) {
					const u32 addr = (yy >> 12) * static_cast<u32>(w) + (x >> 12);
					value = ramByte(0x600 + static_cast<int>(addr >> 1));
					if (addr & 1) {
						value = static_cast<u8>(value >> 4);
					}
				}
				if (value & 1) {
					ramWrite(outIdx, static_cast<u8>(ramByte(outIdx) | bit));
				}
				if (value & 2) {
					ramWrite(outIdx + 1, static_cast<u8>(ramByte(outIdx + 1) | bit));
				}
				if (value & 4) {
					ramWrite(outIdx + 16, static_cast<u8>(ramByte(outIdx + 16) | bit));
				}
				if (value & 8) {
					ramWrite(outIdx + 17, static_cast<u8>(ramByte(outIdx + 17) | bit));
				}
				bit = static_cast<u8>(bit >> 1);
				if (bit == 0) {
					bit = 0x80;
					outIdx += 32;
				}
				x += static_cast<u32>(static_cast<int32_t>(a));
				yy += static_cast<u32>(static_cast<int32_t>(c));
			}
			outIdx += 2 + rowPadding;
			if (outIdx & 0x10) {
				outIdx &= ~0x10;
			} else {
				outIdx -= w * 4 + rowPadding;
			}
			lineX += b;
			lineY += d;
		}
	}

	void SnesCx4::drawLine(int32_t x1, int32_t y1, int16_t z1, int32_t x2, int32_t y2, int16_t z2, u8 color) {
		wfxVal_ = static_cast<int16_t>(x1);
		wfyVal_ = static_cast<int16_t>(y1);
		wfzVal_ = z1;
		wfScale_ = ram_[0x1F90];
		wfx2Val_ = ram_[0x1F86];
		wfy2Val_ = ram_[0x1F87];
		wfDist_ = ram_[0x1F88];
		transformWireFrame2();
		x1 = (static_cast<int32_t>(wfxVal_) + 48) << 8;
		y1 = (static_cast<int32_t>(wfyVal_) + 48) << 8;

		wfxVal_ = static_cast<int16_t>(x2);
		wfyVal_ = static_cast<int16_t>(y2);
		wfzVal_ = z2;
		transformWireFrame2();
		x2 = (static_cast<int32_t>(wfxVal_) + 48) << 8;
		y2 = (static_cast<int32_t>(wfyVal_) + 48) << 8;

		wfxVal_ = static_cast<int16_t>(x1 >> 8);
		wfyVal_ = static_cast<int16_t>(y1 >> 8);
		wfx2Val_ = static_cast<int16_t>(x2 >> 8);
		wfy2Val_ = static_cast<int16_t>(y2 >> 8);
		calcWireFrame();
		x2 = static_cast<int16_t>(wfxVal_);
		y2 = static_cast<int16_t>(wfyVal_);

		for (int i = wfDist_ != 0 ? wfDist_ : 1; i > 0; --i) {
			if (x1 > 0xFF && y1 > 0xFF && x1 < 0x6000 && y1 < 0x6000) {
				const int sy = (y1 >> 8) >> 3;
				const int sx = (x1 >> 8) >> 3;
				const int addr = (sy << 8) - (sy << 6) + (sx << 4) + (((y1 >> 8) & 7) * 2);
				const u8 bit = static_cast<u8>(0x80 >> ((x1 >> 8) & 7));
				ramWrite(addr + 0x300, static_cast<u8>(ramByte(addr + 0x300) & ~bit));
				ramWrite(addr + 0x301, static_cast<u8>(ramByte(addr + 0x301) & ~bit));
				if (color & 1) {
					ramWrite(addr + 0x300, static_cast<u8>(ramByte(addr + 0x300) | bit));
				}
				if (color & 2) {
					ramWrite(addr + 0x301, static_cast<u8>(ramByte(addr + 0x301) | bit));
				}
			}
			x1 += x2;
			y1 += y2;
		}
	}

	void SnesCx4::drawWireFrame(const SnesBus &bus) {
		const u32 linesBase = romLinear(read24(0x1F80));
		for (int i = 0; i < ram_[0x295]; ++i) {
			const u32 lineOffset = linesBase + static_cast<u32>(i) * 5;
			u8 line[5];
			for (int j = 0; j < 5; ++j) {
				line[j] = romByte(bus, lineOffset + static_cast<u32>(j));
			}
			u32 point1Addr = 0;
			if (line[0] == 0xFF && line[1] == 0xFF) {
				int tmp = i - 1;
				u8 tmp2 = 0xFF, tmp3 = 0xFF;
				for (; tmp >= 0; --tmp) {
					const u32 off = linesBase + static_cast<u32>(tmp) * 5;
					tmp2 = romByte(bus, off + 2);
					tmp3 = romByte(bus, off + 3);
					if (!(tmp2 == 0xFF && tmp3 == 0xFF)) {
						break;
					}
				}
				point1Addr = (static_cast<u32>(ram_[0x1F82]) << 16) | (static_cast<u32>(tmp2) << 8) | tmp3;
			} else {
				point1Addr = (static_cast<u32>(ram_[0x1F82]) << 16) | (static_cast<u32>(line[0]) << 8) | line[1];
			}
			const u32 point2Addr = (static_cast<u32>(ram_[0x1F82]) << 16) | (static_cast<u32>(line[2]) << 8) | line[3];
			const u32 p1 = romLinear(point1Addr);
			const u32 p2 = romLinear(point2Addr);
			auto pointWord = [&](u32 base, u32 off) -> int16_t {
				return static_cast<int16_t>((static_cast<u16>(romByte(bus, base + off)) << 8) |
				                            static_cast<u16>(romByte(bus, base + off + 1)));
			};
			const int16_t x1 = pointWord(p1, 0);
			const int16_t y1 = pointWord(p1, 2);
			const int16_t z1 = pointWord(p1, 4);
			const int16_t x2 = pointWord(p2, 0);
			const int16_t y2 = pointWord(p2, 2);
			const int16_t z2 = pointWord(p2, 4);
			drawLine(x1, y1, z1, x2, y2, z2, line[4]);
		}
	}

	void SnesCx4::transformLines() {
		wfx2Val_ = ram_[0x1F83];
		wfy2Val_ = ram_[0x1F86];
		wfDist_ = ram_[0x1F89];
		wfScale_ = ram_[0x1F8C];

		int vertexPtr = 0;
		for (int i = read16(0x1F80); i > 0; --i, vertexPtr += 0x10) {
			wfxVal_ = static_cast<int16_t>(read16(vertexPtr + 1));
			wfyVal_ = static_cast<int16_t>(read16(vertexPtr + 5));
			wfzVal_ = static_cast<int16_t>(read16(vertexPtr + 9));
			transformWireFrame();
			write16(vertexPtr + 1, static_cast<u16>(wfxVal_ + 0x80));
			write16(vertexPtr + 5, static_cast<u16>(wfyVal_ + 0x50));
		}

		write16(0x600, 23);
		write16(0x602, 0x60);
		write16(0x605, 0x40);
		write16(0x600 + 8, 23);
		write16(0x602 + 8, 0x60);
		write16(0x605 + 8, 0x40);

		int ptr = 0xB02;
		int ptr2 = 0;
		for (int i = read16(0xB00); i > 0; --i, ptr += 2, ptr2 += 8) {
			wfxVal_ = static_cast<int16_t>(read16((ramByte(ptr) << 4) + 1));
			wfyVal_ = static_cast<int16_t>(read16((ramByte(ptr) << 4) + 5));
			wfx2Val_ = static_cast<int16_t>(read16((ramByte(ptr + 1) << 4) + 1));
			wfy2Val_ = static_cast<int16_t>(read16((ramByte(ptr + 1) << 4) + 5));
			calcWireFrame();
			write16(ptr2 + 0x600, static_cast<u16>(wfDist_ != 0 ? wfDist_ : 1));
			write16(ptr2 + 0x602, static_cast<u16>(wfxVal_));
			write16(ptr2 + 0x605, static_cast<u16>(wfyVal_));
		}
	}

	void SnesCx4::bitPlaneWave() {
		static constexpr int kBitmapOffsets[40] = {
			0x0000, 0x0002, 0x0004, 0x0006, 0x0008, 0x000A, 0x000C, 0x000E,
			0x0200, 0x0202, 0x0204, 0x0206, 0x0208, 0x020A, 0x020C, 0x020E,
			0x0400, 0x0402, 0x0404, 0x0406, 0x0408, 0x040A, 0x040C, 0x040E,
			0x0600, 0x0602, 0x0604, 0x0606, 0x0608, 0x060A, 0x060C, 0x060E,
			0x0800, 0x0802, 0x0804, 0x0806, 0x0808, 0x080A, 0x080C, 0x080E,
		};

		int dst = 0;
		u32 wavePtr = ram_[0x1F83];
		u16 mask1 = 0xC0C0;
		u16 mask2 = 0x3F3F;
		auto runGroup = [&](int tableBase) {
			do {
				int height = -static_cast<int>(static_cast<int8_t>(ramByte(static_cast<int>(wavePtr) + 0xB00))) - 16;
				for (int i = 0; i < 40; ++i) {
					const int off = dst + kBitmapOffsets[i];
					u16 tmp = static_cast<u16>(read16(off) & mask2);
					if (height >= 0) {
						if (height < 8) {
							tmp = static_cast<u16>(tmp | (mask1 & read16(tableBase + height * 2)));
						} else {
							tmp = static_cast<u16>(tmp | (mask1 & 0xFF00));
						}
					}
					write16(off, tmp);
					++height;
				}
				wavePtr = (wavePtr + 1) & 0x7F;
				mask1 = static_cast<u16>((mask1 >> 2) | (mask1 << 6));
				mask2 = static_cast<u16>((mask2 >> 2) | (mask2 << 6));
			} while (mask1 != 0xC0C0);
		};

		for (int j = 0; j < 0x10; ++j) {
			runGroup(0xA00);
			dst += 16;
			runGroup(0xA10);
			dst += 16;
		}
	}

	void SnesCx4::spriteDisintegrate() {
		const int width = ram_[0x1F89];
		const int height = ram_[0x1F8C];
		const int32_t cx = static_cast<int16_t>(read16(0x1F80));
		const int32_t cy = static_cast<int16_t>(read16(0x1F83));
		const int32_t scaleX = static_cast<int16_t>(read16(0x1F86));
		const int32_t scaleY = static_cast<int16_t>(read16(0x1F8F));
		const u32 startX = static_cast<u32>(-cx * scaleX + (cx << 8));
		const u32 startY = static_cast<u32>(-cy * scaleY + (cy << 8));

		int src = 0x600;
		const int clearSize = width * height / 2;
		std::memset(ram_.data(), 0, static_cast<size_t>(std::clamp(clearSize, 0, static_cast<int>(kRamSize))));
		u32 y = startY;
		for (int i = 0; i < height; ++i, y += static_cast<u32>(scaleY)) {
			u32 x = startX;
			for (int j = 0; j < width; ++j, x += static_cast<u32>(scaleX)) {
				if ((x >> 8) < static_cast<u32>(width) && (y >> 8) < static_cast<u32>(height) &&
				    (y >> 8) * static_cast<u32>(width) + (x >> 8) < 0x2000u) {
					const u8 pixel = (j & 1) ? static_cast<u8>(ramByte(src) >> 4) : ramByte(src);
					const int idx = static_cast<int>((y >> 11) * static_cast<u32>(width) * 4u + (x >> 11) * 32u +
					                                 ((y >> 8) & 7u) * 2u);
					const u8 mask = static_cast<u8>(0x80 >> ((x >> 8) & 7u));
					if (pixel & 1) {
						ramWrite(idx, static_cast<u8>(ramByte(idx) | mask));
					}
					if (pixel & 2) {
						ramWrite(idx + 1, static_cast<u8>(ramByte(idx + 1) | mask));
					}
					if (pixel & 4) {
						ramWrite(idx + 16, static_cast<u8>(ramByte(idx + 16) | mask));
					}
					if (pixel & 8) {
						ramWrite(idx + 17, static_cast<u8>(ramByte(idx + 17) | mask));
					}
				}
				if (j & 1) {
					++src;
				}
			}
		}
	}

	void SnesCx4::processSprites(const SnesBus &bus) {
		switch (ram_[0x1F4D]) {
			case 0x00:
				convertOam(bus);
				break;
			case 0x03:
				doScaleRotate(0);
				break;
			case 0x05:
				transformLines();
				break;
			case 0x07:
				doScaleRotate(64);
				break;
			case 0x08:
				drawWireFrame(bus);
				break;
			case 0x0B:
				spriteDisintegrate();
				break;
			case 0x0C:
				bitPlaneWave();
				break;
			default:
				break;
		}
	}

} // namespace RetroRecomp::snes
