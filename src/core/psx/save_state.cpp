// PlayStation save-state serialization.
//
// The format mirrors the Mega Drive/SNES state containers: an 8-byte magic,
// version, payload size, CRC-32 and the 64-byte disc SHA-256 identity, followed
// by a little-endian payload. Every read is bounds-checked and the complete
// payload is parsed into temporary snapshots before any running machine state
// is mutated, so corrupt or foreign states can never partially apply.
#include "core/psx/machine.h"

#include "core/psx/cpu/cpu.h"
#include "core/psx/cpu/gte.h"
#include "core/psx/cpu/interrupt.h"
#include "core/psx/hardware/bus.h"
#include "core/psx/hardware/dma.h"
#include "core/psx/hardware/expansion.h"
#include "core/psx/hardware/gpu/gpu.h"
#include "core/psx/hardware/io/cdrom_drive.h"
#include "core/psx/hardware/io/digital_controller.h"
#include "core/psx/hardware/io/joypad.h"
#include "core/psx/hardware/io/memory_card.h"
#include "core/psx/hardware/io/timers.h"
#include "core/psx/hardware/mdec.h"
#include "core/psx/hardware/ram.h"
#include "core/psx/hardware/spu/spu.h"
#include "core/psx/recompiler/jit.h"
#include "common/crc32.h"
#include "common/paths.h"
#include "common/state_io.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>
#include <windows.h>

namespace RetroRecomp::psx {
	namespace {

		constexpr char kPsxStateMagic[8] = { 'R', 'R', 'P', 'S', 'S', 'T', '0', '1' };
		constexpr u32 kPsxStateVersion = 1;
		constexpr size_t kPsxStateHeaderSize = 8 + 4 + 4 + 4 + 64;
		constexpr size_t kPsxStateLimit = 64 * 1024 * 1024;

		constexpr size_t kRamSize = memory::RAM_SIZE;
		constexpr size_t kScratchpadSize = memory::SCRATCHPAD_SIZE;
		constexpr size_t kExpansionSize = memory::EXPANSION_1_SIZE;
		constexpr size_t kVramHalfwords = static_cast<size_t>(gpu::VRAM_WIDTH) * gpu::VRAM_HEIGHT;
		constexpr size_t kSpuRamSize = spu::Spu::kRamSize;
		constexpr size_t kCardImageSize = io::MemoryCard::kSize;

		std::string stateParentDirectory(const std::string &path) {
			const auto parent = std::filesystem::path(toWide(path)).parent_path();
			return toUtf8(parent.wstring());
		}

		template <typename T>
		void writeVector(StateWriter &w, const std::vector<T> &v) {
			w.pod(static_cast<u32>(v.size()));
			if (!v.empty()) {
				w.raw(v.data(), v.size() * sizeof(T));
			}
		}

		template <typename T>
		bool readVector(StateReader &r, std::vector<T> &v, size_t maxCount, std::string &error, const char* name) {
			const u32 count = r.pod<u32>();
			if (!r.ok() || count > maxCount) {
				error = std::string("save-state ") + name + " size mismatch";
				return false;
			}
			v.resize(count);
			if (count > 0) {
				r.raw(v.data(), static_cast<size_t>(count) * sizeof(T));
			}
			if (!r.ok()) {
				error = std::string("corrupt save-state ") + name;
				return false;
			}
			return true;
		}

		template <typename T>
		bool readExactVector(StateReader &r, std::vector<T> &v, size_t expected, std::string &error, const char* name) {
			const u32 count = r.pod<u32>();
			if (!r.ok() || count != expected) {
				error = std::string("save-state ") + name + " size mismatch";
				return false;
			}
			v.resize(static_cast<size_t>(count));
			if (count > 0) {
				r.raw(v.data(), static_cast<size_t>(count) * sizeof(T));
			}
			if (!r.ok()) {
				error = std::string("corrupt save-state ") + name;
				return false;
			}
			return true;
		}

		void writeByteDeque(StateWriter &w, const std::deque<u8> &d) {
			w.pod(static_cast<u32>(d.size()));
			for (u8 v : d) {
				w.pod(v);
			}
		}

		bool readByteDeque(StateReader &r, std::deque<u8> &d, size_t maxCount, std::string &error, const char* name) {
			const u32 count = r.pod<u32>();
			if (!r.ok() || count > maxCount) {
				error = std::string("save-state ") + name + " size mismatch";
				return false;
			}
			d.clear();
			for (u32 i = 0; i < count; ++i) {
				d.push_back(r.pod<u8>());
			}
			if (!r.ok()) {
				error = std::string("corrupt save-state ") + name;
				return false;
			}
			return true;
		}

		bool validBoolByte(StateReader &r) {
			const u8 v = r.pod<u8>();
			return r.ok() && (v == 0 || v == 1);
		}

		struct GteSnapshot {
			s16 vx[3] {};
			s16 vy[3] {};
			s16 vz[3] {};
			u8 rgbc[4] {};
			u16 avg_z = 0;
			s16 ir[4] {};
			s16 sxy_x[4] {};
			s16 sxy_y[4] {};
			u16 sz[4] {};
			u8 rgb_fifo[3][4] {};
			u32 res = 0;
			s32 mac[4] {};
			u16 rgb_conv = 0;
			s32 lzcs = 0;
			s32 lzcr = 0;
			s16 rot[3][3] {};
			s32 trans[3] {};
			s16 light[3][3] {};
			s32 bg[3] {};
			s16 light_col[3][3] {};
			s32 far_color[3] {};
			s32 screen_offset[2] {};
			u16 h = 0;
			s16 dqa = 0;
			s32 dqb = 0;
			s16 zsf3 = 0;
			s16 zsf4 = 0;
			u32 flag = 0;
			u8 sf = 0;
			u8 lm = 0;
		};

		struct CpuSnapshot {
			u32 gpr[32] {};
			u32 pc_current = 0;
			u32 pc = 0;
			u32 pc_next = 0;
			u32 hi = 0;
			u32 lo = 0;
			u32 bpc = 0;
			u32 bda = 0;
			u32 jumpdest = 0;
			u32 dcic = 0;
			u32 bad_vaddr = 0;
			u32 bdam = 0;
			u32 bpcm = 0;
			u32 cop0_status = 0;
			u32 cop0_cause = 0;
			u32 cop0_epc = 0;
			u8 slot_cur_reg = 0;
			u32 slot_cur_val = 0;
			u32 slot_cur_val_prev = 0;
			u8 slot_next_reg = 0;
			u32 slot_next_val = 0;
			u32 slot_next_val_prev = 0;
			u8 branch_taken = 0;
			u8 branch_taken_saved = 0;
			u8 in_branch_delay_slot = 0;
			u8 in_branch_delay_slot_saved = 0;
			GteSnapshot gte;
		};

		struct InterruptsSnapshot {
			u16 istat = 0;
			u16 imask = 0;
		};

		struct GpuSnapshot {
			u32 gpustat = 0;
			u32 tex_window = 0;
			u32 drawing_area_top_left = 0;
			u32 drawing_area_bottom_right = 0;
			u32 drawing_offset = 0;
			u32 draw_mode = 0;
			u32 display_area = 0;
			u32 hdisplay_range = 0;
			u32 vdisplay_range = 0;
			std::vector<u16> vram;
			u16 transfer_x = 0;
			u16 transfer_y = 0;
			u16 transfer_x_start = 0;
			u16 transfer_width = 0;
			u16 transfer_height = 0;
			u32 frames = 0;
			u8 gp0_cmd_type = 0;
			u32 arg_count = 0;
			u32 arg_index = 0;
			std::vector<u32> gp0_cmd;
			s32 vblank_cycles_left = 0;
		};

		struct MdecSnapshot {
			u8 state = 0;
			u32 status = 0;
			u8 enable_dma_in = 0;
			u8 enable_dma_out = 0;
			std::vector<u16> in_fifo;
			std::vector<u32> out_fifo;
			u8 quant_y[64] {};
			u8 quant_uv[64] {};
			s16 scale_table[64] {};
			s16 blocks[6][64] {};
			u32 current_block = 0;
			u32 current_coefficient = 0;
			u32 q_scale = 0;
			u32 remaining_halfwords = 0;
			u8 output_depth = 0;
			u8 output_signed = 0;
			u8 output_bit15 = 0;
			u32 block_rgb[256] {};
		};

		struct SpuVolumeSnapshot {
			u16 reg = 0;
			s32 level = 0;
			u32 counter = 0;
		};

		struct SpuVoiceSnapshot {
			SpuVolumeSnapshot volume_left;
			SpuVolumeSnapshot volume_right;
			u16 pitch = 0;
			u16 start_address = 0;
			u16 adsr_low = 0;
			u16 adsr_high = 0;
			u16 repeat_address = 0;
			u8 phase = 0;
			u8 active = 0;
			u8 block_loaded = 0;
			u32 cur_address = 0;
			u32 block_address = 0;
			u8 block_flags = 0;
			s16 hist1 = 0;
			s16 hist2 = 0;
			s16 decoded[28] {};
			s16 tail[3] {};
			u32 pitch_counter = 0;
			s32 env = 0;
			u32 env_counter = 0;
		};

		struct SpuSnapshot {
			std::vector<u8> ram;
			SpuVoiceSnapshot voices[24];
			u16 regs[0x200] {};
			SpuVolumeSnapshot main_left;
			SpuVolumeSnapshot main_right;
			s16 cd_volume_left = 0;
			s16 cd_volume_right = 0;
			std::vector<s16> cd_ring;
			u32 cd_read = 0;
			u32 cd_write = 0;
			u32 cd_count = 0;
			u32 transfer_address = 0;
			u16 control = 0;
			u16 status = 0;
			u16 irq_address = 0;
			u8 irq_pending = 0;
			u32 cycle_accumulator = 0;
			u32 voice_on_mask = 0;
			u32 endx = 0;
			std::vector<s16> pending;
			u32 mixed_frames = 0;
		};

		struct DigitalControllerSnapshot {
			u8 read_idx = 0;
			u16 buttons = 0;
			u16 buttons_latch = 0;
		};

		struct MemoryCardSnapshot {
			std::vector<u8> image;
			u8 flag = 0;
			u8 command = 0;
			u8 step = 0;
			u8 addr_msb = 0;
			u8 addr_lsb = 0;
			u8 prev_byte = 0;
			u8 checksum = 0;
			u8 received_checksum = 0;
			u8 sector_valid = 0;
			u8 data_index = 0;
			u8 write_buf[io::MemoryCard::kSectorSize] {};
			u8 dirty = 0;
		};

		struct JoypadSnapshot {
			u16 reg_mode = 0;
			u16 reg_ctrl = 0;
			u16 reg_baud = 0;
			u8 rx_has_data = 0;
			u8 rx_data = 0;
			u8 irq = 0;
			u8 irq_timer = 0;
			u8 ack = 0;
			u8 device_selected = 0;
			u8 selected_card_port = 0;
			DigitalControllerSnapshot controllers[2];
			MemoryCardSnapshot cards[2];
		};

		struct CdromSnapshot {
			u8 reg_status = 0;
			u8 stat_code = 0;
			u8 mode = 0;
			u32 seek_sector = 0;
			u32 read_sector = 0;
			std::deque<u8> param_fifo;
			std::deque<u8> irq_fifo;
			std::deque<u8> resp_fifo;
			std::vector<std::vector<u8>> pending_resp_data;
			u8 reg_int_enable = 0;
			u32 command_irq_delay_steps = 0;
			u32 steps_until_read_sect = 0;
			u8 seek_pending = 0;
			u32 steps_until_seek_done = 0;
			u8 read_toc_pending = 0;
			u32 steps_until_read_toc_done = 0;
			std::vector<u8> read_buf;
			std::vector<u8> data_buf;
			u32 data_buffer_index = 0;
			u8 muted = 0;
			u8 adpcm_muted = 0;
			u8 xa_filter_file = 0;
			u8 xa_filter_channel = 0;
			u8 xa_current_file = 0;
			u8 xa_current_channel = 0;
			u8 xa_current_set = 0;
			s16 xa_hist_l1 = 0;
			s16 xa_hist_l2 = 0;
			s16 xa_hist_r1 = 0;
			s16 xa_hist_r2 = 0;
			s16 xa_prev_l = 0;
			s16 xa_prev_r = 0;
			u32 xa_phase = 0;
			u32 xa_source_rate = 0;
			u8 atv_pending[2][2] {};
			u8 atv_active[2][2] {};
			u8 last_sector_header[4] {};
			u8 last_sector_subheader[4] {};
			u8 have_sector_header = 0;
			u32 last_sector_lba = 0;
		};

		struct TimersSnapshot {
			u32 timer_value[3] {};
			u16 timer_mode[3] {};
			u16 timer_target[3] {};
			u8 timer_irq_occured[3] {};
			u8 timer_paused[3] {};
		};

		struct DmaChannelSnapshot {
			u32 control = 0;
			u32 block = 0;
			u32 base_addr = 0;
		};

		struct DmaSnapshot {
			u32 reg_control = 0;
			u32 reg_interrupt = 0;
			u8 irq_pending = 0;
			DmaChannelSnapshot channels[7];
		};

		struct MachineSnapshot {
			u64 audio_frames_generated = 0;
			u8 disc_mounted = 0;
			int music_volume = 100;
			int sfx_volume = 100;
			u8 bass_boost = 0;
			u8 high_quality_audio = 0;
			u8 use_jit = 0;
			CpuSnapshot cpu;
			InterruptsSnapshot interrupts;
			std::vector<u8> ram;
			std::vector<u8> scratchpad;
			std::vector<u8> expansion;
			GpuSnapshot gpu;
			MdecSnapshot mdec;
			SpuSnapshot spu;
			JoypadSnapshot joypad;
			CdromSnapshot cdrom;
			TimersSnapshot timers;
			DmaSnapshot dma;
		};

	} // namespace

	struct PsxStateIo {
		static void writeVolume(StateWriter &w, const spu::Spu::VolumeState &v) {
			w.pod(v.reg);
			w.pod(v.level);
			w.pod(v.counter);
		}

		static SpuVolumeSnapshot readVolume(StateReader &r) {
			SpuVolumeSnapshot s;
			s.reg = r.pod<u16>();
			s.level = r.pod<s32>();
			s.counter = r.pod<u32>();
			return s;
		}

		static void writeSpuVoice(StateWriter &w, const spu::Spu::Voice &v) {
			writeVolume(w, v.volumeLeft);
			writeVolume(w, v.volumeRight);
			w.pod(v.pitch);
			w.pod(v.startAddress);
			w.pod(v.adsrLow);
			w.pod(v.adsrHigh);
			w.pod(v.repeatAddress);
			w.pod(static_cast<u8>(v.phase));
			w.pod(static_cast<u8>(v.active ? 1 : 0));
			w.pod(static_cast<u8>(v.blockLoaded ? 1 : 0));
			w.pod(v.curAddress);
			w.pod(v.blockAddress);
			w.pod(v.blockFlags);
			w.pod(v.hist1);
			w.pod(v.hist2);
			for (s16 sample : v.decoded) {
				w.pod(sample);
			}
			for (s16 sample : v.tail) {
				w.pod(sample);
			}
			w.pod(v.pitchCounter);
			w.pod(v.env);
			w.pod(v.envCounter);
		}

		static SpuVoiceSnapshot readSpuVoice(StateReader &r) {
			SpuVoiceSnapshot s;
			s.volume_left = readVolume(r);
			s.volume_right = readVolume(r);
			s.pitch = r.pod<u16>();
			s.start_address = r.pod<u16>();
			s.adsr_low = r.pod<u16>();
			s.adsr_high = r.pod<u16>();
			s.repeat_address = r.pod<u16>();
			s.phase = r.pod<u8>();
			s.active = r.pod<u8>();
			s.block_loaded = r.pod<u8>();
			s.cur_address = r.pod<u32>();
			s.block_address = r.pod<u32>();
			s.block_flags = r.pod<u8>();
			s.hist1 = r.pod<s16>();
			s.hist2 = r.pod<s16>();
			for (s16 &sample : s.decoded) {
				sample = r.pod<s16>();
			}
			for (s16 &sample : s.tail) {
				sample = r.pod<s16>();
			}
			s.pitch_counter = r.pod<u32>();
			s.env = r.pod<s32>();
			s.env_counter = r.pod<u32>();
			return s;
		}

		static void writeGte(StateWriter &w, const cpu::gte::Gte &g) {
			for (u32 i = 0; i < 3; ++i) {
				w.pod(g.v[i].x);
				w.pod(g.v[i].y);
				w.pod(g.v[i].z);
			}
			w.pod(g.rgbc.r);
			w.pod(g.rgbc.g);
			w.pod(g.rgbc.b);
			w.pod(g.rgbc.a);
			w.pod(g.avg_z);
			for (s16 value : g.ir) {
				w.pod(value);
			}
			for (u32 i = 0; i < 4; ++i) {
				w.pod(g.s_xy[i].x);
				w.pod(g.s_xy[i].y);
			}
			for (u16 value : g.s_z) {
				w.pod(value);
			}
			for (u32 i = 0; i < 3; ++i) {
				w.pod(g.rgb_fifo[i].r);
				w.pod(g.rgb_fifo[i].g);
				w.pod(g.rgb_fifo[i].b);
				w.pod(g.rgb_fifo[i].a);
			}
			w.pod(g.res);
			for (s32 value : g.mac) {
				w.pod(value);
			}
			w.pod(g.rgb_conv);
			w.pod(g.lzcs);
			w.pod(g.lzcr);
			for (u32 r = 0; r < 3; ++r) {
				for (u32 c = 0; c < 3; ++c) {
					w.pod(g.rot_mat.m[r][c]);
				}
			}
			w.pod(g.trans_vec.x);
			w.pod(g.trans_vec.y);
			w.pod(g.trans_vec.z);
			for (u32 r = 0; r < 3; ++r) {
				for (u32 c = 0; c < 3; ++c) {
					w.pod(g.light_mat.m[r][c]);
				}
			}
			w.pod(g.bg_col.r);
			w.pod(g.bg_col.g);
			w.pod(g.bg_col.b);
			for (u32 r = 0; r < 3; ++r) {
				for (u32 c = 0; c < 3; ++c) {
					w.pod(g.light_col_src_mat.m[r][c]);
				}
			}
			w.pod(g.far_color.r);
			w.pod(g.far_color.g);
			w.pod(g.far_color.b);
			w.pod(g.screen_offset.x);
			w.pod(g.screen_offset.y);
			w.pod(g.h);
			w.pod(g.dqa);
			w.pod(g.dqb);
			w.pod(g.zsf3);
			w.pod(g.zsf4);
			w.pod(g.flag.word);
			w.pod(static_cast<u8>(g.m_sf ? 1 : 0));
			w.pod(static_cast<u8>(g.m_lm ? 1 : 0));
		}

		static GteSnapshot readGte(StateReader &r) {
			GteSnapshot s;
			for (u32 i = 0; i < 3; ++i) {
				s.vx[i] = r.pod<s16>();
				s.vy[i] = r.pod<s16>();
				s.vz[i] = r.pod<s16>();
			}
			for (u8 &c : s.rgbc) {
				c = r.pod<u8>();
			}
			s.avg_z = r.pod<u16>();
			for (s16 &value : s.ir) {
				value = r.pod<s16>();
			}
			for (u32 i = 0; i < 4; ++i) {
				s.sxy_x[i] = r.pod<s16>();
				s.sxy_y[i] = r.pod<s16>();
			}
			for (u16 &value : s.sz) {
				value = r.pod<u16>();
			}
			for (u32 i = 0; i < 3; ++i) {
				for (u32 c = 0; c < 4; ++c) {
					s.rgb_fifo[i][c] = r.pod<u8>();
				}
			}
			s.res = r.pod<u32>();
			for (s32 &value : s.mac) {
				value = r.pod<s32>();
			}
			s.rgb_conv = r.pod<u16>();
			s.lzcs = r.pod<s32>();
			s.lzcr = r.pod<s32>();
			for (u32 row = 0; row < 3; ++row) {
				for (u32 col = 0; col < 3; ++col) {
					s.rot[row][col] = r.pod<s16>();
				}
			}
			s.trans[0] = r.pod<s32>();
			s.trans[1] = r.pod<s32>();
			s.trans[2] = r.pod<s32>();
			for (u32 row = 0; row < 3; ++row) {
				for (u32 col = 0; col < 3; ++col) {
					s.light[row][col] = r.pod<s16>();
				}
			}
			s.bg[0] = r.pod<s32>();
			s.bg[1] = r.pod<s32>();
			s.bg[2] = r.pod<s32>();
			for (u32 row = 0; row < 3; ++row) {
				for (u32 col = 0; col < 3; ++col) {
					s.light_col[row][col] = r.pod<s16>();
				}
			}
			s.far_color[0] = r.pod<s32>();
			s.far_color[1] = r.pod<s32>();
			s.far_color[2] = r.pod<s32>();
			s.screen_offset[0] = r.pod<s32>();
			s.screen_offset[1] = r.pod<s32>();
			s.h = r.pod<u16>();
			s.dqa = r.pod<s16>();
			s.dqb = r.pod<s32>();
			s.zsf3 = r.pod<s16>();
			s.zsf4 = r.pod<s16>();
			s.flag = r.pod<u32>();
			s.sf = r.pod<u8>();
			s.lm = r.pod<u8>();
			return s;
		}

		static void commitGte(cpu::gte::Gte &g, const GteSnapshot &s) {
			for (u32 i = 0; i < 3; ++i) {
				g.v[i].x = s.vx[i];
				g.v[i].y = s.vy[i];
				g.v[i].z = s.vz[i];
			}
			g.rgbc.r = s.rgbc[0];
			g.rgbc.g = s.rgbc[1];
			g.rgbc.b = s.rgbc[2];
			g.rgbc.a = s.rgbc[3];
			g.avg_z = s.avg_z;
			for (u32 i = 0; i < 4; ++i) {
				g.ir[i] = s.ir[i];
			}
			for (u32 i = 0; i < 4; ++i) {
				g.s_xy[i].x = s.sxy_x[i];
				g.s_xy[i].y = s.sxy_y[i];
			}
			for (u32 i = 0; i < 4; ++i) {
				g.s_z[i] = s.sz[i];
			}
			for (u32 i = 0; i < 3; ++i) {
				g.rgb_fifo[i].r = s.rgb_fifo[i][0];
				g.rgb_fifo[i].g = s.rgb_fifo[i][1];
				g.rgb_fifo[i].b = s.rgb_fifo[i][2];
				g.rgb_fifo[i].a = s.rgb_fifo[i][3];
			}
			g.res = s.res;
			for (u32 i = 0; i < 4; ++i) {
				g.mac[i] = s.mac[i];
			}
			g.rgb_conv = s.rgb_conv;
			g.lzcs = s.lzcs;
			g.lzcr = s.lzcr;
			for (u32 row = 0; row < 3; ++row) {
				for (u32 col = 0; col < 3; ++col) {
					g.rot_mat.m[row][col] = s.rot[row][col];
				}
			}
			g.trans_vec.x = s.trans[0];
			g.trans_vec.y = s.trans[1];
			g.trans_vec.z = s.trans[2];
			for (u32 row = 0; row < 3; ++row) {
				for (u32 col = 0; col < 3; ++col) {
					g.light_mat.m[row][col] = s.light[row][col];
				}
			}
			g.bg_col.r = s.bg[0];
			g.bg_col.g = s.bg[1];
			g.bg_col.b = s.bg[2];
			for (u32 row = 0; row < 3; ++row) {
				for (u32 col = 0; col < 3; ++col) {
					g.light_col_src_mat.m[row][col] = s.light_col[row][col];
				}
			}
			g.far_color.r = s.far_color[0];
			g.far_color.g = s.far_color[1];
			g.far_color.b = s.far_color[2];
			g.screen_offset.x = s.screen_offset[0];
			g.screen_offset.y = s.screen_offset[1];
			g.h = s.h;
			g.dqa = s.dqa;
			g.dqb = s.dqb;
			g.zsf3 = s.zsf3;
			g.zsf4 = s.zsf4;
			g.flag.word = s.flag;
			g.m_sf = s.sf != 0;
			g.m_lm = s.lm != 0;
		}

		static void writeCpu(StateWriter &w, const cpu::Cpu &c) {
			for (u32 value : c.m_gpr) {
				w.pod(value);
			}
			w.pod(static_cast<u32>(c.m_pc_current));
			w.pod(static_cast<u32>(c.m_pc));
			w.pod(static_cast<u32>(c.m_pc_next));
			w.pod(static_cast<u32>(c.m_hi));
			w.pod(static_cast<u32>(c.m_lo));
			w.pod(static_cast<u32>(c.m_cop0_bpc));
			w.pod(static_cast<u32>(c.m_cop0_bda));
			w.pod(static_cast<u32>(c.m_cop0_jumpdest));
			w.pod(static_cast<u32>(c.m_cop0_dcic));
			w.pod(static_cast<u32>(c.m_cop0_bad_vaddr));
			w.pod(static_cast<u32>(c.m_cop0_bdam));
			w.pod(static_cast<u32>(c.m_cop0_bpcm));
			w.pod(c.m_cop0_status.word);
			w.pod(c.m_cop0_cause.word);
			w.pod(static_cast<u32>(c.m_cop0_epc));
			w.pod(static_cast<u8>(c.m_slot_current.reg));
			w.pod(c.m_slot_current.val);
			w.pod(c.m_slot_current.val_prev);
			w.pod(static_cast<u8>(c.m_slot_next.reg));
			w.pod(c.m_slot_next.val);
			w.pod(c.m_slot_next.val_prev);
			w.pod(static_cast<u8>(c.m_branch_taken ? 1 : 0));
			w.pod(static_cast<u8>(c.m_branch_taken_saved ? 1 : 0));
			w.pod(static_cast<u8>(c.m_in_branch_delay_slot ? 1 : 0));
			w.pod(static_cast<u8>(c.m_in_branch_delay_slot_saved ? 1 : 0));
			writeGte(w, c.m_gte);
		}

		static CpuSnapshot readCpu(StateReader &r) {
			CpuSnapshot s;
			for (u32 &value : s.gpr) {
				value = r.pod<u32>();
			}
			s.pc_current = r.pod<u32>();
			s.pc = r.pod<u32>();
			s.pc_next = r.pod<u32>();
			s.hi = r.pod<u32>();
			s.lo = r.pod<u32>();
			s.bpc = r.pod<u32>();
			s.bda = r.pod<u32>();
			s.jumpdest = r.pod<u32>();
			s.dcic = r.pod<u32>();
			s.bad_vaddr = r.pod<u32>();
			s.bdam = r.pod<u32>();
			s.bpcm = r.pod<u32>();
			s.cop0_status = r.pod<u32>();
			s.cop0_cause = r.pod<u32>();
			s.cop0_epc = r.pod<u32>();
			s.slot_cur_reg = r.pod<u8>();
			s.slot_cur_val = r.pod<u32>();
			s.slot_cur_val_prev = r.pod<u32>();
			s.slot_next_reg = r.pod<u8>();
			s.slot_next_val = r.pod<u32>();
			s.slot_next_val_prev = r.pod<u32>();
			s.branch_taken = r.pod<u8>();
			s.branch_taken_saved = r.pod<u8>();
			s.in_branch_delay_slot = r.pod<u8>();
			s.in_branch_delay_slot_saved = r.pod<u8>();
			s.gte = readGte(r);
			return s;
		}

		static void commitCpu(cpu::Cpu &c, const CpuSnapshot &s) {
			for (u32 i = 0; i < 32; ++i) {
				c.m_gpr[i] = s.gpr[i];
			}
			c.m_pc_current = static_cast<cpu::Register>(s.pc_current);
			c.m_pc = static_cast<cpu::Register>(s.pc);
			c.m_pc_next = static_cast<cpu::Register>(s.pc_next);
			c.m_hi = static_cast<cpu::Register>(s.hi);
			c.m_lo = static_cast<cpu::Register>(s.lo);
			c.m_cop0_bpc = s.bpc;
			c.m_cop0_bda = s.bda;
			c.m_cop0_jumpdest = s.jumpdest;
			c.m_cop0_dcic = s.dcic;
			c.m_cop0_bad_vaddr = s.bad_vaddr;
			c.m_cop0_bdam = s.bdam;
			c.m_cop0_bpcm = s.bpcm;
			c.m_cop0_status.word = s.cop0_status;
			c.m_cop0_cause.word = s.cop0_cause;
			c.m_cop0_epc = s.cop0_epc;
			c.m_slot_current.reg = static_cast<cpu::RegisterIndex>(s.slot_cur_reg);
			c.m_slot_current.val = s.slot_cur_val;
			c.m_slot_current.val_prev = s.slot_cur_val_prev;
			c.m_slot_next.reg = static_cast<cpu::RegisterIndex>(s.slot_next_reg);
			c.m_slot_next.val = s.slot_next_val;
			c.m_slot_next.val_prev = s.slot_next_val_prev;
			c.m_branch_taken = s.branch_taken != 0;
			c.m_branch_taken_saved = s.branch_taken_saved != 0;
			c.m_in_branch_delay_slot = s.in_branch_delay_slot != 0;
			c.m_in_branch_delay_slot_saved = s.in_branch_delay_slot_saved != 0;
			c.m_jitInstructions = 0;
			commitGte(c.m_gte, s.gte);
		}

		static void writeGpu(StateWriter &w, const gpu::Gpu &g) {
			w.pod(g.m_gpustat.word);
			w.pod(g.m_tex_window.word);
			w.pod(g.m_drawing_area_top_left.word);
			w.pod(g.m_drawing_area_bottom_right.word);
			w.pod(g.m_drawing_offset.word);
			w.pod(g.m_draw_mode.word);
			w.pod(g.m_display_area.word);
			w.pod(g.m_hdisplay_range.word);
			w.pod(g.m_vdisplay_range.word);
			w.pod(static_cast<u32>(kVramHalfwords));
			w.raw(g.m_vram->data(), kVramHalfwords * sizeof(u16));
			w.pod(g.m_vram_transfer_x);
			w.pod(g.m_vram_transfer_y);
			w.pod(g.m_vram_transfer_x_start);
			w.pod(g.m_vram_transfer_width);
			w.pod(g.m_vram_transfer_height);
			w.pod(g.m_frames);
			w.pod(static_cast<u8>(g.m_gp0_cmd_type));
			w.pod(g.m_gp0_arg_count);
			w.pod(g.m_gp0_arg_index);
			w.pod(g.m_vblank_cycles_left);
			writeVector(w, g.m_gp0_cmd);
		}

		static bool readGpu(StateReader &r, GpuSnapshot &s, std::string &error) {
			s.gpustat = r.pod<u32>();
			s.tex_window = r.pod<u32>();
			s.drawing_area_top_left = r.pod<u32>();
			s.drawing_area_bottom_right = r.pod<u32>();
			s.drawing_offset = r.pod<u32>();
			s.draw_mode = r.pod<u32>();
			s.display_area = r.pod<u32>();
			s.hdisplay_range = r.pod<u32>();
			s.vdisplay_range = r.pod<u32>();
			const u32 vramCount = r.pod<u32>();
			if (!r.ok() || vramCount != kVramHalfwords) {
				error = "save-state GPU VRAM size mismatch";
				return false;
			}
			s.vram.resize(vramCount);
			r.raw(s.vram.data(), s.vram.size() * sizeof(u16));
			s.transfer_x = r.pod<u16>();
			s.transfer_y = r.pod<u16>();
			s.transfer_x_start = r.pod<u16>();
			s.transfer_width = r.pod<u16>();
			s.transfer_height = r.pod<u16>();
			s.frames = r.pod<u32>();
			s.gp0_cmd_type = r.pod<u8>();
			s.arg_count = r.pod<u32>();
			s.arg_index = r.pod<u32>();
			s.vblank_cycles_left = r.pod<s32>();
			if (!readVector(r, s.gp0_cmd, 4096, error, "GPU command buffer")) {
				return false;
			}
			if (!r.ok() || s.gp0_cmd_type > static_cast<u8>(gpu::Gp0CommandType::Invalid)) {
				error = "corrupt save-state GPU command state";
				return false;
			}
			return true;
		}

		static void commitGpu(gpu::Gpu &g, const GpuSnapshot &s) {
			g.m_gpustat.word = s.gpustat;
			g.m_tex_window.word = s.tex_window;
			g.m_drawing_area_top_left.word = s.drawing_area_top_left;
			g.m_drawing_area_bottom_right.word = s.drawing_area_bottom_right;
			g.m_drawing_offset.word = s.drawing_offset;
			g.m_draw_mode.word = s.draw_mode;
			g.m_display_area.word = s.display_area;
			g.m_hdisplay_range.word = s.hdisplay_range;
			g.m_vdisplay_range.word = s.vdisplay_range;
			std::memcpy(g.m_vram->data(), s.vram.data(), kVramHalfwords * sizeof(u16));
			g.m_vram_transfer_x = s.transfer_x;
			g.m_vram_transfer_y = s.transfer_y;
			g.m_vram_transfer_x_start = s.transfer_x_start;
			g.m_vram_transfer_width = s.transfer_width;
			g.m_vram_transfer_height = s.transfer_height;
			g.m_frames = s.frames;
			g.m_gp0_cmd_type = static_cast<gpu::Gp0CommandType>(s.gp0_cmd_type);
			g.m_gp0_arg_count = s.arg_count;
			g.m_gp0_arg_index = s.arg_index;
			g.m_gp0_cmd = s.gp0_cmd;
			g.m_vblank_cycles_left = s.vblank_cycles_left;
			g.m_gp0_cmds_cur_frame.clear();
			g.m_gp0_cmds_record.clear();
		}

		static void writeMdec(StateWriter &w, const mdec::Mdec &m) {
			w.pod(static_cast<u8>(m.m_state));
			w.pod(m.m_status);
			w.pod(static_cast<u8>(m.m_enableDmaIn ? 1 : 0));
			w.pod(static_cast<u8>(m.m_enableDmaOut ? 1 : 0));
			w.pod(static_cast<u32>(m.m_inFifo.size()));
			for (u16 value : m.m_inFifo) {
				w.pod(value);
			}
			w.pod(static_cast<u32>(m.m_outFifo.size()));
			for (u32 value : m.m_outFifo) {
				w.pod(value);
			}
			for (u8 value : m.m_quantY) {
				w.pod(value);
			}
			for (u8 value : m.m_quantUv) {
				w.pod(value);
			}
			for (s16 value : m.m_scaleTable) {
				w.pod(value);
			}
			for (const auto &block : m.m_blocks) {
				for (s16 value : block) {
					w.pod(value);
				}
			}
			w.pod(m.m_currentBlock);
			w.pod(m.m_currentCoefficient);
			w.pod(m.m_qScale);
			w.pod(m.m_remainingHalfwords);
			w.pod(m.m_outputDepth);
			w.pod(static_cast<u8>(m.m_outputSigned ? 1 : 0));
			w.pod(static_cast<u8>(m.m_outputBit15 ? 1 : 0));
			for (u32 value : m.m_blockRgb) {
				w.pod(value);
			}
		}

		static bool readMdec(StateReader &r, MdecSnapshot &s, std::string &error) {
			s.state = r.pod<u8>();
			s.status = r.pod<u32>();
			s.enable_dma_in = r.pod<u8>();
			s.enable_dma_out = r.pod<u8>();
			const u32 inCount = r.pod<u32>();
			if (!r.ok() || inCount > (1u << 20)) {
				error = "save-state MDEC input FIFO size mismatch";
				return false;
			}
			s.in_fifo.resize(inCount);
			for (u16 &value : s.in_fifo) {
				value = r.pod<u16>();
			}
			const u32 outCount = r.pod<u32>();
			if (!r.ok() || outCount > (1u << 20)) {
				error = "save-state MDEC output FIFO size mismatch";
				return false;
			}
			s.out_fifo.resize(outCount);
			for (u32 &value : s.out_fifo) {
				value = r.pod<u32>();
			}
			for (u8 &value : s.quant_y) {
				value = r.pod<u8>();
			}
			for (u8 &value : s.quant_uv) {
				value = r.pod<u8>();
			}
			for (s16 &value : s.scale_table) {
				value = r.pod<s16>();
			}
			for (auto &block : s.blocks) {
				for (s16 &value : block) {
					value = r.pod<s16>();
				}
			}
			s.current_block = r.pod<u32>();
			s.current_coefficient = r.pod<u32>();
			s.q_scale = r.pod<u32>();
			s.remaining_halfwords = r.pod<u32>();
			s.output_depth = r.pod<u8>();
			s.output_signed = r.pod<u8>();
			s.output_bit15 = r.pod<u8>();
			for (u32 &value : s.block_rgb) {
				value = r.pod<u32>();
			}
			if (!r.ok() || s.state > static_cast<u8>(mdec::Mdec::State::NoCommand)) {
				error = "corrupt save-state MDEC state";
				return false;
			}
			return true;
		}

		static void commitMdec(mdec::Mdec &m, const MdecSnapshot &s) {
			m.m_state = static_cast<mdec::Mdec::State>(s.state);
			m.m_status = s.status;
			m.m_enableDmaIn = s.enable_dma_in != 0;
			m.m_enableDmaOut = s.enable_dma_out != 0;
			m.m_inFifo.assign(s.in_fifo.begin(), s.in_fifo.end());
			m.m_outFifo.assign(s.out_fifo.begin(), s.out_fifo.end());
			std::copy(std::begin(s.quant_y), std::end(s.quant_y), m.m_quantY.begin());
			std::copy(std::begin(s.quant_uv), std::end(s.quant_uv), m.m_quantUv.begin());
			std::copy(std::begin(s.scale_table), std::end(s.scale_table), m.m_scaleTable.begin());
			for (u32 i = 0; i < m.m_blocks.size(); ++i) {
				std::copy(std::begin(s.blocks[i]), std::end(s.blocks[i]), m.m_blocks[i].begin());
			}
			m.m_currentBlock = s.current_block;
			m.m_currentCoefficient = s.current_coefficient;
			m.m_qScale = s.q_scale;
			m.m_remainingHalfwords = s.remaining_halfwords;
			m.m_outputDepth = s.output_depth;
			m.m_outputSigned = s.output_signed != 0;
			m.m_outputBit15 = s.output_bit15 != 0;
			std::copy(std::begin(s.block_rgb), std::end(s.block_rgb), m.m_blockRgb.begin());
		}

		static void writeSpu(StateWriter &w, const spu::Spu &s) {
			w.pod(static_cast<u32>(s.ram_.size()));
			w.raw(s.ram_.data(), s.ram_.size());
			for (const auto &voice : s.voices_) {
				writeSpuVoice(w, voice);
			}
			for (u16 value : s.regs_) {
				w.pod(value);
			}
			writeVolume(w, s.mainVolumeLeft_);
			writeVolume(w, s.mainVolumeRight_);
			w.pod(s.cdAudioVolumeLeft_);
			w.pod(s.cdAudioVolumeRight_);
			writeVector(w, s.cdAudioRing_);
			w.pod(s.cdAudioRead_);
			w.pod(s.cdAudioWrite_);
			w.pod(s.cdAudioCount_);
			w.pod(s.transferAddress_);
			w.pod(s.control_);
			w.pod(s.status_);
			w.pod(s.irqAddress_);
			w.pod(static_cast<u8>(s.irqPending_ ? 1 : 0));
			w.pod(s.cycleAccumulator_);
			w.pod(s.voiceOnMask_);
			w.pod(s.endx_);
			writeVector(w, s.pending_);
			w.pod(s.mixedFrames_);
		}

		static bool readSpu(StateReader &r, SpuSnapshot &s, std::string &error) {
			if (!readExactVector(r, s.ram, kSpuRamSize, error, "SPU RAM")) {
				return false;
			}
			for (auto &voice : s.voices) {
				voice = readSpuVoice(r);
			}
			for (u16 &value : s.regs) {
				value = r.pod<u16>();
			}
			s.main_left = readVolume(r);
			s.main_right = readVolume(r);
			s.cd_volume_left = r.pod<s16>();
			s.cd_volume_right = r.pod<s16>();
			if (!readExactVector(r, s.cd_ring, 65536u * 2u, error, "SPU CD audio ring")) {
				return false;
			}
			s.cd_read = r.pod<u32>();
			s.cd_write = r.pod<u32>();
			s.cd_count = r.pod<u32>();
			s.transfer_address = r.pod<u32>();
			s.control = r.pod<u16>();
			s.status = r.pod<u16>();
			s.irq_address = r.pod<u16>();
			s.irq_pending = r.pod<u8>();
			s.cycle_accumulator = r.pod<u32>();
			s.voice_on_mask = r.pod<u32>();
			s.endx = r.pod<u32>();
			if (!readVector(r, s.pending, 2u * 1024u * 1024u, error, "SPU output queue")) {
				return false;
			}
			s.mixed_frames = r.pod<u32>();
			if (!r.ok() || s.irq_pending > 1) {
				error = "corrupt save-state SPU state";
				return false;
			}
			for (const auto &voice : s.voices) {
				if (voice.phase > static_cast<u8>(spu::Spu::AdsrPhase::Release) || voice.active > 1 || voice.block_loaded > 1) {
					error = "corrupt save-state SPU voice state";
					return false;
				}
			}
			return true;
		}

		static void commitSpu(spu::Spu &s, const SpuSnapshot &snap) {
			s.ram_ = snap.ram;
			for (u32 i = 0; i < spu::Spu::kVoiceCount; ++i) {
				const SpuVoiceSnapshot &v = snap.voices[i];
				spu::Spu::Voice &dst = s.voices_[i];
				dst.volumeLeft.reg = v.volume_left.reg;
				dst.volumeLeft.level = v.volume_left.level;
				dst.volumeLeft.counter = v.volume_left.counter;
				dst.volumeRight.reg = v.volume_right.reg;
				dst.volumeRight.level = v.volume_right.level;
				dst.volumeRight.counter = v.volume_right.counter;
				dst.pitch = v.pitch;
				dst.startAddress = v.start_address;
				dst.adsrLow = v.adsr_low;
				dst.adsrHigh = v.adsr_high;
				dst.repeatAddress = v.repeat_address;
				dst.phase = static_cast<spu::Spu::AdsrPhase>(v.phase);
				dst.active = v.active != 0;
				dst.blockLoaded = v.block_loaded != 0;
				dst.curAddress = v.cur_address;
				dst.blockAddress = v.block_address;
				dst.blockFlags = v.block_flags;
				dst.hist1 = v.hist1;
				dst.hist2 = v.hist2;
				std::copy(std::begin(v.decoded), std::end(v.decoded), std::begin(dst.decoded));
				std::copy(std::begin(v.tail), std::end(v.tail), std::begin(dst.tail));
				dst.pitchCounter = v.pitch_counter;
				dst.env = v.env;
				dst.envCounter = v.env_counter;
			}
			std::copy(std::begin(snap.regs), std::end(snap.regs), s.regs_.begin());
			s.mainVolumeLeft_.reg = snap.main_left.reg;
			s.mainVolumeLeft_.level = snap.main_left.level;
			s.mainVolumeLeft_.counter = snap.main_left.counter;
			s.mainVolumeRight_.reg = snap.main_right.reg;
			s.mainVolumeRight_.level = snap.main_right.level;
			s.mainVolumeRight_.counter = snap.main_right.counter;
			s.cdAudioVolumeLeft_ = snap.cd_volume_left;
			s.cdAudioVolumeRight_ = snap.cd_volume_right;
			s.cdAudioRing_ = snap.cd_ring;
			s.cdAudioRead_ = snap.cd_read;
			s.cdAudioWrite_ = snap.cd_write;
			s.cdAudioCount_ = snap.cd_count;
			s.transferAddress_ = snap.transfer_address;
			s.control_ = snap.control;
			s.status_ = snap.status;
			s.irqAddress_ = snap.irq_address;
			s.irqPending_ = snap.irq_pending != 0;
			s.cycleAccumulator_ = snap.cycle_accumulator;
			s.voiceOnMask_ = snap.voice_on_mask;
			s.endx_ = snap.endx;
			s.pending_ = snap.pending;
			s.mixedFrames_ = snap.mixed_frames;
		}

		static void writeMemoryCard(StateWriter &w, const io::MemoryCard &c) {
			writeVector(w, c.image_);
			w.pod(c.flag_);
			w.pod(static_cast<u8>(c.command_));
			w.pod(c.step_);
			w.pod(c.addrMsb_);
			w.pod(c.addrLsb_);
			w.pod(c.prevByte_);
			w.pod(c.checksum_);
			w.pod(c.receivedChecksum_);
			w.pod(static_cast<u8>(c.sectorValid_ ? 1 : 0));
			w.pod(c.dataIndex_);
			w.fixed(c.writeBuf_);
			w.pod(static_cast<u8>(c.dirty_ ? 1 : 0));
		}

		static bool readMemoryCard(StateReader &r, MemoryCardSnapshot &s, std::string &error) {
			if (!readExactVector(r, s.image, kCardImageSize, error, "memory card image")) {
				return false;
			}
			s.flag = r.pod<u8>();
			s.command = r.pod<u8>();
			s.step = r.pod<u8>();
			s.addr_msb = r.pod<u8>();
			s.addr_lsb = r.pod<u8>();
			s.prev_byte = r.pod<u8>();
			s.checksum = r.pod<u8>();
			s.received_checksum = r.pod<u8>();
			s.sector_valid = r.pod<u8>();
			s.data_index = r.pod<u8>();
			r.raw(s.write_buf, sizeof(s.write_buf));
			s.dirty = r.pod<u8>();
			if (!r.ok() || s.command > static_cast<u8>(io::MemoryCard::Command::Invalid) || s.sector_valid > 1 || s.dirty > 1) {
				error = "corrupt save-state memory card";
				return false;
			}
			return true;
		}

		static void commitMemoryCard(io::MemoryCard &c, const MemoryCardSnapshot &s) {
			c.image_ = s.image;
			c.flag_ = s.flag;
			c.command_ = static_cast<io::MemoryCard::Command>(s.command);
			c.step_ = s.step;
			c.addrMsb_ = s.addr_msb;
			c.addrLsb_ = s.addr_lsb;
			c.prevByte_ = s.prev_byte;
			c.checksum_ = s.checksum;
			c.receivedChecksum_ = s.received_checksum;
			c.sectorValid_ = s.sector_valid != 0;
			c.dataIndex_ = s.data_index;
			std::memcpy(c.writeBuf_.data(), s.write_buf, sizeof(s.write_buf));
			c.dirty_ = s.dirty != 0;
		}

		static void writeJoypad(StateWriter &w, const io::Joypad &j) {
			w.pod(j.m_reg_mode);
			w.pod(j.m_reg_ctrl);
			w.pod(j.m_reg_baud);
			w.pod(static_cast<u8>(j.m_rx_has_data ? 1 : 0));
			w.pod(j.m_rx_data);
			w.pod(static_cast<u8>(j.m_irq ? 1 : 0));
			w.pod(j.m_irq_timer);
			w.pod(static_cast<u8>(j.m_ack ? 1 : 0));
			w.pod(static_cast<u8>(j.m_device_selected));
			w.pod(j.m_selected_card_port);
			for (const auto &controller : j.m_digital_controllers) {
				w.pod(controller.m_read_idx);
				w.pod(controller.m_buttons.word);
				w.pod(controller.m_buttons_pressed_latch.word);
			}
			for (const auto &card : j.m_memory_cards) {
				writeMemoryCard(w, card);
			}
		}

		static bool readJoypad(StateReader &r, JoypadSnapshot &s, std::string &error) {
			s.reg_mode = r.pod<u16>();
			s.reg_ctrl = r.pod<u16>();
			s.reg_baud = r.pod<u16>();
			s.rx_has_data = r.pod<u8>();
			s.rx_data = r.pod<u8>();
			s.irq = r.pod<u8>();
			s.irq_timer = r.pod<u8>();
			s.ack = r.pod<u8>();
			s.device_selected = r.pod<u8>();
			s.selected_card_port = r.pod<u8>();
			for (auto &controller : s.controllers) {
				controller.read_idx = r.pod<u8>();
				controller.buttons = r.pod<u16>();
				controller.buttons_latch = r.pod<u16>();
			}
			for (auto &card : s.cards) {
				if (!readMemoryCard(r, card, error)) {
					return false;
				}
			}
			if (!r.ok() || s.rx_has_data > 1 || s.irq > 1 || s.ack > 1 || s.device_selected > static_cast<u8>(io::Joypad::Device::MemoryCard) || s.selected_card_port > 1) {
				error = "corrupt save-state joypad state";
				return false;
			}
			return true;
		}

		static void commitJoypad(io::Joypad &j, const JoypadSnapshot &s) {
			j.m_reg_mode = s.reg_mode;
			j.m_reg_ctrl = s.reg_ctrl;
			j.m_reg_baud = s.reg_baud;
			j.m_rx_has_data = s.rx_has_data != 0;
			j.m_rx_data = s.rx_data;
			j.m_irq = s.irq != 0;
			j.m_irq_timer = s.irq_timer;
			j.m_ack = s.ack != 0;
			j.m_device_selected = static_cast<io::Joypad::Device>(s.device_selected);
			j.m_selected_card_port = s.selected_card_port;
			for (u32 i = 0; i < 2; ++i) {
				j.m_digital_controllers[i].m_read_idx = s.controllers[i].read_idx;
				j.m_digital_controllers[i].m_buttons.word = s.controllers[i].buttons;
				j.m_digital_controllers[i].m_buttons_pressed_latch.word = s.controllers[i].buttons_latch;
				commitMemoryCard(j.m_memory_cards[i], s.cards[i]);
			}
		}

		static void writeCdrom(StateWriter &w, const io::CdromDrive &c) {
			w.pod(c.m_reg_status.byte);
			w.pod(c.m_stat_code.byte);
			w.pod(c.m_mode.byte);
			w.pod(c.m_seek_sector);
			w.pod(c.m_read_sector);
			writeByteDeque(w, c.m_param_fifo);
			w.pod(static_cast<u32>(c.m_irq_fifo.size()));
			for (auto entry : c.m_irq_fifo) {
				w.pod(static_cast<u8>(entry));
			}
			writeByteDeque(w, c.m_resp_fifo);
			w.pod(static_cast<u32>(c.m_pending_resp_data.size()));
			for (const auto &response : c.m_pending_resp_data) {
				writeVector(w, response);
			}
			w.pod(c.m_reg_int_enable);
			w.pod(c.m_command_irq_delay_steps);
			w.pod(c.m_steps_until_read_sect);
			w.pod(static_cast<u8>(c.m_seek_pending ? 1 : 0));
			w.pod(c.m_steps_until_seek_done);
			w.pod(static_cast<u8>(c.m_read_toc_pending ? 1 : 0));
			w.pod(c.m_steps_until_read_toc_done);
			writeVector(w, c.m_read_buf);
			writeVector(w, c.m_data_buf);
			w.pod(c.m_data_buffer_index);
			w.pod(static_cast<u8>(c.m_muted ? 1 : 0));
			w.pod(static_cast<u8>(c.m_adpcm_muted ? 1 : 0));
			w.pod(c.m_xa_filter_file);
			w.pod(c.m_xa_filter_channel);
			w.pod(c.m_xa_current_file);
			w.pod(c.m_xa_current_channel);
			w.pod(static_cast<u8>(c.m_xa_current_set ? 1 : 0));
			w.pod(c.m_xa_hist_l1);
			w.pod(c.m_xa_hist_l2);
			w.pod(c.m_xa_hist_r1);
			w.pod(c.m_xa_hist_r2);
			w.pod(c.m_xa_prev_l);
			w.pod(c.m_xa_prev_r);
			w.pod(c.m_xa_phase);
			w.pod(c.m_xa_source_rate);
			for (u32 row = 0; row < 2; ++row) {
				for (u32 col = 0; col < 2; ++col) {
					w.pod(c.m_atv_pending[row][col]);
				}
			}
			for (u32 row = 0; row < 2; ++row) {
				for (u32 col = 0; col < 2; ++col) {
					w.pod(c.m_atv_active[row][col]);
				}
			}
			for (u8 value : c.m_last_sector_header) {
				w.pod(value);
			}
			for (u8 value : c.m_last_sector_subheader) {
				w.pod(value);
			}
			w.pod(static_cast<u8>(c.m_have_sector_header ? 1 : 0));
			w.pod(c.m_last_sector_lba);
		}

		static bool readCdrom(StateReader &r, CdromSnapshot &s, std::string &error) {
			s.reg_status = r.pod<u8>();
			s.stat_code = r.pod<u8>();
			s.mode = r.pod<u8>();
			s.seek_sector = r.pod<u32>();
			s.read_sector = r.pod<u32>();
			if (!readByteDeque(r, s.param_fifo, 64, error, "CD-ROM parameter FIFO")) {
				return false;
			}
			const u32 irqCount = r.pod<u32>();
			if (!r.ok() || irqCount > 64) {
				error = "save-state CD-ROM IRQ FIFO size mismatch";
				return false;
			}
			for (u32 i = 0; i < irqCount; ++i) {
				s.irq_fifo.push_back(r.pod<u8>());
			}
			if (!readByteDeque(r, s.resp_fifo, 256, error, "CD-ROM response FIFO")) {
				return false;
			}
			const u32 pendingCount = r.pod<u32>();
			if (!r.ok() || pendingCount > 64) {
				error = "save-state CD-ROM pending responses size mismatch";
				return false;
			}
			s.pending_resp_data.clear();
			for (u32 i = 0; i < pendingCount; ++i) {
				std::vector<u8> response;
				if (!readVector(r, response, 256, error, "CD-ROM pending response")) {
					return false;
				}
				s.pending_resp_data.push_back(std::move(response));
			}
			s.reg_int_enable = r.pod<u8>();
			s.command_irq_delay_steps = r.pod<u32>();
			s.steps_until_read_sect = r.pod<u32>();
			s.seek_pending = r.pod<u8>();
			s.steps_until_seek_done = r.pod<u32>();
			s.read_toc_pending = r.pod<u8>();
			s.steps_until_read_toc_done = r.pod<u32>();
			if (!readVector(r, s.read_buf, 4096, error, "CD-ROM read buffer")) {
				return false;
			}
			if (!readVector(r, s.data_buf, 4096, error, "CD-ROM data buffer")) {
				return false;
			}
			s.data_buffer_index = r.pod<u32>();
			s.muted = r.pod<u8>();
			s.adpcm_muted = r.pod<u8>();
			s.xa_filter_file = r.pod<u8>();
			s.xa_filter_channel = r.pod<u8>();
			s.xa_current_file = r.pod<u8>();
			s.xa_current_channel = r.pod<u8>();
			s.xa_current_set = r.pod<u8>();
			s.xa_hist_l1 = r.pod<s16>();
			s.xa_hist_l2 = r.pod<s16>();
			s.xa_hist_r1 = r.pod<s16>();
			s.xa_hist_r2 = r.pod<s16>();
			s.xa_prev_l = r.pod<s16>();
			s.xa_prev_r = r.pod<s16>();
			s.xa_phase = r.pod<u32>();
			s.xa_source_rate = r.pod<u32>();
			for (u32 row = 0; row < 2; ++row) {
				for (u32 col = 0; col < 2; ++col) {
					s.atv_pending[row][col] = r.pod<u8>();
				}
			}
			for (u32 row = 0; row < 2; ++row) {
				for (u32 col = 0; col < 2; ++col) {
					s.atv_active[row][col] = r.pod<u8>();
				}
			}
			for (u8 &value : s.last_sector_header) {
				value = r.pod<u8>();
			}
			for (u8 &value : s.last_sector_subheader) {
				value = r.pod<u8>();
			}
			s.have_sector_header = r.pod<u8>();
			s.last_sector_lba = r.pod<u32>();
			if (!r.ok() || s.seek_pending > 1 || s.read_toc_pending > 1 || s.muted > 1 || s.adpcm_muted > 1 || s.xa_current_set > 1 || s.have_sector_header > 1) {
				error = "corrupt save-state CD-ROM flags";
				return false;
			}
			for (u8 irq : s.irq_fifo) {
				if (irq > static_cast<u8>(io::ErrorInt5)) {
					error = "corrupt save-state CD-ROM interrupt FIFO";
					return false;
				}
			}
			return true;
		}

		static void commitCdrom(io::CdromDrive &c, const CdromSnapshot &s) {
			c.m_reg_status.byte = s.reg_status;
			c.m_stat_code.byte = s.stat_code;
			c.m_mode.byte = s.mode;
			c.m_seek_sector = s.seek_sector;
			c.m_read_sector = s.read_sector;
			c.m_param_fifo = s.param_fifo;
			c.m_irq_fifo.clear();
			for (u8 entry : s.irq_fifo) {
				c.m_irq_fifo.push_back(static_cast<io::CdromResponseType>(entry));
			}
			c.m_resp_fifo = s.resp_fifo;
			c.m_pending_resp_data.clear();
			for (const auto &response : s.pending_resp_data) {
				c.m_pending_resp_data.push_back(response);
			}
			c.m_reg_int_enable = s.reg_int_enable;
			c.m_command_irq_delay_steps = s.command_irq_delay_steps;
			c.m_steps_until_read_sect = s.steps_until_read_sect;
			c.m_seek_pending = s.seek_pending != 0;
			c.m_steps_until_seek_done = s.steps_until_seek_done;
			c.m_read_toc_pending = s.read_toc_pending != 0;
			c.m_steps_until_read_toc_done = s.steps_until_read_toc_done;
			c.m_read_buf = s.read_buf;
			c.m_data_buf = s.data_buf;
			c.m_data_buffer_index = s.data_buffer_index;
			c.m_muted = s.muted != 0;
			c.m_adpcm_muted = s.adpcm_muted != 0;
			c.m_xa_filter_file = s.xa_filter_file;
			c.m_xa_filter_channel = s.xa_filter_channel;
			c.m_xa_current_file = s.xa_current_file;
			c.m_xa_current_channel = s.xa_current_channel;
			c.m_xa_current_set = s.xa_current_set != 0;
			c.m_xa_hist_l1 = s.xa_hist_l1;
			c.m_xa_hist_l2 = s.xa_hist_l2;
			c.m_xa_hist_r1 = s.xa_hist_r1;
			c.m_xa_hist_r2 = s.xa_hist_r2;
			c.m_xa_prev_l = s.xa_prev_l;
			c.m_xa_prev_r = s.xa_prev_r;
			c.m_xa_phase = s.xa_phase;
			c.m_xa_source_rate = s.xa_source_rate;
			for (u32 row = 0; row < 2; ++row) {
				for (u32 col = 0; col < 2; ++col) {
					c.m_atv_pending[row][col] = s.atv_pending[row][col];
				}
			}
			for (u32 row = 0; row < 2; ++row) {
				for (u32 col = 0; col < 2; ++col) {
					c.m_atv_active[row][col] = s.atv_active[row][col];
				}
			}
			std::copy(std::begin(s.last_sector_header), std::end(s.last_sector_header), std::begin(c.m_last_sector_header));
			std::copy(std::begin(s.last_sector_subheader), std::end(s.last_sector_subheader), std::begin(c.m_last_sector_subheader));
			c.m_have_sector_header = s.have_sector_header != 0;
			c.m_last_sector_lba = s.last_sector_lba;
		}

		static void writeTimers(StateWriter &w, const io::Timers &t) {
			for (u32 value : t.m_timer_value) {
				w.pod(value);
			}
			for (u32 i = 0; i < 3; ++i) {
				w.pod(t.m_timer_mode[i].word);
				w.pod(t.m_timer_target[i]);
				w.pod(static_cast<u8>(t.m_timer_irq_occured[i] ? 1 : 0));
				w.pod(static_cast<u8>(t.m_timer_paused[i] ? 1 : 0));
			}
		}

		static void readTimers(StateReader &r, TimersSnapshot &s) {
			for (u32 &value : s.timer_value) {
				value = r.pod<u32>();
			}
			for (u32 i = 0; i < 3; ++i) {
				s.timer_mode[i] = r.pod<u16>();
				s.timer_target[i] = r.pod<u16>();
				s.timer_irq_occured[i] = r.pod<u8>();
				s.timer_paused[i] = r.pod<u8>();
			}
		}

		static void commitTimers(io::Timers &t, const TimersSnapshot &s) {
			for (u32 i = 0; i < 3; ++i) {
				t.m_timer_value[i] = s.timer_value[i];
				t.m_timer_mode[i].word = s.timer_mode[i];
				t.m_timer_target[i] = s.timer_target[i];
				t.m_timer_irq_occured[i] = s.timer_irq_occured[i] != 0;
				t.m_timer_paused[i] = s.timer_paused[i] != 0;
			}
		}

		static void writeDma(StateWriter &w, const memory::Dma &d) {
			w.pod(d.m_reg_control);
			w.pod(d.m_reg_interrupt.word);
			w.pod(static_cast<u8>(d.m_irq_pending ? 1 : 0));
			for (const auto &channel : d.m_channels) {
				w.pod(channel.m_channel_control.word);
				w.pod(channel.m_block_control.word);
				w.pod(channel.m_base_addr);
			}
		}

		static void readDma(StateReader &r, DmaSnapshot &s) {
			s.reg_control = r.pod<u32>();
			s.reg_interrupt = r.pod<u32>();
			s.irq_pending = r.pod<u8>();
			for (auto &channel : s.channels) {
				channel.control = r.pod<u32>();
				channel.block = r.pod<u32>();
				channel.base_addr = r.pod<u32>();
			}
		}

		static void commitDma(memory::Dma &d, const DmaSnapshot &s) {
			d.m_reg_control = s.reg_control;
			d.m_reg_interrupt.word = s.reg_interrupt;
			d.m_irq_pending = s.irq_pending != 0;
			for (u32 i = 0; i < d.m_channels.size(); ++i) {
				d.m_channels[i].m_channel_control.word = s.channels[i].control;
				d.m_channels[i].m_block_control.word = s.channels[i].block;
				d.m_channels[i].m_base_addr = s.channels[i].base_addr;
			}
			d.m_linkedListVisited.reset();
		}

		static void save(const PsxMachine &m, std::vector<u8> &out, std::string &error) {
			std::vector<u8> payload;
			payload.reserve(5 * 1024 * 1024);
			StateWriter w(payload);

			w.pod(m.audioFramesGenerated_);
			w.pod(static_cast<u8>(m.discMounted_ ? 1 : 0));
			w.pod(m.musicVolume_);
			w.pod(m.sfxVolume_);
			w.pod(static_cast<u8>(m.bassBoost_ ? 1 : 0));
			w.pod(static_cast<u8>(m.highQualityAudio_ ? 1 : 0));
			w.pod(static_cast<u8>(m.useJit_ ? 1 : 0));

			writeCpu(w, m.cpu_);
			w.pod(m.interrupts_.m_istat.word);
			w.pod(m.interrupts_.m_imask.word);
			w.pod(static_cast<u32>(m.ram_.m_data->size()));
			w.raw(m.ram_.m_data->data(), m.ram_.m_data->size());
			w.pod(static_cast<u32>(m.scratchpad_.m_data->size()));
			w.raw(m.scratchpad_.m_data->data(), m.scratchpad_.m_data->size());
			w.pod(static_cast<u32>(m.expansion_.m_data->size()));
			w.raw(m.expansion_.m_data->data(), m.expansion_.m_data->size());
			writeGpu(w, m.gpu_);
			writeMdec(w, m.mdec_);
			writeSpu(w, m.spu_);
			writeJoypad(w, m.joypad_);
			writeCdrom(w, m.cdrom_);
			writeTimers(w, m.timers_);
			writeDma(w, m.dma_);

			out.clear();
			out.reserve(kPsxStateHeaderSize + payload.size());
			out.insert(out.end(), kPsxStateMagic, kPsxStateMagic + sizeof(kPsxStateMagic));
			StateWriter header(out);
			header.pod(kPsxStateVersion);
			header.pod(static_cast<u32>(payload.size()));
			header.pod(crc32(payload.data(), payload.size()));
			char sha[64] {};
			std::memcpy(sha, m.discSha256_.data(), std::min<size_t>(m.discSha256_.size(), 64));
			header.raw(sha, sizeof(sha));
			header.raw(payload.data(), payload.size());
			error.clear();
		}

		static bool load(PsxMachine &m, const u8* data, size_t size, std::string &error) {
			if (!data || size < kPsxStateHeaderSize) {
				error = "save state is truncated";
				return false;
			}
			StateReader header(data, size);
			char magic[8] {};
			if (!header.raw(magic, sizeof(magic)) || std::memcmp(magic, kPsxStateMagic, sizeof(magic)) != 0) {
				error = "not a Retro Recomp PlayStation save state";
				return false;
			}
			const u32 version = header.pod<u32>();
			const u32 payloadSize = header.pod<u32>();
			const u32 payloadCrc = header.pod<u32>();
			char sha[64] {};
			header.raw(sha, sizeof(sha));
			if (!header.ok()) {
				error = "save state is truncated";
				return false;
			}
			if (version != kPsxStateVersion) {
				error = "unsupported save-state version " + std::to_string(version);
				return false;
			}
			if (payloadSize != size - kPsxStateHeaderSize) {
				error = "save-state payload size mismatch";
				return false;
			}
			char currentSha[64] {};
			std::memcpy(currentSha, m.discSha256_.data(), std::min<size_t>(m.discSha256_.size(), 64));
			if (std::memcmp(sha, currentSha, sizeof(sha)) != 0) {
				error = "save state belongs to a different PlayStation disc";
				return false;
			}
			const u8* payload = data + kPsxStateHeaderSize;
			if (crc32(payload, payloadSize) != payloadCrc) {
				error = "save-state checksum mismatch";
				return false;
			}

			MachineSnapshot snap;
			StateReader r(payload, payloadSize);
			snap.audio_frames_generated = r.pod<u64>();
			snap.disc_mounted = r.pod<u8>();
			snap.music_volume = r.pod<int>();
			snap.sfx_volume = r.pod<int>();
			snap.bass_boost = r.pod<u8>();
			snap.high_quality_audio = r.pod<u8>();
			snap.use_jit = r.pod<u8>();
			snap.cpu = readCpu(r);
			snap.interrupts.istat = r.pod<u16>();
			snap.interrupts.imask = r.pod<u16>();
			const u32 ramCount = r.pod<u32>();
			if (!r.ok() || ramCount != kRamSize) {
				error = "save-state RAM size mismatch";
				return false;
			}
			snap.ram.resize(ramCount);
			r.raw(snap.ram.data(), snap.ram.size());
			const u32 scratchCount = r.pod<u32>();
			if (!r.ok() || scratchCount != kScratchpadSize) {
				error = "save-state scratchpad size mismatch";
				return false;
			}
			snap.scratchpad.resize(scratchCount);
			r.raw(snap.scratchpad.data(), snap.scratchpad.size());
			const u32 expansionCount = r.pod<u32>();
			if (!r.ok() || expansionCount != kExpansionSize) {
				error = "save-state expansion memory size mismatch";
				return false;
			}
			snap.expansion.resize(expansionCount);
			r.raw(snap.expansion.data(), snap.expansion.size());
			if (!readGpu(r, snap.gpu, error) || !readMdec(r, snap.mdec, error) || !readSpu(r, snap.spu, error) || !readJoypad(r, snap.joypad, error) || !readCdrom(r, snap.cdrom, error)) {
				return false;
			}
			readTimers(r, snap.timers);
			readDma(r, snap.dma);
			if (!r.ok() || r.remaining() != 0) {
				error = "corrupt or truncated save-state payload";
				return false;
			}
			if (snap.disc_mounted > 1 || snap.bass_boost > 1 || snap.high_quality_audio > 1 || snap.use_jit > 1) {
				error = "corrupt save-state machine flags";
				return false;
			}
			if ((snap.disc_mounted != 0) != m.discMounted_) {
				error = "save-state disc presence mismatch";
				return false;
			}
			if (snap.timers.timer_irq_occured[0] > 1 || snap.timers.timer_irq_occured[1] > 1 || snap.timers.timer_irq_occured[2] > 1
			    || snap.timers.timer_paused[0] > 1 || snap.timers.timer_paused[1] > 1 || snap.timers.timer_paused[2] > 1 || snap.dma.irq_pending > 1) {
				error = "corrupt save-state peripheral flags";
				return false;
			}
			for (u32 i = 0; i < 2; ++i) {
				if (snap.joypad.controllers[i].read_idx > 4 || snap.joypad.cards[i].step > 140) {
					error = "corrupt save-state controller/memory-card state";
					return false;
				}
			}
			if (snap.cpu.slot_cur_reg > 31 || snap.cpu.slot_next_reg > 31 || snap.cpu.branch_taken > 1 || snap.cpu.branch_taken_saved > 1
			    || snap.cpu.in_branch_delay_slot > 1 || snap.cpu.in_branch_delay_slot_saved > 1 || snap.cpu.gte.sf > 1 || snap.cpu.gte.lm > 1) {
				error = "corrupt save-state CPU state";
				return false;
			}

			// Commit only after the complete payload validated.
			m.audioFramesGenerated_ = snap.audio_frames_generated;
			m.discMounted_ = snap.disc_mounted != 0;
			m.musicVolume_ = snap.music_volume;
			m.sfxVolume_ = snap.sfx_volume;
			m.bassBoost_ = snap.bass_boost != 0;
			m.highQualityAudio_ = snap.high_quality_audio != 0;
			m.useJit_ = snap.use_jit != 0;
			commitCpu(m.cpu_, snap.cpu);
			m.interrupts_.m_istat.word = snap.interrupts.istat;
			m.interrupts_.m_imask.word = snap.interrupts.imask;
			std::memcpy(m.ram_.m_data->data(), snap.ram.data(), kRamSize);
			m.ram_.writeEpochs_.fill(0);
			std::memcpy(m.scratchpad_.m_data->data(), snap.scratchpad.data(), kScratchpadSize);
			std::memcpy(m.expansion_.m_data->data(), snap.expansion.data(), kExpansionSize);
			commitGpu(m.gpu_, snap.gpu);
			commitMdec(m.mdec_, snap.mdec);
			commitSpu(m.spu_, snap.spu);
			commitJoypad(m.joypad_, snap.joypad);
			commitCdrom(m.cdrom_, snap.cdrom);
			commitTimers(m.timers_, snap.timers);
			commitDma(m.dma_, snap.dma);
			// Cached native blocks may have been compiled from pre-load RAM.
			m.jit_.reset();
			m.audioMixer_.reset();
			error.clear();
			return true;
		}
	};

	bool PsxMachine::saveStateToMemory(std::vector<u8> &out, std::string &error) const {
		PsxStateIo::save(*this, out, error);
		return error.empty();
	}

	bool PsxMachine::loadStateFromMemory(const u8* data, size_t size, std::string &error) {
		return PsxStateIo::load(*this, data, size, error);
	}

	bool PsxMachine::saveStateToFile(const std::string &path, std::string &error) const {
		std::vector<u8> bytes;
		if (!saveStateToMemory(bytes, error)) {
			return false;
		}
		const std::string parent = stateParentDirectory(path);
		if (!parent.empty()) {
			std::error_code ec;
			std::filesystem::create_directories(toWide(parent), ec);
		}
		const std::string temp = path + ".tmp";
		std::ofstream out(toWide(temp), std::ios::binary | std::ios::trunc);
		if (!out) {
			error = "cannot create save state: " + path;
			return false;
		}
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		out.flush();
		const bool ok = static_cast<bool>(out);
		out.close();
		if (!ok) {
			std::error_code ec;
			std::filesystem::remove(toWide(temp), ec);
			error = "failed to write save state: " + path;
			return false;
		}
		if (!MoveFileExW(toWide(temp).c_str(), toWide(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
			std::error_code ec;
			std::filesystem::remove(toWide(temp), ec);
			error = "cannot replace save state: " + path;
			return false;
		}
		error.clear();
		return true;
	}

	bool PsxMachine::loadStateFromFile(const std::string &path, std::string &error) {
		std::ifstream in(toWide(path), std::ios::binary | std::ios::ate);
		if (!in) {
			error = "cannot open save state: " + path;
			return false;
		}
		const auto fileSize = in.tellg();
		if (fileSize <= 0 || static_cast<u64>(fileSize) > kPsxStateLimit) {
			error = "save state is empty or too large: " + path;
			return false;
		}
		std::vector<u8> bytes(static_cast<size_t>(fileSize));
		in.seekg(0);
		in.read(reinterpret_cast<char*>(bytes.data()), fileSize);
		if (!in) {
			error = "failed to read save state: " + path;
			return false;
		}
		return loadStateFromMemory(bytes.data(), bytes.size(), error);
	}

} // namespace RetroRecomp::psx
