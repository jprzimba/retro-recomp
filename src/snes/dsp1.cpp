#include "snes/dsp1.h"
#include "snes/dsp1_tables.h"
#include <algorithm>
#include <cstring>

namespace RetroRecomp::snes {

	namespace {
		using namespace dsp1_tables;

		s16 toS16(u16 v) {
			return static_cast<s16>(v);
		}
		u16 toU16(s16 v) {
			return static_cast<u16>(v);
		}
		s32 mulShift(s16 a, s16 b) {
			return (static_cast<s32>(a) * static_cast<s32>(b)) >> 15;
		}
	}

	SnesDsp1::SnesDsp1() = default;

	void SnesDsp1::reset() {
		command_ = 0;
		waiting4command_ = true;
		firstParameter_ = true;
		inCount_ = 0;
		inIndex_ = 0;
		outCount_ = 0;
		outIndex_ = 0;
		parameters_.fill(0);
		output_.fill(0);
		sinAas_ = cosAas_ = sinAzs_ = cosAzs_ = 0;
		nx_ = ny_ = nz_ = 0;
		centreX_ = centreY_ = gx_ = gy_ = gz_ = 0;
		eLes_ = cLes_ = gLes_ = 0;
		vPlaneC_ = vPlaneE_ = vOffset_ = 0;
		secAzsC1_ = secAzsE1_ = secAzsC2_ = secAzsE2_ = 0;
		rasterVs_ = rasterAA_ = rasterAB_ = rasterAC_ = rasterAD_ = 0;
		std::memset(matrixA_, 0, sizeof matrixA_);
		std::memset(matrixB_, 0, sizeof matrixB_);
		std::memset(matrixC_, 0, sizeof matrixC_);
	}

	s16 SnesDsp1::sinAngle(s16 angle) {
		if (angle < 0) {
			if (angle == -32768) {
				return 0;
			}
			return static_cast<s16>(-sinAngle(static_cast<s16>(-angle)));
		}
		s32 s = kSin[angle >> 8] +
			static_cast<s32>((static_cast<s32>(kMul[angle & 0xFF]) * kSin[0x40 + (angle >> 8)]) >> 15);
		if (s > 32767) {
			s = 32767;
		}
		return static_cast<s16>(s);
	}

	s16 SnesDsp1::cosAngle(s16 angle) {
		if (angle < 0) {
			if (angle == -32768) {
				return static_cast<s16>(-32768);
			}
			angle = static_cast<s16>(-angle);
		}
		s32 s = kSin[0x40 + (angle >> 8)] -
			static_cast<s32>((static_cast<s32>(kMul[angle & 0xFF]) * kSin[angle >> 8]) >> 15);
		if (s < -32768) {
			s = -32767;
		}
		return static_cast<s16>(s);
	}

	void SnesDsp1::inverse(s16 coefficient, s16 exponent, s16 &outCoefficient, s16 &outExponent) {
		if (coefficient == 0) {
			outCoefficient = 0x7FFF;
			outExponent = 0x002F;
			return;
		}
		s16 sign = 1;
		if (coefficient < 0) {
			if (coefficient < -32767) {
				coefficient = -32767;
			}
			coefficient = static_cast<s16>(-coefficient);
			sign = -1;
		}
		while (coefficient < 0x4000) {
			coefficient = static_cast<s16>(coefficient << 1);
			--exponent;
		}
		if (coefficient == 0x4000) {
			if (sign == 1) {
				outCoefficient = 0x7FFF;
			} else {
				outCoefficient = static_cast<s16>(-0x4000);
				--exponent;
			}
		} else {
			s16 i = static_cast<s16>(kRom[((coefficient - 0x4000) >> 7) + 0x0065]);
			i = static_cast<s16>((i + ((-static_cast<s32>(i) *
				static_cast<s32>(static_cast<s16>((static_cast<s32>(coefficient) * i) >> 15))) >> 15)) << 1);
			i = static_cast<s16>((i + ((-static_cast<s32>(i) *
				static_cast<s32>(static_cast<s16>((static_cast<s32>(coefficient) * i) >> 15))) >> 15)) << 1);
			outCoefficient = static_cast<s16>(i * sign);
		}
		outExponent = static_cast<s16>(1 - exponent);
	}

	void SnesDsp1::normalize(s16 m, s16 &coefficient, s16 &exponent) {
		s16 e = 0;
		s16 i = 0x4000;
		if (m < 0) {
			while ((m & i) && i) {
				i = static_cast<s16>(i >> 1);
				++e;
			}
		} else {
			while (!(m & i) && i) {
				i = static_cast<s16>(i >> 1);
				++e;
			}
		}
		if (e > 0) {
			coefficient = static_cast<s16>((static_cast<s32>(m) * kRom[0x0021 + e]) << 1);
		} else {
			coefficient = m;
		}
		exponent = static_cast<s16>(exponent - e);
	}

	void SnesDsp1::normalizeDouble(s32 product, s16 &coefficient, s16 &exponent) {
		s16 n = static_cast<s16>(product & 0x7FFF);
		s16 m = static_cast<s16>(product >> 15);
		s16 e = 0;
		s16 i = 0x4000;
		if (m < 0) {
			while ((m & i) && i) {
				i = static_cast<s16>(i >> 1);
				++e;
			}
		} else {
			while (!(m & i) && i) {
				i = static_cast<s16>(i >> 1);
				++e;
			}
		}
		if (e > 0) {
			coefficient = static_cast<s16>((static_cast<s32>(m) * kRom[0x0021 + e]) << 1);
			if (e < 15) {
				coefficient = static_cast<s16>(coefficient +
					((static_cast<s32>(n) * kRom[0x0040 - e]) >> 15));
			} else {
				i = 0x4000;
				if (m < 0) {
					while ((n & i) && i) {
						i = static_cast<s16>(i >> 1);
						++e;
					}
				} else {
					while (!(n & i) && i) {
						i = static_cast<s16>(i >> 1);
						++e;
					}
				}
				if (e > 15) {
					coefficient = static_cast<s16>((static_cast<s32>(n) * kRom[0x0012 + e]) << 1);
				} else {
					coefficient = static_cast<s16>(coefficient + n);
				}
			}
		} else {
			coefficient = m;
		}
		exponent = e;
	}

	s16 SnesDsp1::truncate(s16 c, s16 e) {
		if (e > 0) {
			if (c > 0) {
				return 32767;
			}
			if (c < 0) {
				return -32767;
			}
		} else if (e < 0) {
			return static_cast<s16>((static_cast<s32>(c) * kRom[0x0031 + e]) >> 15);
		}
		return c;
	}

	void SnesDsp1::parameter(s16 fx, s16 fy, s16 fz, s16 lfe, s16 les, s16 aas, s16 azs,
	                         s16 &vof, s16 &vva, s16 &cx, s16 &cy) {
		static constexpr s16 kMaxAzsExp[16] = {
			0x38B4, 0x38B7, 0x38BA, 0x38BE, 0x38C0, 0x38C4, 0x38C7, 0x38CA,
			0x38CE, 0x38D0, 0x38D4, 0x38D7, 0x38DA, 0x38DD, 0x38E0, 0x38E4
		};
		s16 csec = 0;
		s16 c = 0;
		s16 e = 0;
		s16 aux = 0;
		s16 centreZ = 0;
		s16 azsClipped = azs;

		sinAas_ = sinAngle(aas);
		cosAas_ = cosAngle(aas);
		sinAzs_ = sinAngle(azs);
		cosAzs_ = cosAngle(azs);

		nx_ = static_cast<s16>((static_cast<s32>(sinAzs_) * -sinAas_) >> 15);
		ny_ = static_cast<s16>((static_cast<s32>(sinAzs_) * cosAas_) >> 15);
		nz_ = static_cast<s16>((static_cast<s32>(cosAzs_) * 0x7FFF) >> 15);

		const s16 lfeNx = static_cast<s16>((static_cast<s32>(lfe) * nx_) >> 15);
		const s16 lfeNy = static_cast<s16>((static_cast<s32>(lfe) * ny_) >> 15);
		const s16 lfeNz = static_cast<s16>((static_cast<s32>(lfe) * nz_) >> 15);

		centreX_ = static_cast<s16>(fx + lfeNx);
		centreY_ = static_cast<s16>(fy + lfeNy);
		centreZ = static_cast<s16>(fz + lfeNz);

		const s16 lesNx = static_cast<s16>((static_cast<s32>(les) * nx_) >> 15);
		const s16 lesNy = static_cast<s16>((static_cast<s32>(les) * ny_) >> 15);
		const s16 lesNz = static_cast<s16>((static_cast<s32>(les) * nz_) >> 15);

		gx_ = static_cast<s16>(centreX_ - lesNx);
		gy_ = static_cast<s16>(centreY_ - lesNy);
		gz_ = static_cast<s16>(centreZ - lesNz);

		eLes_ = 0;
		normalize(les, cLes_, eLes_);
		gLes_ = les;

		e = 0;
		normalize(centreZ, c, e);
		vPlaneC_ = c;
		vPlaneE_ = e;

		s16 maxAzs = kMaxAzsExp[-e];
		if (azsClipped < 0) {
			maxAzs = static_cast<s16>(-maxAzs);
			if (azsClipped < static_cast<s16>(maxAzs + 1)) {
				azsClipped = static_cast<s16>(maxAzs + 1);
			}
		} else if (azsClipped > maxAzs) {
			azsClipped = maxAzs;
		}

		sinAzs_ = sinAngle(azsClipped);
		cosAzs_ = cosAngle(azsClipped);

		inverse(cosAzs_, 0, secAzsC1_, secAzsE1_);
		normalize(static_cast<s16>((static_cast<s32>(c) * secAzsC1_) >> 15), c, e);
		e = static_cast<s16>(e + secAzsE1_);

		c = static_cast<s16>((static_cast<s32>(truncate(c, e)) * sinAzs_) >> 15);
		centreX_ = static_cast<s16>(centreX_ + ((static_cast<s32>(c) * sinAas_) >> 15));
		centreY_ = static_cast<s16>(centreY_ - ((static_cast<s32>(c) * cosAas_) >> 15));
		cx = centreX_;
		cy = centreY_;

		vof = 0;
		if (azs != azsClipped || azs == maxAzs) {
			if (azs == -32768) {
				azs = -32767;
			}
			c = static_cast<s16>(azs - maxAzs);
			if (c >= 0) {
				--c;
			}
			aux = static_cast<s16>(~static_cast<s16>(c << 2));

			c = static_cast<s16>((static_cast<s32>(aux) * kRom[0x0328]) >> 15);
			c = static_cast<s16>(((static_cast<s32>(c) * aux) >> 15) + kRom[0x0327]);
			vof = static_cast<s16>(vof - ((((static_cast<s32>(c) * aux) >> 15) * les) >> 15));

			c = static_cast<s16>((static_cast<s32>(aux) * aux) >> 15);
			aux = static_cast<s16>(((static_cast<s32>(c) * kRom[0x0324]) >> 15) + kRom[0x0325]);
			cosAzs_ = static_cast<s16>(cosAzs_ + ((((static_cast<s32>(c) * aux) >> 15) * cosAzs_) >> 15));
		}

		vOffset_ = static_cast<s16>((static_cast<s32>(les) * cosAzs_) >> 15);
		inverse(sinAzs_, 0, csec, e);
		normalize(vOffset_, c, e);
		normalize(static_cast<s16>((static_cast<s32>(c) * csec) >> 15), c, e);
		if (c == -32768) {
			c = static_cast<s16>(c >> 1);
			++e;
		}
		vva = truncate(static_cast<s16>(-c), e);
		inverse(cosAzs_, 0, secAzsC2_, secAzsE2_);
	}

	void SnesDsp1::raster(s16 vs, s16 &an, s16 &bn, s16 &cn, s16 &dn) {
		s16 c = 0;
		s16 e = 7;
		inverse(static_cast<s16>(((static_cast<s32>(vs) * sinAzs_) >> 15) + vOffset_), e, c, e);
		e = static_cast<s16>(e + vPlaneE_);
		const s16 c1 = static_cast<s16>((static_cast<s32>(c) * vPlaneC_) >> 15);
		s16 e1 = static_cast<s16>(e + secAzsE2_);

		normalize(c1, c, e);
		c = truncate(c, e);
		an = static_cast<s16>((static_cast<s32>(c) * cosAas_) >> 15);
		cn = static_cast<s16>((static_cast<s32>(c) * sinAas_) >> 15);

		normalize(static_cast<s16>((static_cast<s32>(c1) * secAzsC2_) >> 15), c, e1);
		c = truncate(c, e1);
		bn = static_cast<s16>((static_cast<s32>(c) * -sinAas_) >> 15);
		dn = static_cast<s16>((static_cast<s32>(c) * cosAas_) >> 15);
	}

	void SnesDsp1::target(s16 hIn, s16 vIn, s16 &x, s16 &y) {
		s16 c = 0;
		s16 e = 8;
		s16 c1 = 0;
		s16 e1 = 0;

		inverse(static_cast<s16>(((static_cast<s32>(vIn) * sinAzs_) >> 15) + vOffset_), e, c, e);
		e = static_cast<s16>(e + vPlaneE_);
		c1 = static_cast<s16>((static_cast<s32>(c) * vPlaneC_) >> 15);
		e1 = static_cast<s16>(e + secAzsE1_);

		s16 h = static_cast<s16>(hIn << 8);
		normalize(c1, c, e);
		c = static_cast<s16>((static_cast<s32>(truncate(c, e)) * h) >> 15);
		x = static_cast<s16>(centreX_ + ((static_cast<s32>(c) * cosAas_) >> 15));
		y = static_cast<s16>(centreY_ - ((static_cast<s32>(c) * sinAas_) >> 15));

		s16 v = static_cast<s16>(vIn << 8);
		normalize(static_cast<s16>((static_cast<s32>(c1) * secAzsC1_) >> 15), c, e1);
		c = static_cast<s16>((static_cast<s32>(truncate(c, e1)) * v) >> 15);
		x = static_cast<s16>(x + ((static_cast<s32>(c) * -sinAas_) >> 15));
		y = static_cast<s16>(y + ((static_cast<s32>(c) * cosAas_) >> 15));
	}

	void SnesDsp1::project(s16 x, s16 y, s16 z, s16 &hOut, s16 &vOut, s16 &mOut) {
		s16 ex = 0;
		s16 ey = 0;
		s16 ez = 0;
		s16 px = 0;
		s16 py = 0;
		s16 pz = 0;

		normalizeDouble(static_cast<s32>(x) - gx_, px, ex);
		normalizeDouble(static_cast<s32>(y) - gy_, py, ey);
		normalizeDouble(static_cast<s32>(z) - gz_, pz, ez);
		px = static_cast<s16>(px >> 1);
		--ex;
		py = static_cast<s16>(py >> 1);
		--ey;
		pz = static_cast<s16>(pz >> 1);
		--ez;

		s16 refE = ey < ez ? ey : ez;
		refE = refE < ex ? refE : ex;

		auto shiftR = [](s16 value, s16 shift) -> s16 {
			return static_cast<s16>((static_cast<s32>(value) * kRom[0x0031 + shift]) >> 15);
		};
		px = shiftR(px, static_cast<s16>(ex - refE));
		py = shiftR(py, static_cast<s16>(ey - refE));
		pz = shiftR(pz, static_cast<s16>(ez - refE));

		const s16 c11 = static_cast<s16>(-((static_cast<s32>(px) * nx_) >> 15));
		const s16 c8 = static_cast<s16>(-((static_cast<s32>(py) * ny_) >> 15));
		const s16 c9 = static_cast<s16>(-((static_cast<s32>(pz) * nz_) >> 15));
		const s16 c12 = static_cast<s16>(c11 + c8 + c9);

		s32 aux4 = c12;
		refE = static_cast<s16>(16 - refE);
		if (refE >= 0) {
			aux4 <<= refE;
		} else {
			aux4 >>= -refE;
		}
		if (aux4 == -1) {
			aux4 = 0;
		}
		aux4 >>= 1;

		const s32 aux = static_cast<s32>(gLes_) + aux4;
		s16 c10 = 0;
		s16 e2 = 0;
		normalizeDouble(aux, c10, e2);
		e2 = static_cast<s16>(15 - e2);

		s16 c4 = 0;
		s16 e4 = 0;
		inverse(c10, 0, c4, e4);
		const s16 c2 = static_cast<s16>((static_cast<s32>(c4) * cLes_) >> 15);

		s16 e7 = 0;
		const s16 c16 = static_cast<s16>((static_cast<s32>(px) * ((static_cast<s32>(cosAas_) * 0x7FFF) >> 15)) >> 15);
		const s16 c20 = static_cast<s16>((static_cast<s32>(py) * ((static_cast<s32>(sinAas_) * 0x7FFF) >> 15)) >> 15);
		const s16 c17 = static_cast<s16>(c16 + c20);
		const s16 c18 = static_cast<s16>((static_cast<s32>(c17) * c2) >> 15);
		s16 c19 = 0;
		normalize(c18, c19, e7);
		hOut = truncate(c19, static_cast<s16>(eLes_ - e2 + refE + e7));

		s16 e6 = 0;
		const s16 c21 = static_cast<s16>((static_cast<s32>(px) * ((static_cast<s32>(cosAzs_) * -sinAas_) >> 15)) >> 15);
		const s16 c22 = static_cast<s16>((static_cast<s32>(py) * ((static_cast<s32>(cosAzs_) * cosAas_) >> 15)) >> 15);
		const s16 c23 = static_cast<s16>((static_cast<s32>(pz) * ((-static_cast<s32>(sinAzs_) * 0x7FFF) >> 15)) >> 15);
		const s16 c24 = static_cast<s16>(c21 + c22 + c23);
		const s16 c26 = static_cast<s16>((static_cast<s32>(c24) * c2) >> 15);
		s16 c25 = 0;
		normalize(c26, c25, e6);
		vOut = truncate(c25, static_cast<s16>(eLes_ - e2 + refE + e6));

		s16 c6 = 0;
		normalize(c2, c6, e4);
		mOut = truncate(c6, static_cast<s16>(e4 + eLes_ - e2 - 7));
	}

	void SnesDsp1::setAttitudeMatrix(s16 m, s16 zr, s16 yr, s16 xr, s16 matrix[3][3]) {
		const s16 sinAz = sinAngle(zr);
		const s16 cosAz = cosAngle(zr);
		const s16 sinAy = sinAngle(yr);
		const s16 cosAy = cosAngle(yr);
		const s16 sinAx = sinAngle(xr);
		const s16 cosAx = cosAngle(xr);
		m = static_cast<s16>(m >> 1);

		matrix[0][0] = static_cast<s16>((((static_cast<s32>(m) * cosAz) >> 15) * cosAy) >> 15);
		matrix[0][1] = static_cast<s16>(-((((static_cast<s32>(m) * sinAz) >> 15) * cosAy) >> 15));
		matrix[0][2] = static_cast<s16>((static_cast<s32>(m) * sinAy) >> 15);

		matrix[1][0] = static_cast<s16>(((((static_cast<s32>(m) * sinAz) >> 15) * cosAx) >> 15) +
			(((((static_cast<s32>(m) * cosAz) >> 15) * sinAx) >> 15) * sinAy >> 15));
		matrix[1][1] = static_cast<s16>(((((static_cast<s32>(m) * cosAz) >> 15) * cosAx) >> 15) -
			(((((static_cast<s32>(m) * sinAz) >> 15) * sinAx) >> 15) * sinAy >> 15));
		matrix[1][2] = static_cast<s16>(-((((static_cast<s32>(m) * sinAx) >> 15) * cosAy) >> 15));

		matrix[2][0] = static_cast<s16>(((((static_cast<s32>(m) * sinAz) >> 15) * sinAx) >> 15) -
			(((((static_cast<s32>(m) * cosAz) >> 15) * cosAx) >> 15) * sinAy >> 15));
		matrix[2][1] = static_cast<s16>(((((static_cast<s32>(m) * cosAz) >> 15) * sinAx) >> 15) +
			(((((static_cast<s32>(m) * sinAz) >> 15) * cosAx) >> 15) * sinAy >> 15));
		matrix[2][2] = static_cast<s16>((((static_cast<s32>(m) * cosAx) >> 15) * cosAy) >> 15);
	}

	void SnesDsp1::computeRasterCommand() {
		raster(rasterVs_, rasterAA_, rasterAB_, rasterAC_, rasterAD_);
		rasterVs_ = static_cast<s16>(rasterVs_ + 1);
		setOutputWord(0, toU16(rasterAA_));
		setOutputWord(2, toU16(rasterAB_));
		setOutputWord(4, toU16(rasterAC_));
		setOutputWord(6, toU16(rasterAD_));
	}

	void SnesDsp1::startCommand(u8 byte) {
		command_ = byte;
		inIndex_ = 0;
		waiting4command_ = false;
		firstParameter_ = true;
		switch (byte) {
			case 0x00:
			case 0x10:
			case 0x20:
			case 0x30:
			case 0x04:
			case 0x24:
				inCount_ = 2;
				break;
			case 0x08:
			case 0x28:
			case 0x0C:
			case 0x2C:
			case 0x16:
			case 0x26:
			case 0x36:
			case 0x06:
			case 0x09:
			case 0x39:
			case 0x3D:
			case 0x0D:
			case 0x19:
			case 0x1D:
			case 0x29:
			case 0x2D:
			case 0x33:
			case 0x03:
			case 0x13:
			case 0x23:
			case 0x3B:
			case 0x0B:
			case 0x1B:
			case 0x2B:
				inCount_ = 3;
				break;
			case 0x18:
			case 0x38:
			case 0x01:
			case 0x05:
			case 0x35:
			case 0x31:
			case 0x11:
			case 0x15:
			case 0x21:
			case 0x25:
				inCount_ = 4;
				break;
			case 0x1C:
			case 0x3C:
			case 0x14:
			case 0x34:
				inCount_ = 6;
				break;
			case 0x02:
			case 0x12:
			case 0x22:
			case 0x32:
				inCount_ = 7;
				break;
			case 0x0A:
				inCount_ = 1;
				break;
			case 0x1A:
			case 0x2A:
			case 0x3A:
				command_ = 0x1A;
				inCount_ = 1;
				break;
			case 0x0E:
			case 0x1E:
			case 0x2E:
			case 0x3E:
				inCount_ = 2;
				break;
			case 0x07:
			case 0x0F:
			case 0x27:
			case 0x2F:
				inCount_ = 1;
				break;
			case 0x17:
			case 0x37:
			case 0x3F:
				command_ = 0x1F;
				inCount_ = 1;
				break;
			case 0x1F:
				inCount_ = 1;
				break;
			default:
			case 0x80:
				inCount_ = 0;
				waiting4command_ = true;
				firstParameter_ = true;
				break;
		}
		inCount_ <<= 1;
	}

	void SnesDsp1::finishCommand() {
		waiting4command_ = true;
		outIndex_ = 0;
		executeCommand();
	}

	void SnesDsp1::executeCommand() {
		switch (command_) {
			case 0x1F:
				outCount_ = 2048;
				break;

			case 0x00: {
				const s16 multiplicand = parameterSigned(0);
				const s16 multiplier = parameterSigned(2);
				const s16 result = static_cast<s16>((static_cast<s32>(multiplicand) * multiplier) >> 15);
				outCount_ = 2;
				setOutputWord(0, toU16(result));
				break;
			}
			case 0x20: {
				const s16 multiplicand = parameterSigned(0);
				const s16 multiplier = parameterSigned(2);
				const s16 result = static_cast<s16>(((static_cast<s32>(multiplicand) * multiplier) >> 15) + 1);
				outCount_ = 2;
				setOutputWord(0, toU16(result));
				break;
			}
			case 0x10:
			case 0x30: {
				s16 coefficientR = 0;
				s16 exponentR = 0;
				inverse(parameterSigned(0), parameterSigned(2), coefficientR, exponentR);
				outCount_ = 4;
				setOutputWord(0, toU16(coefficientR));
				setOutputWord(2, toU16(exponentR));
				break;
			}
			case 0x04:
			case 0x24: {
				const s16 angle = parameterSigned(0);
				const s16 radius = parameterSigned(2);
				const s16 sin = static_cast<s16>((static_cast<s32>(sinAngle(angle)) * radius) >> 15);
				const s16 cos = static_cast<s16>((static_cast<s32>(cosAngle(angle)) * radius) >> 15);
				outCount_ = 4;
				setOutputWord(0, toU16(sin));
				setOutputWord(2, toU16(cos));
				break;
			}
			case 0x08: {
				const s16 x = parameterSigned(0);
				const s16 y = parameterSigned(2);
				const s16 z = parameterSigned(4);
				const s32 size = (static_cast<s32>(x) * x + static_cast<s32>(y) * y +
					static_cast<s32>(z) * z) << 1;
				outCount_ = 4;
				setOutputWord(0, static_cast<u16>(size & 0xFFFF));
				setOutputWord(2, static_cast<u16>((size >> 16) & 0xFFFF));
				break;
			}
			case 0x18:
			case 0x38: {
				const s16 x = parameterSigned(0);
				const s16 y = parameterSigned(2);
				const s16 z = parameterSigned(4);
				const s16 r = parameterSigned(6);
				s16 d = static_cast<s16>((static_cast<s32>(x) * x + static_cast<s32>(y) * y +
					static_cast<s32>(z) * z - static_cast<s32>(r) * r) >> 15);
				if (command_ == 0x38) {
					++d;
				}
				outCount_ = 2;
				setOutputWord(0, toU16(d));
				break;
			}
			case 0x28: {
				const s16 x = parameterSigned(0);
				const s16 y = parameterSigned(2);
				const s16 z = parameterSigned(4);
				const s32 radius = static_cast<s32>(x) * x + static_cast<s32>(y) * y + static_cast<s32>(z) * z;
				s16 result = 0;
				if (radius != 0) {
					s16 c = 0;
					s16 e = 0;
					normalizeDouble(radius, c, e);
					if ((e & 1) != 0) {
						c = static_cast<s16>((static_cast<s32>(c) * 0x4000) >> 15);
					}
					const s16 pos = static_cast<s16>((static_cast<s32>(c) * 0x0040) >> 15);
					const s16 node1 = static_cast<s16>(kRom[0x00D5 + pos]);
					const s16 node2 = static_cast<s16>(kRom[0x00D6 + pos]);
					result = static_cast<s16>(((static_cast<s32>(node2 - node1) * (c & 0x1FF)) >> 9) + node1);
					result = static_cast<s16>(result >> (e >> 1));
				}
				outCount_ = 2;
				setOutputWord(0, toU16(result));
				break;
			}
			case 0x0C:
			case 0x2C: {
				const s16 a = parameterSigned(0);
				const s16 x1 = parameterSigned(2);
				const s16 y1 = parameterSigned(4);
				const s16 sin = sinAngle(a);
				const s16 cos = cosAngle(a);
				const s16 x2 = static_cast<s16>(((static_cast<s32>(y1) * sin) >> 15) +
					((static_cast<s32>(x1) * cos) >> 15));
				const s16 y2 = static_cast<s16>(((static_cast<s32>(y1) * cos) >> 15) -
					((static_cast<s32>(x1) * sin) >> 15));
				outCount_ = 4;
				setOutputWord(0, toU16(x2));
				setOutputWord(2, toU16(y2));
				break;
			}
			case 0x1C:
			case 0x3C: {
				const s16 cz = parameterSigned(0);
				const s16 cy = parameterSigned(2);
				const s16 cx = parameterSigned(4);
				s16 cxbr = parameterSigned(6);
				s16 cybr = parameterSigned(8);
				s16 czbr = parameterSigned(10);
				const s16 sinZ = sinAngle(cz);
				const s16 cosZ = cosAngle(cz);
				const s16 sinY = sinAngle(cy);
				const s16 cosY = cosAngle(cy);
				const s16 sinX = sinAngle(cx);
				const s16 cosX = cosAngle(cx);

				const s16 cx1 = static_cast<s16>(((static_cast<s32>(cybr) * sinZ) >> 15) +
					((static_cast<s32>(cxbr) * cosZ) >> 15));
				const s16 cy1 = static_cast<s16>(((static_cast<s32>(cybr) * cosZ) >> 15) -
					((static_cast<s32>(cxbr) * sinZ) >> 15));
				cxbr = cx1;
				cybr = cy1;

				const s16 cz1a = static_cast<s16>(((static_cast<s32>(cxbr) * sinY) >> 15) +
					((static_cast<s32>(czbr) * cosY) >> 15));
				const s16 cx1b = static_cast<s16>(((static_cast<s32>(cxbr) * cosY) >> 15) -
					((static_cast<s32>(czbr) * sinY) >> 15));
				const s16 cxar = cx1b;
				czbr = cz1a;

				const s16 cy1b = static_cast<s16>(((static_cast<s32>(czbr) * sinX) >> 15) +
					((static_cast<s32>(cybr) * cosX) >> 15));
				const s16 cz1b = static_cast<s16>(((static_cast<s32>(czbr) * cosX) >> 15) -
					((static_cast<s32>(cybr) * sinX) >> 15));
				const s16 cyar = cy1b;
				const s16 czar = cz1b;

				outCount_ = 6;
				setOutputWord(0, toU16(cxar));
				setOutputWord(2, toU16(cyar));
				setOutputWord(4, toU16(czar));
				break;
			}
			case 0x02:
			case 0x12:
			case 0x22:
			case 0x32: {
				s16 vof = 0;
				s16 vva = 0;
				s16 cx = 0;
				s16 cy = 0;
				parameter(parameterSigned(0), parameterSigned(2), parameterSigned(4),
					parameterSigned(6), parameterSigned(8), parameterSigned(10), parameterSigned(12),
					vof, vva, cx, cy);
				outCount_ = 8;
				setOutputWord(0, toU16(vof));
				setOutputWord(2, toU16(vva));
				setOutputWord(4, toU16(cx));
				setOutputWord(6, toU16(cy));
				break;
			}
			case 0x0A:
			case 0x1A: {
				rasterVs_ = parameterSigned(0);
				computeRasterCommand();
				outCount_ = 8;
				break;
			}
			case 0x06:
			case 0x16:
			case 0x26:
			case 0x36: {
				s16 h = 0;
				s16 v = 0;
				s16 m = 0;
				project(parameterSigned(0), parameterSigned(2), parameterSigned(4), h, v, m);
				outCount_ = 6;
				setOutputWord(0, toU16(h));
				setOutputWord(2, toU16(v));
				setOutputWord(4, toU16(m));
				break;
			}
			case 0x0E:
			case 0x1E:
			case 0x2E:
			case 0x3E: {
				s16 x = 0;
				s16 y = 0;
				target(parameterSigned(0), parameterSigned(2), x, y);
				outCount_ = 4;
				setOutputWord(0, toU16(x));
				setOutputWord(2, toU16(y));
				break;
			}
			case 0x01:
			case 0x05:
			case 0x31:
			case 0x35:
				setAttitudeMatrix(parameterSigned(0), parameterSigned(2), parameterSigned(4), parameterSigned(6), matrixA_);
				break;
			case 0x11:
			case 0x15:
				setAttitudeMatrix(parameterSigned(0), parameterSigned(2), parameterSigned(4), parameterSigned(6), matrixB_);
				break;
			case 0x21:
			case 0x25:
				setAttitudeMatrix(parameterSigned(0), parameterSigned(2), parameterSigned(4), parameterSigned(6), matrixC_);
				break;
			case 0x0D:
			case 0x09:
			case 0x39:
			case 0x3D: {
				const s16 px = parameterSigned(0);
				const s16 py = parameterSigned(2);
				const s16 pz = parameterSigned(4);
				const s16 f = static_cast<s16>(((static_cast<s32>(px) * matrixA_[0][0]) >> 15) +
					((static_cast<s32>(py) * matrixA_[0][1]) >> 15) + ((static_cast<s32>(pz) * matrixA_[0][2]) >> 15));
				const s16 l = static_cast<s16>(((static_cast<s32>(px) * matrixA_[1][0]) >> 15) +
					((static_cast<s32>(py) * matrixA_[1][1]) >> 15) + ((static_cast<s32>(pz) * matrixA_[1][2]) >> 15));
				const s16 u = static_cast<s16>(((static_cast<s32>(px) * matrixA_[2][0]) >> 15) +
					((static_cast<s32>(py) * matrixA_[2][1]) >> 15) + ((static_cast<s32>(pz) * matrixA_[2][2]) >> 15));
				outCount_ = 6;
				setOutputWord(0, toU16(f));
				setOutputWord(2, toU16(l));
				setOutputWord(4, toU16(u));
				break;
			}
			case 0x1D:
			case 0x19: {
				const s16 px = parameterSigned(0);
				const s16 py = parameterSigned(2);
				const s16 pz = parameterSigned(4);
				const s16 f = static_cast<s16>(((static_cast<s32>(px) * matrixB_[0][0]) >> 15) +
					((static_cast<s32>(py) * matrixB_[0][1]) >> 15) + ((static_cast<s32>(pz) * matrixB_[0][2]) >> 15));
				const s16 l = static_cast<s16>(((static_cast<s32>(px) * matrixB_[1][0]) >> 15) +
					((static_cast<s32>(py) * matrixB_[1][1]) >> 15) + ((static_cast<s32>(pz) * matrixB_[1][2]) >> 15));
				const s16 u = static_cast<s16>(((static_cast<s32>(px) * matrixB_[2][0]) >> 15) +
					((static_cast<s32>(py) * matrixB_[2][1]) >> 15) + ((static_cast<s32>(pz) * matrixB_[2][2]) >> 15));
				outCount_ = 6;
				setOutputWord(0, toU16(f));
				setOutputWord(2, toU16(l));
				setOutputWord(4, toU16(u));
				break;
			}
			case 0x2D:
			case 0x29: {
				const s16 px = parameterSigned(0);
				const s16 py = parameterSigned(2);
				const s16 pz = parameterSigned(4);
				const s16 f = static_cast<s16>(((static_cast<s32>(px) * matrixC_[0][0]) >> 15) +
					((static_cast<s32>(py) * matrixC_[0][1]) >> 15) + ((static_cast<s32>(pz) * matrixC_[0][2]) >> 15));
				const s16 l = static_cast<s16>(((static_cast<s32>(px) * matrixC_[1][0]) >> 15) +
					((static_cast<s32>(py) * matrixC_[1][1]) >> 15) + ((static_cast<s32>(pz) * matrixC_[1][2]) >> 15));
				const s16 u = static_cast<s16>(((static_cast<s32>(px) * matrixC_[2][0]) >> 15) +
					((static_cast<s32>(py) * matrixC_[2][1]) >> 15) + ((static_cast<s32>(pz) * matrixC_[2][2]) >> 15));
				outCount_ = 6;
				setOutputWord(0, toU16(f));
				setOutputWord(2, toU16(l));
				setOutputWord(4, toU16(u));
				break;
			}
			case 0x03:
			case 0x33: {
				const s16 pf = parameterSigned(0);
				const s16 pl = parameterSigned(2);
				const s16 pu = parameterSigned(4);
				const s16 x = static_cast<s16>(((static_cast<s32>(pf) * matrixA_[0][0]) >> 15) +
					((static_cast<s32>(pl) * matrixA_[1][0]) >> 15) + ((static_cast<s32>(pu) * matrixA_[2][0]) >> 15));
				const s16 y = static_cast<s16>(((static_cast<s32>(pf) * matrixA_[0][1]) >> 15) +
					((static_cast<s32>(pl) * matrixA_[1][1]) >> 15) + ((static_cast<s32>(pu) * matrixA_[2][1]) >> 15));
				const s16 z = static_cast<s16>(((static_cast<s32>(pf) * matrixA_[0][2]) >> 15) +
					((static_cast<s32>(pl) * matrixA_[1][2]) >> 15) + ((static_cast<s32>(pu) * matrixA_[2][2]) >> 15));
				outCount_ = 6;
				setOutputWord(0, toU16(x));
				setOutputWord(2, toU16(y));
				setOutputWord(4, toU16(z));
				break;
			}
			case 0x13: {
				const s16 pf = parameterSigned(0);
				const s16 pl = parameterSigned(2);
				const s16 pu = parameterSigned(4);
				const s16 x = static_cast<s16>(((static_cast<s32>(pf) * matrixB_[0][0]) >> 15) +
					((static_cast<s32>(pl) * matrixB_[1][0]) >> 15) + ((static_cast<s32>(pu) * matrixB_[2][0]) >> 15));
				const s16 y = static_cast<s16>(((static_cast<s32>(pf) * matrixB_[0][1]) >> 15) +
					((static_cast<s32>(pl) * matrixB_[1][1]) >> 15) + ((static_cast<s32>(pu) * matrixB_[2][1]) >> 15));
				const s16 z = static_cast<s16>(((static_cast<s32>(pf) * matrixB_[0][2]) >> 15) +
					((static_cast<s32>(pl) * matrixB_[1][2]) >> 15) + ((static_cast<s32>(pu) * matrixB_[2][2]) >> 15));
				outCount_ = 6;
				setOutputWord(0, toU16(x));
				setOutputWord(2, toU16(y));
				setOutputWord(4, toU16(z));
				break;
			}
			case 0x23: {
				const s16 pf = parameterSigned(0);
				const s16 pl = parameterSigned(2);
				const s16 pu = parameterSigned(4);
				const s16 x = static_cast<s16>(((static_cast<s32>(pf) * matrixC_[0][0]) >> 15) +
					((static_cast<s32>(pl) * matrixC_[1][0]) >> 15) + ((static_cast<s32>(pu) * matrixC_[2][0]) >> 15));
				const s16 y = static_cast<s16>(((static_cast<s32>(pf) * matrixC_[0][1]) >> 15) +
					((static_cast<s32>(pl) * matrixC_[1][1]) >> 15) + ((static_cast<s32>(pu) * matrixC_[2][1]) >> 15));
				const s16 z = static_cast<s16>(((static_cast<s32>(pf) * matrixC_[0][2]) >> 15) +
					((static_cast<s32>(pl) * matrixC_[1][2]) >> 15) + ((static_cast<s32>(pu) * matrixC_[2][2]) >> 15));
				outCount_ = 6;
				setOutputWord(0, toU16(x));
				setOutputWord(2, toU16(y));
				setOutputWord(4, toU16(z));
				break;
			}
			case 0x0B:
			case 0x3B: {
				const s16 x = parameterSigned(0);
				const s16 y = parameterSigned(2);
				const s16 z = parameterSigned(4);
				const s16 result = static_cast<s16>((static_cast<s32>(x) * matrixA_[0][0] +
					static_cast<s32>(y) * matrixA_[0][1] + static_cast<s32>(z) * matrixA_[0][2]) >> 15);
				outCount_ = 2;
				setOutputWord(0, toU16(result));
				break;
			}
			case 0x1B: {
				const s16 x = parameterSigned(0);
				const s16 y = parameterSigned(2);
				const s16 z = parameterSigned(4);
				const s16 result = static_cast<s16>((static_cast<s32>(x) * matrixB_[0][0] +
					static_cast<s32>(y) * matrixB_[0][1] + static_cast<s32>(z) * matrixB_[0][2]) >> 15);
				outCount_ = 2;
				setOutputWord(0, toU16(result));
				break;
			}
			case 0x2B: {
				const s16 x = parameterSigned(0);
				const s16 y = parameterSigned(2);
				const s16 z = parameterSigned(4);
				const s16 result = static_cast<s16>((static_cast<s32>(x) * matrixC_[0][0] +
					static_cast<s32>(y) * matrixC_[0][1] + static_cast<s32>(z) * matrixC_[0][2]) >> 15);
				outCount_ = 2;
				setOutputWord(0, toU16(result));
				break;
			}
			case 0x14:
			case 0x34: {
				const s16 zr = parameterSigned(0);
				const s16 xr = parameterSigned(2);
				const s16 yr = parameterSigned(4);
				const s16 u = parameterSigned(6);
				const s16 f = parameterSigned(8);
				const s16 l = parameterSigned(10);
				s16 csec = 0;
				s16 esec = 0;
				inverse(cosAngle(xr), 0, csec, esec);

				s16 c = 0;
				s16 e = 0;
				normalizeDouble(static_cast<s32>(u) * cosAngle(yr) - static_cast<s32>(f) * sinAngle(yr), c, e);
				e = static_cast<s16>(esec - e);
				normalize(static_cast<s16>((static_cast<s32>(c) * csec) >> 15), c, e);
				const s16 zrr = static_cast<s16>(zr + truncate(c, e));

				const s16 xrr = static_cast<s16>(xr + ((static_cast<s32>(u) * sinAngle(yr)) >> 15) +
					((static_cast<s32>(f) * cosAngle(yr)) >> 15));

				e = 0;
				normalizeDouble(static_cast<s32>(u) * cosAngle(yr) + static_cast<s32>(f) * sinAngle(yr), c, e);
				e = static_cast<s16>(esec - e);
				s16 csin = 0;
				normalize(sinAngle(xr), csin, e);
				const s16 ctan = static_cast<s16>((static_cast<s32>(csec) * csin) >> 15);
				normalize(static_cast<s16>(-((static_cast<s32>(c) * ctan) >> 15)), c, e);
				const s16 yrr = static_cast<s16>(yr + truncate(c, e) + l);

				outCount_ = 6;
				setOutputWord(0, toU16(zrr));
				setOutputWord(2, toU16(xrr));
				setOutputWord(4, toU16(yrr));
				break;
			}
			case 0x27:
			case 0x2F:
				outCount_ = 2;
				setOutputWord(0, 0x0100);
				break;
			case 0x07:
			case 0x0F:
				outCount_ = 2;
				setOutputWord(0, 0x0000);
				break;
			default:
				break;
		}
	}

	void SnesDsp1::write(u16 address, u8 value) {
		if (address >= boundary_) {
			return;
		}
		if ((command_ == 0x0A || command_ == 0x1A) && outCount_ != 0) {
			--outCount_;
			++outIndex_;
			return;
		}
		if (waiting4command_) {
			startCommand(value);
		} else {
			if (inIndex_ < static_cast<int>(parameters_.size())) {
				parameters_[inIndex_++] = value;
			}
			firstParameter_ = false;
		}

		if (waiting4command_ || (firstParameter_ && value == 0x80)) {
			waiting4command_ = true;
			firstParameter_ = false;
			return;
		}
		if (firstParameter_ && (inCount_ != 0 || (inCount_ == 0 && inIndex_ == 0))) {
			return;
		}
		if (inCount_ != 0) {
			if (--inCount_ == 0) {
				finishCommand();
			}
		}
	}

	u8 SnesDsp1::read(u16 address) {
		if (address >= boundary_) {
			return 0x80;
		}
		if (outCount_ == 0) {
			return 0x80;
		}
		u8 t = output_[outIndex_];
		++outIndex_;
		if (--outCount_ == 0) {
			if (command_ == 0x1A || command_ == 0x0A) {
				computeRasterCommand();
				outCount_ = 8;
				outIndex_ = 0;
			}
			if (command_ == 0x1F) {
				const int idx = outIndex_ >> 1;
				if ((outIndex_ & 1) != 0) {
					t = static_cast<u8>(idx < 1024 ? (kRom[idx] & 0xFF) : 0);
				} else {
					t = static_cast<u8>(idx < 1024 ? (kRom[idx] >> 8) : 0);
				}
			}
		}
		waiting4command_ = true;
		return t;
	}

} // namespace RetroRecomp::snes
