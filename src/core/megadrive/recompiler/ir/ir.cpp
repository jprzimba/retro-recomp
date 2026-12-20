#include "core/megadrive/recompiler/ir/ir.h"
#include <sstream>
#include <cstdio>

namespace RetroRecomp::ir {

	const char* opName(Op op) {
		switch (op) {
			case Op::Nop:
				return "nop";
			case Op::Mov:
				return "mov";
			case Op::Add:
				return "add";
			case Op::Sub:
				return "sub";
			case Op::Cmp:
				return "cmp";
			case Op::And:
				return "and";
			case Op::Or:
				return "or";
			case Op::Eor:
				return "eor";
			case Op::AddA:
				return "adda";
			case Op::SubA:
				return "suba";
			case Op::CmpA:
				return "cmpa";
			case Op::AddQ:
				return "addq";
			case Op::SubQ:
				return "subq";
			case Op::AddAn:
				return "addan";
			case Op::SubAn:
				return "suban";
			case Op::AddX:
				return "addx";
			case Op::SubX:
				return "subx";
			case Op::Neg:
				return "neg";
			case Op::NegX:
				return "negx";
			case Op::Not:
				return "not";
			case Op::Clr:
				return "clr";
			case Op::Tst:
				return "tst";
			case Op::Ext:
				return "ext";
			case Op::Swap:
				return "swap";
			case Op::Abcd:
				return "abcd";
			case Op::Sbcd:
				return "sbcd";
			case Op::Nbcd:
				return "nbcd";
			case Op::Tas:
				return "tas";
			case Op::MulU:
				return "mulu";
			case Op::MulS:
				return "muls";
			case Op::DivU:
				return "divu";
			case Op::DivS:
				return "divs";
			case Op::Asl:
				return "asl";
			case Op::Asr:
				return "asr";
			case Op::Lsl:
				return "lsl";
			case Op::Lsr:
				return "lsr";
			case Op::Rol:
				return "rol";
			case Op::Ror:
				return "ror";
			case Op::Roxl:
				return "roxl";
			case Op::Roxr:
				return "roxr";
			case Op::Btst:
				return "btst";
			case Op::Bset:
				return "bset";
			case Op::Bclr:
				return "bclr";
			case Op::Bchg:
				return "bchg";
			case Op::Lea:
				return "lea";
			case Op::Pea:
				return "pea";
			case Op::Bcc:
				return "bcc";
			case Op::Bra:
				return "bra";
			case Op::Jmp:
				return "jmp";
			case Op::Jsr:
				return "jsr";
			case Op::Rts:
				return "rts";
			case Op::Rte:
				return "rte";
			case Op::Rtr:
				return "rtr";
			case Op::DBcc:
				return "dbcc";
			case Op::Scc:
				return "scc";
			case Op::Link:
				return "link";
			case Op::Unlk:
				return "unlk";
			case Op::MoveM:
				return "movem";
			case Op::MoveP:
				return "movep";
			case Op::MoveFromSR:
				return "move-from-sr";
			case Op::MoveToSR:
				return "move-to-sr";
			case Op::MoveFromCCR:
				return "move-from-ccr";
			case Op::MoveToCCR:
				return "move-to-ccr";
			case Op::LogicalStatus:
				return "logical-status";
			case Op::MoveUSP:
				return "move-usp";
			case Op::Exg:
				return "exg";
			case Op::Chk:
				return "chk";
			case Op::Trap:
				return "trap";
			case Op::TrapV:
				return "trapv";
			case Op::Stop:
				return "stop";
			case Op::Reset:
				return "reset";
			case Op::Illegal:
				return "illegal";
			case Op::LineException:
				return "lineexc";
		}
		return "?";
	}

	static std::string operandText(const Operand &o, u8 size) {
		char buf[128];
		switch (o.kind) {
			case Operand::Kind::None:
				return "-";
			case Operand::Kind::Dn:
				return "D" + std::to_string(o.reg);
			case Operand::Kind::An:
				return "A" + std::to_string(o.reg);
			case Operand::Kind::Imm:
				if (size == 1) {
					std::snprintf(buf, sizeof buf, "#$%02X", o.imm & 0xFF);
				} else if (size == 2) {
					std::snprintf(buf, sizeof buf, "#$%04X", o.imm & 0xFFFF);
				} else {
					std::snprintf(buf, sizeof buf, "#$%08X", o.imm);
				}
				return buf;
			case Operand::Kind::Mem: {
				std::string s;
				if (o.mem.baseReg == 0xFF) {
					std::snprintf(buf, sizeof buf, "$%08X", static_cast<u32>(o.mem.disp));
					s = buf;
				} else {
					s = "A" + std::to_string(o.mem.baseReg);
					if (o.mem.disp) {
						std::snprintf(buf, sizeof buf, "%+d", o.mem.disp);
						s += buf;
					}
					s = "(" + s;
					if (o.mem.indexReg != 0xFF) {
						s += ", " + std::string(o.mem.indexIsAn ? "A" : "D") + std::to_string(o.mem.indexReg) + "*" + std::to_string(o.mem.scale);
					}
					s += ")";
				}
				if (o.mem.postInc) {
					s += "+";
				}
				if (o.mem.preDec) {
					s = "-" + s;
				}
				return s;
			}
		}
		return "?";
	}

	std::string dump(const Block &block) {
		std::ostringstream os;
		char line[32];
		std::snprintf(line, sizeof line, "%06X ", block.start);
		os << line;
		for (const auto &in : block.code) {
			os << "  " << opName(in.op);
			if (in.size) {
				os << "." << in.size;
			}
			if (in.a.kind != Operand::Kind::None) {
				os << " " << operandText(in.a, in.size);
			}
			if (in.b.kind != Operand::Kind::None) {
				os << "," << operandText(in.b, in.size);
			}
			if ((in.op == Op::Lsl || in.op == Op::Lsr || in.op == Op::Asr || in.op == Op::Rol || in.op == Op::Ror || in.op == Op::Roxl || in.op == Op::Roxr)) {
				os << " #" << in.imm;
			}
			if (in.op == Op::Bcc || in.op == Op::Bra || in.op == Op::DBcc) {
				os << " $" << std::hex << in.target << std::dec;
			}
			if (in.suppressFlags) {
				os << " [nf]";
			}
			os << "\n";
		}
		return os.str();
	}

} // namespace RetroRecomp::ir
