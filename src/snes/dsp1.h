#pragma once
// Experimental DSP-1 coprocessor command layer (NEC uPD7725 based chip used by
// Super Mario Kart and other titles). Models the CPU data/status port protocol
// and the high-level arithmetic/projection command set.
#include "common/types.h"
#include <array>

namespace RetroRecomp::snes {

	class SnesDsp1 {
	public:
		SnesDsp1();

		void configure(u16 boundary) {
			boundary_ = boundary;
		}
		void reset();

		u8 read(u16 address);
		void write(u16 address, u8 value);

	private:
		u16 boundary_ = 0;
		u8 command_ = 0;
		bool waiting4command_ = true;
		bool firstParameter_ = true;
		int inCount_ = 0;
		int inIndex_ = 0;
		int outCount_ = 0;
		int outIndex_ = 0;
		std::array<u8, 16> parameters_ {};
		std::array<u8, 2048> output_ {};

		// State shared between projection setup (command 02), raster (0A/1A),
		// target (0E) and project-object (06).
		s16 sinAas_ = 0;
		s16 cosAas_ = 0;
		s16 sinAzs_ = 0;
		s16 cosAzs_ = 0;
		s16 nx_ = 0;
		s16 ny_ = 0;
		s16 nz_ = 0;
		s16 centreX_ = 0;
		s16 centreY_ = 0;
		s16 gx_ = 0;
		s16 gy_ = 0;
		s16 gz_ = 0;
		s16 eLes_ = 0;
		s16 cLes_ = 0;
		s16 gLes_ = 0;
		s16 vPlaneC_ = 0;
		s16 vPlaneE_ = 0;
		s16 vOffset_ = 0;
		s16 secAzsC1_ = 0;
		s16 secAzsE1_ = 0;
		s16 secAzsC2_ = 0;
		s16 secAzsE2_ = 0;
		s16 rasterVs_ = 0;
		s16 rasterAA_ = 0;
		s16 rasterAB_ = 0;
		s16 rasterAC_ = 0;
		s16 rasterAD_ = 0;

		// Attitude matrices installed by commands 01/11/21 and consumed by
		// 03/13/23, 0B/1B/2B and 0D/1D/2D.
		s16 matrixA_[3][3] {};
		s16 matrixB_[3][3] {};
		s16 matrixC_[3][3] {};

		static s16 sinAngle(s16 angle);
		static s16 cosAngle(s16 angle);
		static void inverse(s16 coefficient, s16 exponent, s16 &outCoefficient, s16 &outExponent);
		static void normalize(s16 m, s16 &coefficient, s16 &exponent);
		static void normalizeDouble(s32 product, s16 &coefficient, s16 &exponent);
		static s16 truncate(s16 c, s16 e);

		void parameter(s16 fx, s16 fy, s16 fz, s16 lfe, s16 les, s16 aas, s16 azs,
		               s16 &vof, s16 &vva, s16 &cx, s16 &cy);
		void raster(s16 vs, s16 &an, s16 &bn, s16 &cn, s16 &dn);
		void target(s16 h, s16 v, s16 &x, s16 &y);
		void project(s16 x, s16 y, s16 z, s16 &h, s16 &v, s16 &m);
		void setAttitudeMatrix(s16 m, s16 zr, s16 yr, s16 xr, s16 matrix[3][3]);
		void computeRasterCommand();

		u16 parameterWord(int byteIndex) const {
			return static_cast<u16>(parameters_[byteIndex] |
			                        (static_cast<u16>(parameters_[byteIndex + 1]) << 8));
		}
		s16 parameterSigned(int byteIndex) const {
			return static_cast<s16>(parameterWord(byteIndex));
		}
		void setOutputWord(int byteIndex, u16 value) {
			output_[byteIndex] = static_cast<u8>(value & 0xFF);
			output_[byteIndex + 1] = static_cast<u8>((value >> 8) & 0xFF);
		}

		void startCommand(u8 byte);
		void finishCommand();
		void executeCommand();
	};

} // namespace RetroRecomp::snes
