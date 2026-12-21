#include "core/psx/hardware/io/cdrom_drive.h"

#include "core/psx/cpu/interrupt.h"
#include "core/psx/hardware/spu/spu.h"
#include "core/psx/util/log.h"
#include "core/psx/disc.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <utility>

namespace RetroRecomp::psx::io {

	void CdromDrive::insert_disk_file(const fs::path &file_path) {
		std::string path = file_path.string();
		auto ext = file_path.extension().string();
		for (char &c : ext) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		if (ext != ".cue") {
			std::string cuePath;
			if (RetroRecomp::psx::resolvePsxCuePathForFile(path, cuePath)) {
				path = cuePath;
				ext = ".cue";
			}
		}
		if (ext == ".cue") {
			m_disk.init_from_cue(path);
		} else {
			m_disk.init_from_bin(path);
		}
		m_stat_code.shell_open = false;
	}

	void CdromDrive::insert_disk_memory(const u8* data, size_t size) {
		m_disk.init_from_memory(data, size);
		m_stat_code.shell_open = false;
	}

	void CdromDrive::insert_disk_memory_tracks(const u8* data, size_t size, const std::vector<CdromMemoryTrack> &tracks) {
		m_disk.init_from_memory_tracks(data, size, tracks);
		m_stat_code.shell_open = false;
	}

	void CdromDrive::init(cpu::Interrupts* interrupts) {
		m_interrupts = interrupts;
	}

	void CdromDrive::reset() {
		m_reg_status = CdromStatusRegister {};
		m_stat_code = CdromStatusCode {};
		m_stat_code.shell_open = m_disk.is_empty();
		m_mode.reset();
		m_seek_sector = 0;
		m_read_sector = 0;
		m_param_fifo.clear();
		m_irq_fifo.clear();
		m_resp_fifo.clear();
		m_pending_resp_data.clear();
		m_reg_int_enable = 0;
		m_command_irq_delay_steps = 0;
		m_steps_until_read_sect = READ_SECTOR_DELAY_STEPS;
		m_seek_pending = false;
		m_steps_until_seek_done = 0;
		m_read_toc_pending = false;
		m_steps_until_read_toc_done = 0;
		m_read_buf.clear();
		m_data_buf.clear();
		m_data_buffer_index = 0;
		m_muted = false;
		m_adpcm_muted = false;
		m_xa_filter_file = 0;
		m_xa_filter_channel = 0;
		m_xa_current_file = 0;
		m_xa_current_channel = 0;
		m_xa_current_set = false;
		m_xa_hist_l1 = m_xa_hist_l2 = m_xa_hist_r1 = m_xa_hist_r2 = 0;
		m_xa_prev_l = m_xa_prev_r = 0;
		m_xa_phase = 0;
		m_xa_source_rate = 0;
		m_atv_pending[0][0] = 0x80;
		m_atv_pending[0][1] = 0x00;
		m_atv_pending[1][0] = 0x00;
		m_atv_pending[1][1] = 0x80;
		std::memcpy(m_atv_active, m_atv_pending, sizeof(m_atv_active));
		std::memset(m_last_sector_header, 0, sizeof(m_last_sector_header));
		std::memset(m_last_sector_subheader, 0, sizeof(m_last_sector_subheader));
		m_have_sector_header = false;
		m_last_sector_lba = 0;
		if (m_spu) {
			m_spu->clearCdAudioInput();
		}
	}

	u32 CdromDrive::readSectorDelaySteps() const {
		// cdrom_.step() runs once per 300 system cycles; 33,868,800 Hz / 75
		// sectors/s = 451,584 cycles (1505 steps), double speed halves it.
		return m_mode.speed ? 753u : 1505u;
	}

	void CdromDrive::resetAudioDecoder() {
		m_xa_current_file = 0;
		m_xa_current_channel = 0;
		m_xa_current_set = false;
		m_xa_hist_l1 = m_xa_hist_l2 = m_xa_hist_r1 = m_xa_hist_r2 = 0;
		m_xa_prev_l = m_xa_prev_r = 0;
		m_xa_phase = 0;
		m_xa_source_rate = 0;
		if (m_spu) {
			m_spu->clearCdAudioInput();
		}
	}

	void CdromDrive::emitCdAudioFrame(s16 left, s16 right) {
		if (!m_spu || m_muted) {
			return;
		}
		// The CD-ROM controller's ATV0..3 matrix routes left/right into the
		// two SPU CD inputs with 0x80 as unity gain.
		const s32 outL = (static_cast<s32>(left) * m_atv_active[0][0]
		                  + static_cast<s32>(right) * m_atv_active[1][0])
			>> 7;
		const s32 outR = (static_cast<s32>(left) * m_atv_active[0][1]
		                  + static_cast<s32>(right) * m_atv_active[1][1])
			>> 7;
		m_spu->pushCdAudioFrame(
			static_cast<s16>(std::clamp<s32>(outL, -32768, 32767)),
			static_cast<s16>(std::clamp<s32>(outR, -32768, 32767))
		);
	}

	void CdromDrive::emitResampledXaFrame(s16 left, s16 right, u32 source_rate, bool audible) {
		if (m_xa_source_rate != source_rate) {
			m_xa_source_rate = source_rate;
			m_xa_phase = 0;
			m_xa_prev_l = 0;
			m_xa_prev_r = 0;
		}
		constexpr s32 kOutputRate = 44100;
		while (m_xa_phase < static_cast<u32>(kOutputRate)) {
			const s64 t = m_xa_phase;
			const s32 outL = static_cast<s32>(m_xa_prev_l + ((static_cast<s64>(left) - m_xa_prev_l) * t) / kOutputRate);
			const s32 outR = static_cast<s32>(m_xa_prev_r + ((static_cast<s64>(right) - m_xa_prev_r) * t) / kOutputRate);
			if (audible) {
				emitCdAudioFrame(static_cast<s16>(std::clamp<s32>(outL, -32768, 32767)), static_cast<s16>(std::clamp<s32>(outR, -32768, 32767)));
			}
			m_xa_phase += source_rate;
		}
		m_xa_phase -= static_cast<u32>(kOutputRate);
		m_xa_prev_l = left;
		m_xa_prev_r = right;
	}

	namespace {
		constexpr s32 kXaPredictorPos[4] = { 0, 60, 115, 98 };
		constexpr s32 kXaPredictorNeg[4] = { 0, 0, -52, -55 };

		void decodeXaAdpcmBlock(const u8* chunk, u32 block, u32 nibble, s16* out, s16 &hist1, s16 &hist2) {
			const u8 header = chunk[4 + block * 2 + nibble];
			const s32 field = header & 0x0F;
			// XA stores the complement of the right-shift amount; fields 13..15
			// are reserved and treated as the quietest valid shift here.
			const s32 shift = std::clamp<s32>(12 - field, 0, 12);
			const s32 filter = (header >> 4) & 0x03;
			const s32 f0 = kXaPredictorPos[filter];
			const s32 f1 = kXaPredictorNeg[filter];
			s32 h1 = hist1;
			s32 h2 = hist2;
			for (u32 j = 0; j < 28; ++j) {
				const u8 byte = chunk[16 + block + j * 4];
				const u8 value = (nibble == 0) ? static_cast<u8>(byte & 0x0F) : static_cast<u8>(byte >> 4);
				s32 sample = (value & 8) ? static_cast<s32>(value) - 16 : static_cast<s32>(value);
				sample = (sample * (1 << shift)) + ((h1 * f0 + h2 * f1 + 32) >> 6);
				sample = std::clamp(sample, -32768, 32767);
				out[j] = static_cast<s16>(sample);
				h2 = h1;
				h1 = sample;
			}
			hist1 = static_cast<s16>(h1);
			hist2 = static_cast<s16>(h2);
		}
	} // namespace

	void CdromDrive::processXaAdpcmSector(const u8* raw_sector) {
		const u8 file = raw_sector[16];
		const u8 channel = raw_sector[17];
		const u8 submode = raw_sector[18];
		const u8 coding = raw_sector[19];

		if (m_mode.xa_filter && (file != m_xa_filter_file || channel != m_xa_filter_channel)) {
			return;
		}
		if (!m_xa_current_set) {
			if (channel == 0xFF && (!m_mode.xa_filter || m_xa_filter_channel != 0xFF)) {
				return;
			}
			m_xa_current_file = file;
			m_xa_current_channel = channel;
			m_xa_current_set = true;
		} else if (file != m_xa_current_file || channel != m_xa_current_channel) {
			return;
		}

		const bool stereo = (coding & 0x03) == 0x01;
		const bool half_rate = (coding & 0x04) != 0;
		const bool eight_bit = (coding & 0x30) != 0;
		const u32 source_rate = half_rate ? 18900u : 37800u;
		const bool audible = !m_muted && !m_adpcm_muted && m_spu != nullptr;
		const u8* data = raw_sector + 24;

		if (!eight_bit) {
			s16 left[112] = {};
			s16 right[112] = {};
			s16 mono[224] = {};
			for (u32 chunk_index = 0; chunk_index < 18; ++chunk_index) {
				const u8* chunk = data + chunk_index * 128;
				if (stereo) {
					for (u32 block = 0; block < 4; ++block) {
						decodeXaAdpcmBlock(chunk, block, 0, left + block * 28, m_xa_hist_l1, m_xa_hist_l2);
						decodeXaAdpcmBlock(chunk, block, 1, right + block * 28, m_xa_hist_r1, m_xa_hist_r2);
					}
					for (u32 i = 0; i < 112; ++i) {
						emitResampledXaFrame(left[i], right[i], source_rate, audible);
					}
				} else {
					u32 out = 0;
					for (u32 block = 0; block < 4; ++block) {
						decodeXaAdpcmBlock(chunk, block, 0, mono + out, m_xa_hist_l1, m_xa_hist_l2);
						out += 28;
						decodeXaAdpcmBlock(chunk, block, 1, mono + out, m_xa_hist_l1, m_xa_hist_l2);
						out += 28;
					}
					for (u32 i = 0; i < 224; ++i) {
						emitResampledXaFrame(mono[i], mono[i], source_rate, audible);
					}
				}
			}
		}

		if ((submode & 0x80) != 0) {
			m_xa_current_file = 0;
			m_xa_current_channel = 0;
			m_xa_current_set = false;
		}
	}

	void CdromDrive::processCddaSector(const u8* raw_sector) {
		if (m_muted) {
			return;
		}
		// Raw CD-DA sectors are 2352 bytes of big-endian signed 16-bit stereo.
		// In double-speed Play only half the frames are sent to the SPU.
		const u32 frames = m_mode.speed ? 294u : 588u;
		const u32 stride = m_mode.speed ? 8u : 4u;
		const u8* p = raw_sector;
		for (u32 i = 0; i < frames; ++i, p += stride) {
			const s16 left = static_cast<s16>((static_cast<u16>(p[0]) << 8) | p[1]);
			const s16 right = static_cast<s16>((static_cast<u16>(p[2]) << 8) | p[3]);
			emitCdAudioFrame(left, right);
		}
	}

	void CdromDrive::step() {
		m_reg_status.transmit_busy = false;

		if (m_command_irq_delay_steps > 0) {
			--m_command_irq_delay_steps;
		}
		if (m_command_irq_delay_steps == 0 && !m_irq_fifo.empty()) {
			auto irq_triggered = m_irq_fifo.front() & 0b111;
			auto irq_mask = m_reg_int_enable & 0b111;

			if (irq_triggered & irq_mask) {
				m_interrupts->trigger(cpu::IrqType::CDROM);
			}
		}

		constexpr std::array<u8, 12> SYNC_MAGIC = { { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
			                                          0xff, 0xff, 0x00 } };

		if (m_seek_pending) {
			if (--m_steps_until_seek_done == 0) {
				m_seek_pending = false;
				m_stat_code.seeking = 0;
				m_read_sector = m_seek_sector;
				push_response_stat(SecondInt2);
			}
		}

		if (m_read_toc_pending) {
			if (--m_steps_until_read_toc_done == 0) {
				m_read_toc_pending = false;
				push_response_stat(SecondInt2);
			}
		}

		if (m_stat_code.reading || m_stat_code.playing) {
			if (--m_steps_until_read_sect == 0) {
				m_steps_until_read_sect = readSectorDelaySteps();

				CdromTrack::DataType sector_type;
				const auto pos_to_read = CdromPosition::from_lba(m_read_sector);
				const auto* current_track = m_disk.get_track_by_pos(pos_to_read);
				m_read_buf = m_disk.read(pos_to_read, sector_type);
				m_last_sector_lba = m_read_sector;
				m_read_sector++;

				if (sector_type == CdromTrack::DataType::Invalid) {
					if (m_stat_code.playing) {
						m_stat_code.set_state(CdromReadState::Stopped);
						m_stat_code.spindle_motor_on = false;
						resetAudioDecoder();
						push_response_stat(DataEndInt4);
					} else if (m_stat_code.reading) {
						push_response_stat(DataEndInt4);
					}
					return;
				}

				const auto sector_has_data = (sector_type == CdromTrack::DataType::Data);
				const auto sector_has_audio = (sector_type == CdromTrack::DataType::Audio);

				auto sync_match = m_read_buf.size() >= 12
					&& std::equal(SYNC_MAGIC.begin(), SYNC_MAGIC.end(), m_read_buf.begin());

				bool xa_sector_handled = false;
				if (sector_has_data && m_read_buf.size() >= 24) {
					std::memcpy(m_last_sector_header, m_read_buf.data() + 12, 4);
					std::memcpy(m_last_sector_subheader, m_read_buf.data() + 16, 4);
					m_have_sector_header = true;

					const u8 sector_mode = m_read_buf[15];
					const u8 submode = m_read_buf[18];
					const bool is_xa_audio = (sector_mode == 2) && ((submode & 0x44) == 0x44);
					if (is_xa_audio && m_stat_code.reading && m_mode.xa_adpcm) {
						// XA-ADPCM audio sectors are consumed by the CD-ROM
						// decoder and never generate INT1 data-ready responses.
						processXaAdpcmSector(m_read_buf.data());
						xa_sector_handled = true;
					}
				}

				if (m_stat_code.playing && sector_has_audio) { // Reading audio
					if (sync_match) {
						LOG_ERROR_CDROM("Sync data found in Audio sector");
					}
					processCddaSector(m_read_buf.data());
				} else if (m_stat_code.reading && sector_has_data && !xa_sector_handled) { // Reading data
					if (!sync_match) {
						LOG_ERROR_CDROM("Sync data mismach in Data sector");
					}

					// ack more data
					push_response(SecondInt1, m_stat_code.byte);
				}

				if (m_stat_code.playing) {
					const bool end_of_track = current_track
						&& m_read_sector >= current_track->start.to_lba() + current_track->frame_count;
					const bool end_of_disc = m_read_sector >= m_disk.size().to_lba();
					if ((end_of_track && m_mode.auto_pause) || end_of_disc) {
						m_stat_code.set_state(CdromReadState::Stopped);
						if (end_of_disc) {
							m_stat_code.spindle_motor_on = false;
						}
						// Leave already-decoded frames queued so the final
						// sector plays out instead of being cut off.
						push_response_stat(DataEndInt4);
					}
				}
			}
		}
	}

	u8 CdromDrive::read_reg(address addr_rebased) {
		const u8 reg = static_cast<u8>(addr_rebased);
		const u8 reg_index = m_reg_status.index;

		u8 val = 0;

		if (reg == 0) { // Status Register
			val = m_reg_status.byte;
		} else if (reg == 1) { // Response FIFO
			if (!m_resp_fifo.empty()) {
				val = m_resp_fifo.front();
				m_resp_fifo.pop_front();

				if (m_resp_fifo.empty()) {
					m_reg_status.response_fifo_not_empty = false;
				}
			}
		} else if (reg == 2) { // Data FIFO
			val = read_byte();
		} else if (reg == 3 && (reg_index == 0 || reg_index == 2)) { // Interrupt Enable Register
			val = m_reg_int_enable;
		} else if (reg == 3 && (reg_index == 1 || reg_index == 3)) { // Interrupt Flag Register
			val = 0b11100000; // these bits are always set

			if (!m_irq_fifo.empty()) {
				val |= m_irq_fifo.front() & 0b111;
			}
		} else {
			LOG_ERROR_CDROM("Unknown combination, CDREG{}.{}", reg, reg_index);
		}

		LOG_TRACE_CDROM("CDROM read {} (CDREG{}.{}) val: 0x{:02X} ({:#010b})", get_reg_name(reg, reg_index, true), reg, reg_index, val, val);

		return val;
	}

	bool CdromDrive::is_data_buf_empty() {
		if (m_data_buf.empty()) {
			return true;
		}

		const auto sector_size = m_mode.sector_size();
		if (m_data_buffer_index >= sector_size) {
			return true;
		}

		return false;
	}

	void CdromDrive::write_reg(address addr_rebased, u8 val) {
		const u8 reg = static_cast<u8>(addr_rebased);
		const u8 reg_index = m_reg_status.index;

		if (reg == 0) { // Index Register
			m_reg_status.index = val & 0b11;
			return; // Don't log in this case
		} else if (reg == 1 && reg_index == 0) { // Command Register
			execute_command(val);
		} else if (reg == 1 && reg_index == 1) { // Sound Map Data Out
		} else if (reg == 1 && reg_index == 2) { // Sound Map Coding Info
		} else if (reg == 1 && reg_index == 3) { // ATV2: Right-CD-Out to Right-SPU-Input
			m_atv_pending[1][1] = val;
		} else if (reg == 2 && reg_index == 0) { // Parameter FIFO
			Ensures(m_param_fifo.size() < MAX_FIFO_SIZE);

			m_param_fifo.push_back(val);
			m_reg_status.param_fifo_empty = false;
			m_reg_status.param_fifo_write_ready = (m_param_fifo.size() < MAX_FIFO_SIZE);
		} else if (reg == 2 && reg_index == 1) { // Interrupt Enable Register
			m_reg_int_enable = val;
		} else if (reg == 2 && reg_index == 2) { // ATV0: Left-CD-Out to Left-SPU-Input
			m_atv_pending[0][0] = val;
		} else if (reg == 2 && reg_index == 3) { // ATV3: Right-CD-Out to Left-SPU-Input
			m_atv_pending[1][0] = val;
		} else if (reg == 3 && reg_index == 0) { // Request Register
			if (val & 0x80) { // Want data
				if (is_data_buf_empty()) { // Only update data buffer if everything from it has been read
					m_data_buf = std::move(m_read_buf);
					m_data_buffer_index = 0;
					m_reg_status.data_fifo_not_empty = true;
				}
			} else { // Clear data buffer
				m_data_buf.clear();
				m_data_buffer_index = 0;
				m_reg_status.data_fifo_not_empty = false;
			}
		} else if (reg == 3 && reg_index == 1) { // Interrupt Flag Register
			if (val & 0x40) { // Reset Parameter FIFO
				m_param_fifo.clear();
				m_reg_status.param_fifo_empty = true;
				m_reg_status.param_fifo_write_ready = true;
			}
			if (!m_irq_fifo.empty()) {
				m_irq_fifo.pop_front();
			}
			if (!m_irq_fifo.empty() && !m_pending_resp_data.empty()) {
				auto next = std::move(m_pending_resp_data.front());
				m_pending_resp_data.pop_front();
				for (auto b : next) {
					if (m_resp_fifo.size() < MAX_FIFO_SIZE) {
						m_resp_fifo.push_back(b);
						m_reg_status.response_fifo_not_empty = true;
					}
				}
			}
		} else if (reg == 3 && reg_index == 2) { // ATV1: Left-CD-Out to Right-SPU-Input
			m_atv_pending[0][1] = val;
		} else if (reg == 3 && reg_index == 3) { // ADPCTL
			m_adpcm_muted = (val & 0x01) != 0;
			if ((val & 0x20) != 0) {
				std::memcpy(m_atv_active, m_atv_pending, sizeof(m_atv_active));
			}
		} else {
			LOG_ERROR_CDROM("Unknown combination, CDREG{}.{} val: {:02X}", reg, reg_index, val);
		}

		LOG_TRACE_CDROM("CDROM write {} (CDREG{}.{}) val: 0x{:02X} ({:#010b})", get_reg_name(reg, reg_index, false), reg, reg_index, val, val);
	}

	u8 CdromDrive::read_byte() {
		if (is_data_buf_empty()) {
			LOG_WARN_CDROM("Tried to read with an empty buffer");
			return 0;
		}

		// TODO reads out of bounds
		const bool data_only = (m_mode.sector_size() == 0x800);

		u32 data_offset = data_only ? 24 : 12;

		u8 data = m_data_buf[data_offset + m_data_buffer_index];
		++m_data_buffer_index;

		if (is_data_buf_empty()) {
			m_reg_status.data_fifo_not_empty = false;
		}

		return data;
	}

	u32 CdromDrive::read_word() {
		u32 data {};
		data |= read_byte() << 0;
		data |= read_byte() << 8;
		data |= read_byte() << 16;
		data |= read_byte() << 24;
		return data;
	}

	void CdromDrive::execute_command(u8 cmd) {
		m_irq_fifo.clear();
		m_resp_fifo.clear();
		m_pending_resp_data.clear();
		m_read_toc_pending = false;

		LOG_DEBUG_CDROM("CDROM command issued: {} ({:02X})", get_cmd_name(cmd), cmd);

		if (!m_param_fifo.empty()) {
			LOG_DEBUG_CDROM("Parameters: [{:02X}]", fmt::join(m_param_fifo, ", "));
		}

		switch (cmd) {
			case 0x01: // Getstat
				push_response_stat(FirstInt3);
				break;
			case 0x02: { // Setloc
				const auto mm = util::bcd_to_dec(get_param());
				const auto ss = util::bcd_to_dec(get_param());
				const auto ff = util::bcd_to_dec(get_param());

				CdromPosition pos(mm, ss, ff);

				m_seek_sector = pos.to_lba();

				push_response_stat(FirstInt3);
				break;
			}
			case 0x03: { // Play (optional track parameter)
				u32 start_lba = m_seek_sector;
				if (!m_param_fifo.empty()) {
					const u8 track_param = get_param();
					const u32 track_count = m_disk.get_track_count();
					if (track_param >= 1 && track_param <= track_count) {
						start_lba = m_disk.get_track_start(track_param).to_lba();
					} else if (track_param > track_count && track_count > 0) {
						const auto* current_track = m_disk.get_track_by_pos(CdromPosition::from_lba(m_seek_sector));
						start_lba = current_track ? current_track->start.to_lba() : m_seek_sector;
					}
				}
				m_seek_pending = false;
				m_seek_sector = start_lba;
				m_read_sector = start_lba;
				resetAudioDecoder();
				m_steps_until_read_sect = readSectorDelaySteps();

				m_stat_code.set_state(CdromReadState::Playing);

				push_response_stat(FirstInt3);
				break;
			}
			case 0x06: // ReadN
				m_seek_pending = false;
				m_read_sector = m_seek_sector;
				resetAudioDecoder();
				m_have_sector_header = false;
				m_steps_until_read_sect = readSectorDelaySteps();

				m_stat_code.set_state(CdromReadState::Reading);

				push_response_stat(FirstInt3);
				break;
			case 0x07: // MotorOn
				m_stat_code.spindle_motor_on = true;

				push_response_stat(FirstInt3);
				push_response_stat(SecondInt2);
				break;
			case 0x08: // Stop
				m_seek_pending = false;
				resetAudioDecoder();
				m_stat_code.set_state(CdromReadState::Stopped);
				m_stat_code.spindle_motor_on = false;

				push_response_stat(FirstInt3);
				push_response_stat(SecondInt2);
				break;
			case 0x09: // Pause
				m_seek_pending = false;
				push_response_stat(FirstInt3);

				resetAudioDecoder();
				m_stat_code.set_state(CdromReadState::Stopped);

				push_response_stat(SecondInt2);
				break;
			case 0x0D: // Setfilter
				m_xa_filter_file = get_param();
				m_xa_filter_channel = get_param();
				push_response_stat(FirstInt3);
				break;
			case 0x0E: { // Setmode
				push_response_stat(FirstInt3);

				const auto param = get_param();
				m_mode.byte = param;
				if (m_stat_code.reading || m_stat_code.playing) {
					m_steps_until_read_sect = readSectorDelaySteps();
				}
				break;
			}
			case 0x0B: // Mute
				m_muted = true;

				push_response_stat(FirstInt3);
				break;
			case 0x0C: // Demute
				m_muted = false;

				push_response_stat(FirstInt3);
				break;
			case 0x0F: // Getparam
				push_response(FirstInt3, { m_stat_code.byte, m_mode.byte, 0x00, m_xa_filter_file, m_xa_filter_channel });
				break;
			case 0x10: { // GetlocL: sector header + subheader of the newest data sector
				if (!m_have_sector_header) {
					push_response(ErrorInt5, { static_cast<u8>(m_stat_code.byte | 0x01), 0x80 });
					break;
				}
				push_response(FirstInt3, { m_last_sector_header[0], m_last_sector_header[1], m_last_sector_header[2], m_last_sector_header[3], m_last_sector_subheader[0], m_last_sector_subheader[1], m_last_sector_subheader[2], m_last_sector_subheader[3] });
				break;
			}
			case 0x11: { // GetlocP: track/index and relative/absolute BCD position
				const u32 lba = m_last_sector_lba;
				const auto* track = m_disk.get_track_by_pos(CdromPosition::from_lba(lba));
				const u32 track_number = track ? track->number : 1u;
				const u32 track_start = track ? track->start.to_lba() : 150u;
				const u32 relative_lba = (lba >= track_start) ? (lba - track_start) : 0u;
				const CdromPosition abs_pos = CdromPosition::from_lba(lba);
				const CdromPosition rel_pos = CdromPosition::from_lba(relative_lba);
				push_response(FirstInt3, { util::dec_to_bcd(static_cast<u8>(track_number)), 0x01, util::dec_to_bcd(rel_pos.minutes), util::dec_to_bcd(rel_pos.seconds), util::dec_to_bcd(rel_pos.frames), util::dec_to_bcd(abs_pos.minutes), util::dec_to_bcd(abs_pos.seconds), util::dec_to_bcd(abs_pos.frames) });
				break;
			}
			case 0x13: { // GetTN
				const auto index = util::dec_to_bcd(0x01); // TODO
				const auto track_count = util::dec_to_bcd(m_disk.get_track_count());
				push_response(FirstInt3, { m_stat_code.byte, index, track_count });
				break;
			}
			case 0x14: { // GetTD
				const auto track_number = util::bcd_to_dec(get_param());

				CdromPosition disk_pos {};
				if (track_number == 0) { // Special meaning: last track (total size)
					disk_pos = m_disk.size();
				} else { // Start of a track
					disk_pos = m_disk.get_track_start(track_number);
				}

				u8 minutes = util::dec_to_bcd(disk_pos.minutes);
				u8 seconds = util::dec_to_bcd(disk_pos.seconds);

				push_response(FirstInt3, { m_stat_code.byte, minutes, seconds });
				break;
			}
			case 0x15: // SeekL
			case 0x16: { // SeekP
				push_response_stat(FirstInt3);

				m_read_sector = m_seek_sector;
				m_stat_code.set_state(CdromReadState::Seeking);
				m_seek_pending = true;
				m_steps_until_seek_done = READ_SECTOR_DELAY_STEPS;
				resetAudioDecoder();
				break;
			}
			case 0x19: { // Test
				const auto subfunction = get_param();

				LOG_DEBUG_CDROM("  CDROM command subfuncion: {:02X}", subfunction);

				switch (subfunction) {
					case 0x04: // Reset SCEx counters
						push_response_stat(FirstInt3);
						break;
					case 0x05: // Read SCEx counters (total, success)
						push_response(FirstInt3, { 0x00, 0x00 });
						break;
					case 0x20: // Get CDROM BIOS date/version (yy,mm,dd,ver)
						push_response(
							FirstInt3,
							{ 0x94, 0x09, 0x19, 0xC0 }
						); // Send reponse of PSX (PU-7), 18 Nov 1994, version vC0 (b)
						break;
					default: {
						command_error();
						LOG_ERROR_CDROM("Unhandled Test subfunction {:02X}", subfunction);
						break;
					}
				}
				break;
			}
			case 0x1E: // ReadTOC: INT3 immediately, INT2 after ~1 second
				push_response_stat(FirstInt3);
				m_read_toc_pending = true;
				m_steps_until_read_toc_done = READ_TOC_DELAY_STEPS;
				break;
			case 0x1A: { // GetID
				const bool has_disk = !m_disk.is_empty();

				if (m_stat_code.shell_open) {
					push_response(ErrorInt5, { 0x11, 0x80 });
				} else if (has_disk) { // Disk
					push_response(FirstInt3, m_stat_code.byte);
					push_response(SecondInt2, { 0x02, 0x00, 0x20, 0x00, 'S', 'C', 'E', 'A' });
				} else { // No Disk
					push_response(FirstInt3, m_stat_code.byte);
					push_response(ErrorInt5, { 0x08, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 });
				}
				break;
			}
			case 0x1B: // ReadS
				m_seek_pending = false;
				m_read_sector = m_seek_sector;
				resetAudioDecoder();
				m_have_sector_header = false;
				m_steps_until_read_sect = readSectorDelaySteps();

				m_stat_code.set_state(CdromReadState::Reading);

				push_response_stat(FirstInt3);
				break;
			case 0x0A: { // Init
				m_seek_pending = false;
				push_response_stat(FirstInt3);

				resetAudioDecoder();
				m_stat_code.reset();
				m_stat_code.spindle_motor_on = true;

				m_mode.reset();

				push_response_stat(SecondInt2);
				break;
			}
			default: {
				command_error();
				LOG_ERROR_CDROM("Unhandled CDROM command 0x{:02X}", cmd);
				break;
			}
		}

		if (!m_resp_fifo.empty()) {
			LOG_DEBUG_CDROM("Response: [{:02X}]", fmt::join(m_resp_fifo, ", "));
		}

		m_param_fifo.clear();

		m_reg_status.transmit_busy = true;
		m_reg_status.param_fifo_empty = true;
		m_reg_status.param_fifo_write_ready = true;
		m_reg_status.adpcm_fifo_empty = false;
		// Give the issuing code time to return before the completion IRQ.
		m_command_irq_delay_steps = COMMAND_IRQ_DELAY_STEPS;
	}

	void CdromDrive::command_error() {
		push_response(ErrorInt5, { 0x11, 0x40 });
	}

	u8 CdromDrive::get_param() {
		Expects(!m_param_fifo.empty());
		if (m_param_fifo.empty()) {
			return 0;
		}

		auto param = m_param_fifo.front();
		m_param_fifo.pop_front();

		m_reg_status.param_fifo_empty = m_param_fifo.empty();
		m_reg_status.param_fifo_write_ready = true;

		return param;
	}

	void CdromDrive::push_response(CdromResponseType type, std::initializer_list<u8> bytes) {
		// Queue the interrupt type and keep the response bytes of follow-up
		// interrupts private until the preceding interrupt is acknowledged.
		// The hardware fills the Response FIFO only when each response is
		// actually delivered.
		const bool is_active_response = m_irq_fifo.empty();
		m_irq_fifo.push_back(type);
		if (!is_active_response) {
			m_pending_resp_data.emplace_back(bytes.begin(), bytes.end());
			return;
		}
		for (auto response_byte : bytes) {
			if (m_resp_fifo.size() < MAX_FIFO_SIZE) {
				m_resp_fifo.push_back(response_byte);
				m_reg_status.response_fifo_not_empty = true;
			} else {
				LOG_WARN_CDROM("CDROM response 0x{:02} lost, FIFO was full", response_byte);
			}
		}
	}

	void CdromDrive::push_response(CdromResponseType type, u8 byte) {
		push_response(type, { byte });
	}

	void CdromDrive::push_response_stat(CdromResponseType type) {
		push_response(type, m_stat_code.byte);
	}

	const char* CdromDrive::get_cmd_name(u8 cmd) {
		const char* cmd_names[] = { "Sync", "Getstat", "Setloc", "Play", "Forward", "Backward",
			                        "ReadN", "MotorOn", "Stop", "Pause", "Init", "Mute",
			                        "Demute", "Setfilter", "Setmode", "Getparam", "GetlocL", "GetlocP",
			                        "SetSession", "GetTN", "GetTD", "SeekL", "SeekP", "-",
			                        "-", "Test", "GetID", "ReadS", "Reset", "GetQ",
			                        "ReadTOC", "VideoCD" };

		if (cmd <= 0x1F) {
			return cmd_names[cmd];
		}
		if (0x50 <= cmd && cmd <= 0x57) {
			return "Secret";
		}
		return "<unknown>";
	}

	const char* CdromDrive::get_reg_name(u8 reg, u8 index, bool is_read) {
		// clang-format off
  if (is_read) {
    if (reg == 0) return "Status Register";
    if (reg == 1 && index == 0) return "Command Register";
    if (reg == 1) return "Response FIFO";
    if (reg == 2) return "Data FIFO";
    if (reg == 3 && (index == 0 || index == 2)) return "Interrupt Enable Register";
    if (reg == 3 && (index == 1 || index == 3)) return "Interrupt Flag Register";
  } else {
    if (reg == 0) return "Index Register";
    if (reg == 1 && index == 0) return "Command Register";
    if (reg == 1 && index == 1) return "Sound Map Data Out";
    if (reg == 1 && index == 2) return "Sound Map Coding Info";
    if (reg == 1 && index == 3) return "Audio Volume for Right-CD-Out to Right-SPU-Input";
    if (reg == 2 && index == 0) return "Parameter FIFO";
    if (reg == 2 && index == 1) return "Interrupt Enable Register";
    if (reg == 2 && index == 2) return "Audio Volume for Left-CD-Out to Left-SPU-Input";
    if (reg == 2 && index == 3) return "Audio Volume for Right-CD-Out to Left-SPU-Input";
    if (reg == 3 && index == 0) return "Request Register";
    if (reg == 3 && index == 1) return "Interrupt Flag Register";
    if (reg == 3 && index == 2) return "Audio Volume for Left-CD-Out to Right-SPU-Input";
    if (reg == 3 && index == 3) return "Audio Volume Apply Changes";
  }
		// clang-format on
		return "<unknown>";
	}

} // namespace io
