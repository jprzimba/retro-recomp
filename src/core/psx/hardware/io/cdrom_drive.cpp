#include "core/psx/hardware/io/cdrom_drive.h"

#include "core/psx/cpu/interrupt.h"
#include "core/psx/util/log.h"
#include "core/psx/disc.h"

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
		m_steps_until_read_sect = READ_SECTOR_DELAY_STEPS;
		m_seek_pending = false;
		m_steps_until_seek_done = 0;
		m_read_buf.clear();
		m_data_buf.clear();
		m_data_buffer_index = 0;
		m_muted = false;
	}

	void CdromDrive::step() {
		m_reg_status.transmit_busy = false;

		if (!m_irq_fifo.empty()) {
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

		if (m_stat_code.reading || m_stat_code.playing) {
			if (--m_steps_until_read_sect == 0) {
				m_steps_until_read_sect = READ_SECTOR_DELAY_STEPS;

				CdromTrack::DataType sector_type;
				const auto pos_to_read = CdromPosition::from_lba(m_read_sector);
				m_read_buf = m_disk.read(pos_to_read, sector_type);

				m_read_sector++;

				if (sector_type == CdromTrack::DataType::Invalid) {
					return;
				}

				const auto sector_has_data = (sector_type == CdromTrack::DataType::Data);
				const auto sector_has_audio = (sector_type == CdromTrack::DataType::Audio);

				auto sync_match = std::equal(SYNC_MAGIC.begin(), SYNC_MAGIC.end(), m_read_buf.begin());

				if (m_stat_code.playing && sector_has_audio) { // Reading audio
					if (sync_match) {
						LOG_ERROR_CDROM("Sync data found in Audio sector");
					}
				} else if (m_stat_code.reading && sector_has_data) { // Reading data
					if (!sync_match) {
						LOG_ERROR_CDROM("Sync data mismach in Data sector");
					}

					// ack more data
					push_response(SecondInt1, m_stat_code.byte);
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
		} else if (reg == 1 && reg_index == 3) { // Audio Volume for Right-CD-Out to Right-SPU-Input
		} else if (reg == 2 && reg_index == 0) { // Parameter FIFO
			Ensures(m_param_fifo.size() < MAX_FIFO_SIZE);

			m_param_fifo.push_back(val);
			m_reg_status.param_fifo_empty = false;
			m_reg_status.param_fifo_write_ready = (m_param_fifo.size() < MAX_FIFO_SIZE);
		} else if (reg == 2 && reg_index == 1) { // Interrupt Enable Register
			m_reg_int_enable = val;
		} else if (reg == 2 && reg_index == 2) { // Audio Volume for Left-CD-Out to Left-SPU-Input
		} else if (reg == 2 && reg_index == 3) { // Audio Volume for Right-CD-Out to Left-SPU-Input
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
		} else if (reg == 3 && reg_index == 2) { // Audio Volume for Left-CD-Out to Right-SPU-Input
		} else if (reg == 3 && reg_index == 3) { // Audio Volume Apply Changes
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
			case 0x03: // Play
				Expects(m_param_fifo.empty()); // we don't handle the parameter
				m_seek_pending = false;
				m_read_sector = m_seek_sector;

				m_stat_code.set_state(CdromReadState::Playing);

				push_response_stat(FirstInt3);
				break;
			case 0x06: // ReadN
				m_seek_pending = false;
				m_read_sector = m_seek_sector;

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
				m_stat_code.set_state(CdromReadState::Stopped);
				m_stat_code.spindle_motor_on = false;

				push_response_stat(FirstInt3);
				push_response_stat(SecondInt2);
				break;
			case 0x09: // Pause
				m_seek_pending = false;
				push_response_stat(FirstInt3);

				m_stat_code.set_state(CdromReadState::Stopped);

				push_response_stat(SecondInt2);
				break;
			case 0x0E: { // Setmode
				push_response_stat(FirstInt3);

				// TODO: bit 4 behaviour
				const auto param = get_param();
				Expects(!(param & 0b10000));
				m_mode.byte = param;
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
				push_response(FirstInt3, { m_stat_code.byte, 0x00, 0x00 }); // TODO: last arg is the filter
				break;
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
				break;
			}
			case 0x19: { // Test
				const auto subfunction = get_param();

				LOG_DEBUG_CDROM("  CDROM command subfuncion: {:02X}", subfunction);

				switch (subfunction) {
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

				m_stat_code.set_state(CdromReadState::Reading);

				push_response_stat(FirstInt3);
				break;
			case 0x0A: { // Init
				m_seek_pending = false;
				push_response_stat(FirstInt3);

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
	}

	void CdromDrive::command_error() {
		push_response(ErrorInt5, { 0x11, 0x40 });
	}

	u8 CdromDrive::get_param() {
		Expects(!m_param_fifo.empty());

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
